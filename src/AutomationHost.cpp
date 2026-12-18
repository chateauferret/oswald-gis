#include "AutomationHost.hpp"

#include "OperationsService.hpp"
#include "AutomationMutation.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>
#include <utility>

namespace automation {
namespace {
constexpr std::size_t maxConnections = 16;
constexpr std::size_t maxAcceptsPerPump = 4;
}

Host::Host(OperationsService& operations, const ApplicationConfig& config, Reporter reporter,
           GatedWorker::AcquireGate acquire, GatedWorker::ReleaseGate release,
           std::filesystem::path nativeExecutable)
    : operations_(operations), preparationBudget_(config.automationPreparationLimitBytes),
      historyLimitBytes_(config.automationHistoryLimitBytes), reporter_(std::move(reporter)),
      thread_(std::this_thread::get_id()), acquire_(std::move(acquire)),
      release_(std::move(release)), nativeExecutable_(std::move(nativeExecutable)) {
    if (!reporter_) throw std::invalid_argument("Automation host requires an error reporter.");
    if (static_cast<bool>(acquire_) != static_cast<bool>(release_) ||
        (acquire_ && nativeExecutable_.empty())) {
        throw std::invalid_argument("Automation mutations require a gate and native executable.");
    }
}

Host::~Host() { Stop(); }

void Host::CheckOwner() const {
    if (std::this_thread::get_id() != thread_) {
        throw std::logic_error("Automation host must run on its owning thread.");
    }
}

const RunLog& Host::Diagnostics() const {
    CheckOwner();
    return diagnostics_;
}

void Host::EnableDataValueInput() {
    CheckOwner();
    if (Running()) throw std::logic_error("Configure input before starting an automation run.");
    if (!acquire_) throw std::logic_error("Data value input requires UI gate callbacks.");
    dataValueEnabled_ = true;
}

void Host::SetGeolocationQuery(ServerConnection::GeolocationQuery query) {
    CheckOwner();
    if (Running()) throw std::logic_error("Configure geolocation before starting an automation run.");
    if (!query) throw std::invalid_argument("Geolocation query must not be empty.");
    geolocation_ = std::move(query);
}

std::optional<Host::DataValuePrompt> Host::PendingDataValue() const {
    return PendingInput();
}

std::optional<InputPrompt> Host::PendingInput() const {
    CheckOwner();
    if (!dataValue_ || dataValue_->completed) return std::nullopt;
    return dataValue_->prompt;
}

void Host::BeginDataValue(Ownership::Session session, std::string_view id, InputPrompt prompt) {
    if (dataValue_) throw OwnershipError(ErrorCode::Conflict, "An input dialog is already pending.");
    if (prompt.kind == InputKind::Layers) {
        const auto layers = operations_.DescribeLayers(maxInputOptions, maxFrameBytes);
        std::size_t bytes = 0;
        for (const auto& layer : layers) {
            bytes += layer.name.size() + layer.id.size();
            if (bytes > maxInputTextBytes)
                throw OwnershipError(ErrorCode::Limit, "Layer choices exceed input limits.");
            prompt.options.push_back({layer.name, layer.id});
        }
        if (prompt.options.empty())
            throw OwnershipError(ErrorCode::Validation, "No layers are available.");
    }
    if (!acquire_()) throw OwnershipError(ErrorCode::Conflict, "The editor cannot currently open an input dialog.");
    release_();
    if (nextDataValueToken_ == std::numeric_limits<std::uint64_t>::max()) {
        throw OwnershipError(ErrorCode::Limit, "Input request limit reached.");
    }
    prompt.token = ++nextDataValueToken_;
    dataValue_ = DataValueRequest{session, std::string(id), std::move(prompt)};
}

void Host::CompleteDataValue(std::uint64_t token, std::optional<int> value) {
    CompleteInput(token, value ? std::optional<InputValue>(std::int64_t(*value)) : std::nullopt);
}

void Host::CompleteInput(std::uint64_t token, std::optional<InputValue> value) {
    CheckOwner();
    if (!dataValue_ || dataValue_->completed || dataValue_->prompt.token != token) {
        throw std::logic_error("Data value input is no longer pending.");
    }
    const auto& prompt = dataValue_->prompt;
    if (value) {
        if (prompt.kind == InputKind::FloatSlider) {
            const auto* number = std::get_if<double>(&*value);
            if (!number || !std::isfinite(*number) || *number < prompt.minimum || *number > prompt.maximum)
                throw std::invalid_argument("Input float is outside the supported range.");
        } else if (prompt.kind == InputKind::Choice || prompt.kind == InputKind::Layers) {
            const auto* selected = std::get_if<std::vector<std::string>>(&*value);
            if (!selected || (!prompt.multiple && selected->size() != 1) ||
                selected->size() > prompt.options.size())
                throw std::invalid_argument("Invalid input selection.");
            std::set<std::string> seen;
            const auto layers = prompt.kind == InputKind::Layers
                ? operations_.DescribeLayers(maxInputOptions, maxFrameBytes)
                : std::vector<SphericalGrid::LayerDescription>{};
            for (const auto& item : *selected) {
                if (!seen.insert(item).second || std::none_of(prompt.options.begin(), prompt.options.end(),
                    [&](const auto& option) { return option.value == item; }))
                    throw std::invalid_argument("Invalid input selection.");
                if (prompt.kind == InputKind::Layers) {
                    if (std::none_of(layers.begin(), layers.end(), [&](const auto& layer) { return layer.id == item; }))
                        throw std::invalid_argument("Selected layer no longer exists.");
                }
            }
        } else {
            const auto* number = std::get_if<std::int64_t>(&*value);
            if (!number || *number < prompt.minimum || *number > prompt.maximum)
                throw std::invalid_argument("Input integer is outside the supported range.");
        }
    }
    dataValue_->value = value;
    dataValue_->completed = true;
}

CredentialPipe Host::Start(std::string client, Permission permission) {
    CheckOwner();
    if (Running()) throw std::logic_error("An automation run is already active.");
    auto documentId = operations_.DocumentId();
    auto credential = GenerateCredential();
    auto listener = CreatePrivateUnixListener();
    auto owner = std::make_unique<Ownership>(credential, client, permission, documentId);
    std::unique_ptr<MutationDispatcher> mutations;
    if (acquire_) {
        mutations = std::make_unique<MutationDispatcher>(operations_, *owner, preparationBudget_,
            historyLimitBytes_, nativeExecutable_, acquire_, release_, diagnostics_);
    }
    CredentialPipe pipe({listener->Endpoint(), std::move(client), credential});
    documentId_ = std::move(documentId);
    listener_ = std::move(listener);
    owner_ = std::move(owner);
    mutations_ = std::move(mutations);
    diagnostics_.Clear();
    diagnostics_.Append(permission == Permission::Writer
        ? "run started permission=writer" : "run started permission=read_only");
    return pipe;
}

void Host::Pump(ServerHandshake::Clock::time_point now) {
    CheckOwner();
    if (!Running()) return;
    if (operations_.DocumentId() != documentId_) {
        diagnostics_.Append("run stopping reason=document_replaced");
        Stop();
        reporter_("Automation run stopped because the document was replaced.");
        return;
    }
    try {
        for (std::size_t i = 0; i < maxAcceptsPerPump && connections_.size() < maxConnections; ++i) {
            auto stream = listener_->Accept();
            if (!stream) break;
            ServerConnection::MutationDispatch dispatch;
            if (mutations_) {
                dispatch = [this](auto session, auto id, auto method, auto params) {
                    if (dataValue_ && method != "writer.release") {
                        throw OwnershipError(ErrorCode::Conflict, "An input dialog is pending.");
                    }
                    return mutations_->Dispatch(session, id, method, params);
                };
            }
            ServerConnection::DataValueDispatch input;
            if (dataValueEnabled_) {
                input = [this](auto session, auto id, InputPrompt prompt) {
                    BeginDataValue(session, id, std::move(prompt));
                };
            }
            connections_.push_back(std::make_unique<ServerConnection>(
                std::move(stream), *owner_, operations_, now, std::move(dispatch),
                ApplicationConfig{preparationBudget_.Limit(), historyLimitBytes_}, &diagnostics_,
                std::move(input), geolocation_));
            diagnostics_.Append("connection accepted");
        }
    } catch (const std::runtime_error& error) {
        diagnostics_.Append("run stopping reason=listener_failure");
        Stop();
        reporter_(std::string("Automation listener failed; the run was stopped: ") + error.what());
        return;
    }
    for (auto& connection : connections_) {
        try {
            connection->Pump(now);
        } catch (const std::invalid_argument& error) {
            diagnostics_.Append("connection error=invalid_input");
            connection->Close();
            reporter_(std::string("Automation connection rejected invalid input: ") + error.what());
        } catch (const std::length_error& error) {
            diagnostics_.Append("connection error=resource_limit");
            connection->Close();
            reporter_(std::string("Automation connection exceeded a limit: ") + error.what());
        } catch (const std::runtime_error& error) {
            diagnostics_.Append("connection error=transport_or_processing");
            connection->Close();
            reporter_(std::string("Automation connection failed: ") + error.what());
        }
    }
    std::erase_if(connections_, [](const auto& connection) {
        return connection->State() == ConnectionState::Closed;
    });
    if (dataValue_) {
        const auto connection = std::find_if(connections_.begin(), connections_.end(), [this](const auto& item) {
            return item->Session() == dataValue_->session;
        });
        if (connection == connections_.end()) {
            dataValue_.reset();
        } else if (dataValue_->completed) {
            try {
                (*connection)->CompleteInput(dataValue_->id, dataValue_->value);
            } catch (const std::runtime_error& error) {
                (*connection)->Close();
                reporter_(std::string("Automation input reply failed: ") + error.what());
            }
            dataValue_.reset();
        }
    }
    if (mutations_) {
        try {
            mutations_->Poll([this](auto session, auto id, const auto& progress) {
                for (auto& connection : connections_) {
                    if (connection->Session() == session) {
                        return connection->PublishProgress(id, progress);
                    }
                }
                return false;
            });
        } catch (const std::exception& error) {
            diagnostics_.Append("mutation completion error=exception");
            reporter_(std::string("Automation completion failed: ") + error.what());
        }
    }
}

void Host::Stop() {
    CheckOwner();
    const bool running = Running();
    if (running && owner_) owner_->DisconnectAll();
    if (running) diagnostics_.Append("run stopping reason=stop");
    connections_.clear();
    dataValue_.reset();
    mutations_.reset();
    owner_.reset();
    listener_.reset();
    documentId_.clear();
    if (running) diagnostics_.Append("run stopped");
}

} // namespace automation
