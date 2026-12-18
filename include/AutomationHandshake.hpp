#pragma once

#include "AutomationOwnership.hpp"
#include "AutomationTransport.hpp"
#include "ApplicationConfig.hpp"

#include <chrono>
#include <memory>
#include <optional>
#include <vector>

namespace automation {

inline constexpr std::size_t maxHandshakeBytes = 4096;
inline constexpr auto handshakeTimeout = std::chrono::seconds(5);

struct ConnectionInfo {
    std::string endpoint;
    std::string client;
    Credential credential;
};

// Owns the read end of a one-shot, close-on-exec provisioning pipe. A future
// runner must explicitly map it into its child and close its own copy.
class CredentialPipe {
public:
    explicit CredentialPipe(const ConnectionInfo& info);
    ~CredentialPipe();
    CredentialPipe(const CredentialPipe&) = delete;
    CredentialPipe& operator=(const CredentialPipe&) = delete;
    CredentialPipe(CredentialPipe&& other) noexcept;
    CredentialPipe& operator=(CredentialPipe&& other) noexcept;
    int ReadFd() const { return fd_; }
    int Release() noexcept;

private:
    int fd_ = -1;
};

// Blocking; intended only for the managed child, never the UI thread.
ConnectionInfo ReadConnectionInfo(int fd);

enum class HandshakeState { Pending, Established, Rejected, Closed, TimedOut };

// Pump from the host event loop until terminal; never waits for I/O. Ownership
// must outlive this object. An established connection remains authenticated
// only for this object's lifetime. Pump regularly, including while idle, to
// enforce the deadline. Destroy the object on rejection, timeout, or disconnect.
// Capabilities reflect the query/mutation services supplied by the host.
class ServerHandshake {
public:
    using Clock = std::chrono::steady_clock;
    ServerHandshake(std::unique_ptr<ByteStream> stream, Ownership& ownership,
                    Clock::time_point acceptedAt = Clock::now(), bool queriesAvailable = false,
                    bool mutationsAvailable = false,
                    std::optional<ApplicationConfig> config = std::nullopt,
                    bool runLogAvailable = false, bool inputAvailable = false,
                    bool geolocationAvailable = false);
    ~ServerHandshake();
    ServerHandshake(const ServerHandshake&) = delete;
    ServerHandshake& operator=(const ServerHandshake&) = delete;

    HandshakeState Pump(Clock::time_point now = Clock::now());
    HandshakeState State() const { return state_; }
    std::optional<Ownership::Session> Session() const;
    ByteStream& Stream();

private:
    HandshakeState PumpPending();
    void Process(std::string_view message);
    void QueueReply(std::string_view json, bool accepted);
    void CloseSession();

    std::unique_ptr<ByteStream> stream_;
    Ownership& ownership_;
    Clock::time_point deadline_;
    FrameDecoder decoder_{maxHandshakeBytes, 1};
    std::optional<Ownership::Session> session_;
    std::vector<std::byte> reply_;
    std::size_t sent_ = 0;
    bool accepted_ = false;
    bool queriesAvailable_ = false;
    bool mutationsAvailable_ = false;
    std::optional<ApplicationConfig> config_;
    bool runLogAvailable_ = false;
    bool inputAvailable_ = false;
    bool geolocationAvailable_ = false;
    HandshakeState state_ = HandshakeState::Pending;
};

} // namespace automation
