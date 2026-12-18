#include "AutomationHandshake.hpp"
#include "AutomationJson.hpp"
#include "AutomationRunLog.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

namespace automation {
namespace {

using Json = nlohmann::json;

struct InvalidHandshake {};

unsigned versionPart(const Json& version, const char* field) {
    const auto& value = version.at(field);
    if (!value.is_number_unsigned()) throw InvalidHandshake{};
    const auto number = value.get<std::uint64_t>();
    if (number > std::numeric_limits<unsigned>::max()) throw InvalidHandshake{};
    return static_cast<unsigned>(number);
}

Credential parseCredential(const Json& value) {
    if (!value.is_string()) throw InvalidHandshake{};
    const auto& text = value.get_ref<const std::string&>();
    if (text.size() != 64) throw InvalidHandshake{};
    auto digit = [](char ch) -> unsigned {
        if (ch >= '0' && ch <= '9') return static_cast<unsigned>(ch - '0');
        if (ch >= 'a' && ch <= 'f') return static_cast<unsigned>(ch - 'a' + 10);
        throw InvalidHandshake{};
    };
    Credential result{};
    for (std::size_t i = 0; i < result.size(); ++i) {
        result[i] = static_cast<std::byte>((digit(text[2 * i]) << 4) | digit(text[2 * i + 1]));
    }
    return result;
}

constexpr std::string_view invalidReply =
    R"({"type":"handshake_error","code":"validation","message":"Invalid handshake."})";
constexpr std::string_view unauthorizedReply =
    R"({"type":"handshake_error","code":"connection","message":"Handshake rejected."})";

} // namespace

ServerHandshake::ServerHandshake(std::unique_ptr<ByteStream> stream, Ownership& ownership,
                                 Clock::time_point acceptedAt, bool queriesAvailable,
                                 bool mutationsAvailable, std::optional<ApplicationConfig> config,
                                 bool runLogAvailable, bool inputAvailable, bool geolocationAvailable)
    : stream_(std::move(stream)), ownership_(ownership), deadline_(acceptedAt + handshakeTimeout),
      queriesAvailable_(queriesAvailable), mutationsAvailable_(mutationsAvailable), config_(config),
      runLogAvailable_(runLogAvailable), inputAvailable_(inputAvailable),
      geolocationAvailable_(geolocationAvailable) {
    if (!stream_) throw std::invalid_argument("Handshake requires a stream.");
    if (mutationsAvailable_ && !config_) {
        throw std::invalid_argument("Mutation discovery requires configured memory limits.");
    }
}

ServerHandshake::~ServerHandshake() {
    CloseSession();
}

void ServerHandshake::CloseSession() {
    if (session_) {
        ownership_.DisconnectIfPresent(*session_);
        session_.reset();
    }
}

void ServerHandshake::QueueReply(std::string_view json, bool accepted) {
    reply_ = EncodeFrame(json);
    accepted_ = accepted;
}

void ServerHandshake::Process(std::string_view message) {
    try {
        const auto value = detail::ParseJson(message);
        if (!detail::ExactFields(value, {"type", "protocol", "api", "client", "credential"}) ||
            !value["type"].is_string() || value["type"] != "handshake" ||
            !value["client"].is_string() ||
            !detail::ExactFields(value["protocol"], {"major", "minor"}) ||
            !detail::ExactFields(value["api"], {"major", "minor"})) {
            throw InvalidHandshake{};
        }
        const auto protocolMajor = versionPart(value["protocol"], "major");
        const auto apiMajor = versionPart(value["api"], "major");
        (void)versionPart(value["protocol"], "minor");
        (void)versionPart(value["api"], "minor");
        const auto credential = parseCredential(value["credential"]);
        session_ = ownership_.Authenticate(credential, value["client"].get_ref<const std::string&>(),
                                           protocolMajor, apiMajor);
        auto capabilities = Json::array({"request.status", "request.cancel"});
        if (queriesAvailable_) {
            capabilities.push_back("project.info");
            capabilities.push_back("layers.list");
            capabilities.push_back("selection.info");
            capabilities.push_back("brushes.list");
            capabilities.push_back("brushes.describe");
            capabilities.push_back("filters.list");
            capabilities.push_back("filters.describe");
            capabilities.push_back("mapper.sample");
        }
        if (inputAvailable_) {
            for (const auto* capability : {"input.data_value", "input.float_slider",
                    "input.integer_slider", "input.integer_spin", "input.choice", "input.layers"})
                capabilities.push_back(capability);
        }
        if (geolocationAvailable_) capabilities.push_back("input.geolocation");
        if (mutationsAvailable_ && ownership_.GrantedPermission() == Permission::Writer) {
            for (const auto* capability : {"writer.acquire", "writer.release", "selection.clear",
                    "selection.by_value", "selection.by_radius", "brushes.fill", "filters.apply"}) {
                capabilities.push_back(capability);
            }
        }
        const Json reply = {
            {"type", "handshake_ok"},
            {"protocol", {{"major", 1}, {"minor", 0}}},
            {"api", {{"major", 1}, {"minor", 0}}},
            {"permission", ownership_.GrantedPermission() == Permission::Writer
                               ? "writer" : "read_only"},
            {"capabilities", std::move(capabilities)},
            {"limits", {{"max_frame_bytes", maxFrameBytes},
                        {"max_handshake_bytes", maxHandshakeBytes},
                        {"handshake_timeout_ms",
                         std::chrono::duration_cast<std::chrono::milliseconds>(handshakeTimeout).count()},
                        {"max_pending_requests", maxQueuedFrames},
                        {"max_queue_bytes", maxFrameBytes},
                        {"max_retained_requests", Ownership::maxRequests},
                        {"max_request_retention_bytes", Ownership::maxRetainedBytes},
                        {"max_request_id_bytes", Ownership::maxIdBytes},
                        {"max_request_result_bytes", Ownership::maxResultBytes},
                        {"max_sessions_per_run", Ownership::maxSessions},
                        {"max_executing_mutations", Ownership::maxExecutingMutations},
                        {"max_run_log_bytes", runLogAvailable_ ? Json(RunLog::maxBytes) : Json(nullptr)},
                        {"preparation_limit_bytes", config_
                            ? Json(std::to_string(config_->automationPreparationLimitBytes)) : Json(nullptr)},
                        {"automation_history_limit_bytes", config_
                            ? Json(std::to_string(config_->automationHistoryLimitBytes)) : Json(nullptr)}}}
        };
        QueueReply(reply.dump(), true);
    } catch (const InvalidHandshake&) {
        QueueReply(invalidReply, false);
    } catch (const detail::InvalidJson&) {
        QueueReply(invalidReply, false);
    } catch (const OwnershipError&) {
        QueueReply(unauthorizedReply, false);
    }
}

HandshakeState ServerHandshake::Pump(Clock::time_point now) {
    if (state_ != HandshakeState::Pending) return state_;
    if (now >= deadline_) {
        CloseSession();
        state_ = HandshakeState::TimedOut;
        return state_;
    }
    try {
        return PumpPending();
    } catch (...) {
        CloseSession();
        state_ = HandshakeState::Closed;
        throw;
    }
}

HandshakeState ServerHandshake::PumpPending() {
    if (reply_.empty()) {
        std::array<std::byte, 1024> buffer{};
        for (;;) {
            const auto read = stream_->Read(buffer);
            if (read.status == IoStatus::WouldBlock) return state_;
            if (read.status == IoStatus::Closed) {
                state_ = HandshakeState::Closed;
                return state_;
            }
            if (read.bytes == 0 || read.bytes > buffer.size()) {
                throw std::runtime_error("Invalid automation stream read result.");
            }
            try {
                decoder_.Feed(std::span(buffer).first(read.bytes));
            } catch (const std::invalid_argument&) {
                QueueReply(invalidReply, false);
            } catch (const std::length_error&) {
                QueueReply(invalidReply, false);
            }
            if (!reply_.empty()) break;
            if (auto message = decoder_.Pop()) {
                if (decoder_.HasPartialFrame()) {
                    QueueReply(invalidReply, false);
                } else {
                    Process(*message);
                }
                break;
            }
        }
    }
    while (sent_ < reply_.size()) {
        const auto written = stream_->Write(std::span(reply_).subspan(sent_));
        if (written.status == IoStatus::WouldBlock) return state_;
        if (written.status == IoStatus::Closed) {
            CloseSession();
            state_ = HandshakeState::Closed;
            return state_;
        }
        if (written.bytes == 0 || written.bytes > reply_.size() - sent_) {
            throw std::runtime_error("Invalid automation stream write result.");
        }
        sent_ += written.bytes;
    }
    state_ = accepted_ ? HandshakeState::Established : HandshakeState::Rejected;
    return state_;
}

std::optional<Ownership::Session> ServerHandshake::Session() const {
    return state_ == HandshakeState::Established ? session_ : std::nullopt;
}

ByteStream& ServerHandshake::Stream() {
    if (state_ != HandshakeState::Established) {
        throw std::logic_error("Handshake is not established.");
    }
    return *stream_;
}

} // namespace automation
