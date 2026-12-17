#include "AutomationHost.hpp"

#include "OperationsService.hpp"
#include "AutomationMutation.hpp"

#include <algorithm>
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
                    return mutations_->Dispatch(session, id, method, params);
                };
            }
            connections_.push_back(std::make_unique<ServerConnection>(
                std::move(stream), *owner_, operations_, now, std::move(dispatch),
                ApplicationConfig{preparationBudget_.Limit(), historyLimitBytes_}, &diagnostics_));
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
    mutations_.reset();
    owner_.reset();
    listener_.reset();
    documentId_.clear();
    if (running) diagnostics_.Append("run stopped");
}

} // namespace automation
