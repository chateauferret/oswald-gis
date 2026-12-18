#pragma once

#include "AutomationHandshake.hpp"
#include "AutomationNativeProcess.hpp"
#include "AutomationInput.hpp"

#include <deque>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>

class OperationsService;

namespace automation {

class RunLog;
enum class ConnectionState { Handshaking, Ready, Closed };

// Pump and publish events on one host thread. Ownership and, if supplied,
// operations must outlive this connection. The operations-backed connection
// must be pumped on the model's owning thread.
class ServerConnection {
public:
    using MutationDispatch = std::function<std::string(
        Ownership::Session, std::string_view, std::string_view, std::string_view)>;
    using DataValueDispatch = std::function<void(Ownership::Session, std::string_view, InputPrompt)>;
    using GeolocationQuery = std::function<std::pair<double, double>()>;
    ServerConnection(std::unique_ptr<ByteStream> stream, Ownership& ownership,
                     ServerHandshake::Clock::time_point acceptedAt = ServerHandshake::Clock::now(),
                     RunLog* diagnostics = nullptr);
    ServerConnection(std::unique_ptr<ByteStream> stream, Ownership& ownership,
                     const OperationsService& operations,
                     ServerHandshake::Clock::time_point acceptedAt = ServerHandshake::Clock::now(),
                     MutationDispatch dispatch = {},
                     std::optional<ApplicationConfig> config = std::nullopt,
                     RunLog* diagnostics = nullptr, DataValueDispatch input = {},
                     GeolocationQuery geolocation = {});
    ~ServerConnection();
    ServerConnection(const ServerConnection&) = delete;
    ServerConnection& operator=(const ServerConnection&) = delete;

    ConnectionState Pump(ServerHandshake::Clock::time_point now = ServerHandshake::Clock::now());
    ConnectionState State() const { return state_; }
    std::optional<Ownership::Session> Session() const;
    // Returns false if backpressure prevents enqueueing the optional event.
    bool PublishProgress(std::string_view requestId, double fraction);
    bool PublishProgress(std::string_view requestId, const NativeProgress& progress);
    void CompleteDataValue(std::string_view requestId, std::optional<int> value);
    void CompleteInput(std::string_view requestId, const std::optional<InputValue>& value);
    void Close();

private:
    struct Outgoing {
        std::vector<std::byte> bytes;
        std::size_t offset = 0;
        std::string requestId;
    };

    void Process(std::string_view payload);
    bool Enqueue(std::string_view payload, std::string requestId = {});
    bool EnqueueProgress(std::string_view payload);
    ConnectionState PumpReady();

    Ownership& ownership_;
    std::unique_ptr<ServerHandshake> handshake_;
    FrameDecoder decoder_;
    std::deque<Outgoing> outgoing_;
    std::set<std::string, std::less<>> pendingIds_;
    std::size_t outgoingBytes_ = 0;
    std::optional<Outgoing> deferred_;
    const OperationsService* operations_ = nullptr;
    MutationDispatch dispatch_;
    DataValueDispatch input_;
    GeolocationQuery geolocation_;
    RunLog* diagnostics_ = nullptr;
    ConnectionState state_ = ConnectionState::Handshaking;
};

} // namespace automation
