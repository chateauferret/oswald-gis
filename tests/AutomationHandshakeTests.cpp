#include "AutomationHandshake.hpp"
#include "AutomationConnection.hpp"
#include "AutomationRunLog.hpp"
#include "AutomationWorker.hpp"

#include <nlohmann/json.hpp>

#include <fcntl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <iostream>
#include <future>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace automation;
using Json = nlohmann::json;

void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

std::string hex(const Credential& credential) {
    constexpr char digits[] = "0123456789abcdef";
    std::string result;
    for (auto byte : credential) {
        const auto value = std::to_integer<unsigned>(byte);
        result += digits[value >> 4];
        result += digits[value & 15];
    }
    return result;
}

Json request(const Credential& credential) {
    return {{"type", "handshake"},
            {"protocol", {{"major", 1}, {"minor", 3}}},
            {"api", {{"major", 1}, {"minor", 0}}},
            {"client", "runner"}, {"credential", hex(credential)}};
}

struct FakeStream : ByteStream {
    std::vector<std::byte> input;
    std::vector<std::byte> output;
    std::size_t offset = 0;
    std::size_t chunk = 3;
    bool blockWrites = false;
    bool failWrites = false;
    bool closed = false;

    IoResult Read(std::span<std::byte> dest) override {
        if (offset == input.size()) return {closed ? IoStatus::Closed : IoStatus::WouldBlock, 0};
        const auto count = std::min({chunk, dest.size(), input.size() - offset});
        std::copy_n(input.begin() + offset, count, dest.begin());
        offset += count;
        return {IoStatus::Progress, count};
    }
    IoResult Write(std::span<const std::byte> src) override {
        if (failWrites) throw std::runtime_error("Simulated stream failure.");
        if (closed) return {IoStatus::Closed, 0};
        if (blockWrites) return {IoStatus::WouldBlock, 0};
        const auto count = std::min(chunk, src.size());
        output.insert(output.end(), src.begin(), src.begin() + count);
        return {IoStatus::Progress, count};
    }
};

Json output(const FakeStream& stream) {
    FrameDecoder decoder;
    decoder.Feed(stream.output);
    auto frame = decoder.Pop();
    check(frame.has_value() && !decoder.Pop(), "Expected one complete reply.");
    decoder.EndOfStream();
    return Json::parse(*frame);
}

void testProvisioning() {
    ConnectionInfo expected{"/tmp/oswald-test/socket", "runner", {}};
    for (std::size_t i = 0; i < expected.credential.size(); ++i) {
        expected.credential[i] = static_cast<std::byte>(i + 1);
    }
    CredentialPipe pipe(expected);
    check((fcntl(pipe.ReadFd(), F_GETFD) & FD_CLOEXEC) != 0,
          "Provisioning descriptor is not close-on-exec.");
    const pid_t child = fork();
    check(child >= 0, "Could not fork provisioning child.");
    if (child == 0) {
        constexpr int childFd = 3;
        if (pipe.ReadFd() != childFd && dup2(pipe.ReadFd(), childFd) < 0) _exit(70);
        if (fcntl(childFd, F_SETFD, 0) < 0) _exit(71);
        execl("/proc/self/exe", "automation_handshake_tests", "--provision-child", nullptr);
        _exit(72);
    }
    close(pipe.Release());
    int status = 0;
    check(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0,
          "Provisioning child could not read inherited connection info.");

    CredentialPipe notInherited(expected);
    const auto fdArgument = std::to_string(notInherited.ReadFd());
    const pid_t unprovisioned = fork();
    check(unprovisioned >= 0, "Could not fork unprovisioned child.");
    if (unprovisioned == 0) {
        execl("/proc/self/exe", "automation_handshake_tests", "--closed-fd",
              fdArgument.c_str(), nullptr);
        _exit(72);
    }
    check(waitpid(unprovisioned, &status, 0) == unprovisioned && WIFEXITED(status) &&
              WEXITSTATUS(status) == 0, "Provisioning descriptor leaked through exec.");

    CredentialPipe second(expected);
    const auto received = ReadConnectionInfo(second.ReadFd());
    check(received.endpoint == expected.endpoint && received.client == expected.client &&
              received.credential == expected.credential, "Provisioning did not round-trip.");
    int truncated[2];
    check(pipe2(truncated, O_CLOEXEC) == 0, "Could not create test pipe.");
    close(truncated[1]);
    bool failed = false;
    try { (void)ReadConnectionInfo(truncated[0]); } catch (const std::runtime_error&) { failed = true; }
    close(truncated[0]);
    check(failed, "Truncated provisioning was accepted.");
}

void testHandshake() {
    const auto credential = GenerateCredential();
    Ownership owner(credential, "runner", Permission::Writer, "document");
    const auto start = ServerHandshake::Clock::now();
    auto stream = std::make_unique<FakeStream>();
    auto* io = stream.get();
    io->input = EncodeFrame(request(credential).dump());
    io->blockWrites = true;
    std::optional<Ownership::Session> session;
    {
        ServerHandshake handshake(std::move(stream), owner, start);
        check(handshake.Pump(start) == HandshakeState::Pending && !handshake.Session(),
              "Session was exposed before the reply was sent.");
        io->blockWrites = false;
        check(handshake.Pump(start) == HandshakeState::Established,
              "Valid handshake was not established.");
        session = handshake.Session();
        const auto reply = output(*io);
        check(reply["type"] == "handshake_ok" && reply["protocol"]["major"] == 1 &&
              reply["protocol"]["minor"] == 0 && reply["api"]["minor"] == 0 &&
              reply["permission"] == "writer" &&
              reply["capabilities"] == Json::array({"request.status", "request.cancel"}) &&
              reply["limits"]["max_handshake_bytes"] == maxHandshakeBytes &&
              reply.dump().find(hex(credential)) == std::string::npos,
              "Handshake reply was incorrect or leaked the credential.");
        check(session.has_value(), "Established session is missing.");
        check(reply["limits"] == Json{
            {"max_frame_bytes", maxFrameBytes},
            {"max_handshake_bytes", maxHandshakeBytes},
            {"handshake_timeout_ms", 5000},
            {"max_pending_requests", maxQueuedFrames},
            {"max_queue_bytes", maxFrameBytes},
            {"max_retained_requests", Ownership::maxRequests},
            {"max_request_retention_bytes", Ownership::maxRetainedBytes},
            {"max_request_id_bytes", Ownership::maxIdBytes},
            {"max_request_result_bytes", Ownership::maxResultBytes},
            {"max_sessions_per_run", Ownership::maxSessions},
            {"max_executing_mutations", 1},
            {"max_run_log_bytes", nullptr},
            {"preparation_limit_bytes", nullptr},
            {"automation_history_limit_bytes", nullptr}},
            "Handshake did not advertise enforced request limits or absent memory configuration.");
        (void)handshake.Stream();
    }
    bool disconnected = false;
    try { (void)owner.AcquireWriter(*session, "document"); }
    catch (const OwnershipError&) { disconnected = true; }
    check(disconnected, "Handshake lifetime did not revoke session.");

    for (const auto permission : {Permission::ReadOnly, Permission::Writer}) {
        Ownership configuredOwner(credential, "runner", permission, "document");
        auto configuredStream = std::make_unique<FakeStream>();
        auto* configuredIo = configuredStream.get();
        configuredIo->input = EncodeFrame(request(credential).dump());
        const ApplicationConfig config{123456789, 987654321};
        ServerHandshake configured(std::move(configuredStream), configuredOwner, start,
                                   true, true, config);
        check(configured.Pump(start) == HandshakeState::Established,
              "Configured handshake failed.");
        const auto reply = output(*configuredIo);
        check(reply["limits"]["preparation_limit_bytes"] == "123456789" &&
              reply["limits"]["automation_history_limit_bytes"] == "987654321",
              "Configured memory limits were not advertised exactly.");
        const auto& capabilities = reply["capabilities"];
        check(std::find(capabilities.begin(), capabilities.end(), "mapper.sample") != capabilities.end(),
              "Read-only mapping capability was not advertised with queries.");
        const bool mutations = std::find(capabilities.begin(), capabilities.end(), "brushes.fill") !=
                               capabilities.end();
        check(mutations == (permission == Permission::Writer),
              "Limit discovery changed read-only mutation authorization.");
    }

    for (const bool inputAvailable : {false, true}) {
        for (const bool geolocationAvailable : {false, true}) {
            Ownership inputOwner(credential, "runner", Permission::ReadOnly, "document");
            auto inputStream = std::make_unique<FakeStream>();
            auto* inputIo = inputStream.get();
            inputIo->input = EncodeFrame(request(credential).dump());
            ServerHandshake handshake(std::move(inputStream), inputOwner, start,
                                      false, false, std::nullopt, false,
                                      inputAvailable, geolocationAvailable);
            check(handshake.Pump(start) == HandshakeState::Established,
                  "Input capability handshake failed.");
            const auto capabilities = output(*inputIo)["capabilities"];
            check((std::find(capabilities.begin(), capabilities.end(), "input.geolocation") !=
                   capabilities.end()) == geolocationAvailable,
                  "Geolocation capability did not reflect the camera provider.");
            check((std::find(capabilities.begin(), capabilities.end(), "input.data_value") !=
                   capabilities.end()) == inputAvailable,
                  "Geolocation availability changed dialog capabilities.");
        }
    }

    auto idle = std::make_unique<FakeStream>();
    ServerHandshake timeout(std::move(idle), owner, start);
    check(timeout.Pump(start + handshakeTimeout - std::chrono::milliseconds(1)) ==
              HandshakeState::Pending &&
          timeout.Pump(start + handshakeTimeout) == HandshakeState::TimedOut,
          "Handshake timeout was not enforced.");

    auto blocked = std::make_unique<FakeStream>();
    auto* blockedIo = blocked.get();
    blockedIo->input = EncodeFrame(request(credential).dump());
    blockedIo->blockWrites = true;
    ServerHandshake blockedHandshake(std::move(blocked), owner, start);
    check(blockedHandshake.Pump(start) == HandshakeState::Pending &&
          blockedHandshake.Pump(start + handshakeTimeout) == HandshakeState::TimedOut &&
          !blockedHandshake.Session(), "Blocked reply retained a session past the deadline.");

    for (int i = 0; i < 65; ++i) {
        auto broken = std::make_unique<FakeStream>();
        broken->input = EncodeFrame(request(credential).dump());
        broken->failWrites = true;
        ServerHandshake failing(std::move(broken), owner, start);
        bool failed = false;
        try { failing.Pump(start); } catch (const std::runtime_error&) { failed = true; }
        check(failed && failing.State() == HandshakeState::Closed,
              "Stream failure did not close the handshake.");
    }

    auto maximum = std::make_unique<FakeStream>();
    auto message = request(credential).dump();
    message.append(maxHandshakeBytes - message.size(), ' ');
    maximum->input = EncodeFrame(message);
    ServerHandshake maximumHandshake(std::move(maximum), owner, start);
    check(maximumHandshake.Pump(start) == HandshakeState::Established,
          "A maximum-sized handshake was not accepted.");
}

void testInvalidHandshakes() {
    const auto credential = GenerateCredential();
    Ownership owner(credential, "runner", Permission::ReadOnly, "document");
    std::vector<std::string> invalid;
    invalid.push_back("{");
    invalid.push_back(R"({"type":"handshake","type":"handshake"})");
    auto duplicate = request(credential).dump();
    const auto major = duplicate.find("\"major\":1");
    check(major != std::string::npos, "Could not construct duplicate-field test.");
    duplicate.insert(major, "\"major\":1,");
    invalid.push_back(duplicate);
    auto value = request(credential);
    value["extra"] = true;
    invalid.push_back(value.dump());
    value = request(credential); value["protocol"]["minor"] = -1; invalid.push_back(value.dump());
    value = request(credential); value["api"]["major"] = true; invalid.push_back(value.dump());
    value = request(credential); value["credential"] = "bad"; invalid.push_back(value.dump());
    value = request(credential); value["client"] = "other"; invalid.push_back(value.dump());
    value = request(credential); value["protocol"]["major"] = 2; invalid.push_back(value.dump());
    auto wrong = credential; wrong[0] ^= std::byte{1}; invalid.push_back(request(wrong).dump());
    invalid.push_back(std::string("{\"type\":\"") + std::string(1, char(0xff)) + "\"}");
    for (const auto& text : invalid) {
        auto stream = std::make_unique<FakeStream>();
        auto* io = stream.get();
        io->input = EncodeFrame(text);
        ServerHandshake handshake(std::move(stream), owner);
        check(handshake.Pump() == HandshakeState::Rejected && !handshake.Session(),
              "Invalid handshake was accepted.");
        const auto reply = output(*io);
        check(reply["type"] == "handshake_error" &&
              reply.dump().find(hex(credential)) == std::string::npos,
              "Rejection was malformed or leaked the credential.");
    }
    auto stream = std::make_unique<FakeStream>();
    auto* io = stream.get();
    io->input = EncodeFrame(std::string(maxHandshakeBytes + 1, 'x'));
    ServerHandshake oversized(std::move(stream), owner);
    check(oversized.Pump() == HandshakeState::Rejected, "Oversized handshake was accepted.");

    auto pipeline = std::make_unique<FakeStream>();
    auto* pipelineIo = pipeline.get();
    pipelineIo->chunk = 1024;
    pipelineIo->input = EncodeFrame(request(credential).dump());
    pipelineIo->input.push_back(std::byte{0});
    ServerHandshake pipelined(std::move(pipeline), owner);
    check(pipelined.Pump() == HandshakeState::Rejected, "Pipelined input was accepted.");
}

void testUnixHandshake() {
    auto listener = CreatePrivateUnixListener();
    const auto credential = GenerateCredential();
    Ownership owner(credential, "runner", Permission::ReadOnly, "document");
    CredentialPipe provisioning({listener->Endpoint(), "runner", credential});
    const auto connection = ReadConnectionInfo(provisioning.ReadFd());
    const int client = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    check(client >= 0, "Could not create client socket.");
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    const auto& endpoint = connection.endpoint;
    std::memcpy(address.sun_path, endpoint.c_str(), endpoint.size() + 1);
    check(connect(client, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0,
          "Could not connect client socket.");
    ServerConnection server(listener->Accept(), owner);
    auto hello = request(connection.credential);
    hello["client"] = connection.client;
    const auto frame = EncodeFrame(hello.dump());
    check(send(client, frame.data(), frame.size(), MSG_NOSIGNAL) == static_cast<ssize_t>(frame.size()),
          "Could not send handshake.");
    check(server.Pump() == ConnectionState::Ready, "Unix handshake failed.");
    std::array<std::byte, 1024> bytes{};
    const auto count = recv(client, bytes.data(), bytes.size(), 0);
    check(count > 0, "Could not read handshake reply.");
    FrameDecoder decoder;
    decoder.Feed(std::span(bytes).first(static_cast<std::size_t>(count)));
    const auto reply = decoder.Pop();
    check(reply.has_value() && Json::parse(*reply)["permission"] == "read_only",
          "Unix handshake response was incorrect.");
    const auto requestFrame = EncodeFrame(
        R"({"type":"request","id":"query","method":"project.info","params":{}})");
    check(send(client, requestFrame.data(), requestFrame.size(), MSG_NOSIGNAL) ==
              static_cast<ssize_t>(requestFrame.size()), "Could not send request.");
    server.Pump();
    const auto responseBytes = recv(client, bytes.data(), bytes.size(), 0);
    check(responseBytes > 0, "Could not receive request reply.");
    decoder.Feed(std::span(bytes).first(static_cast<std::size_t>(responseBytes)));
    const auto response = decoder.Pop();
    check(response && Json::parse(*response)["error"]["code"] == "capability",
          "Unavailable Unix request did not receive a capability error.");
    close(client);
    check(server.Pump() == ConnectionState::Closed, "Unix disconnect was not detected.");
}

void testRequestConnection() {
    const auto credential = GenerateCredential();
    Ownership owner(credential, "runner", Permission::Writer, "document");
    RunLog diagnostics;
    for (std::size_t i = 0; i < RunLog::maxBytes / RunLog::maxRecordBytes; ++i) {
        diagnostics.Append(std::string(RunLog::maxRecordBytes - 1, 'x'));
    }
    auto stream = std::make_unique<FakeStream>();
    auto* io = stream.get();
    io->chunk = 4096;
    io->input = EncodeFrame(request(credential).dump());
    ServerConnection connection(std::move(stream), owner, ServerHandshake::Clock::now(), &diagnostics);
    check(connection.Pump() == ConnectionState::Ready && connection.Session(),
          "Request connection did not authenticate.");
    io->output.clear();
    const auto session = *connection.Session();
    const auto lease = owner.AcquireWriter(session, "document");
    const DocumentVersion version{"document", 0, 0};
    owner.Submit(session, lease, "mutation", "mutation body", version);
    const auto stop = owner.Begin(session, lease, "mutation");
    check(connection.PublishProgress("mutation", 0.25), "Progress was not queued.");
    const Json statusRequest = {{"type", "request"}, {"id", "status"},
                                {"method", "request.status"},
                                {"params", {{"request_id", "mutation"}}}};
    const Json cancelRequest = {{"type", "request"}, {"id", "cancel"},
                                {"method", "request.cancel"},
                                {"params", {{"request_id", "mutation"}}}};
    auto append = [&](const std::string& payload) {
        const auto frame = EncodeFrame(payload);
        io->input.insert(io->input.end(), frame.begin(), frame.end());
    };
    append(statusRequest.dump());
    append(cancelRequest.dump());
    append(R"({"type":"request","id":"unknown","method":"selection.clear","params":{}})");
    append(R"({"type":"request","id":"bad","method":"request.status","params":{"request_id":5}})");
    append(R"({"id":"first","id":"second"})");
    for (int i = 0; i < 10; ++i) connection.Pump();
    check(stop.stop_requested(), "Wire cancellation did not signal the worker.");
    FrameDecoder decoder;
    decoder.Feed(io->output);
    auto next = [&] {
        auto item = decoder.Pop();
        check(item.has_value(), "Expected an automation reply.");
        return Json::parse(*item);
    };
    auto event = next();
    check(event["event"] == "progress" && event["fraction"] == 0.25,
          "Progress event did not round-trip.");
    auto status = next();
    check(status["id"] == "status" && status["result"]["state"] == "preparing",
          "Status response was incorrect.");
    auto cancelled = next();
    check(cancelled["id"] == "cancel" && cancelled["result"]["state"] == "cancelled",
          "Cancellation response was incorrect.");
    check(next()["error"]["code"] == "capability", "Mutation was not rejected.");
    check(next()["error"]["code"] == "validation", "Invalid parameters were accepted.");
    check(next()["error"]["code"] == "validation", "Duplicate JSON fields were accepted.");
    check(!decoder.Pop(), "Unexpected response was produced.");
    check(diagnostics.Size() <= RunLog::maxBytes && diagnostics.EvictedRecords() > 0 &&
          diagnostics.Snapshot().find("request method=request.cancel outcome=ok\n") != std::string::npos &&
          diagnostics.Snapshot().find(hex(credential)) == std::string::npos,
          "A full diagnostic log interfered with replies/cancellation or leaked credentials.");
    owner.FinishCancelledPreparation("mutation");
    owner.Submit(session, lease, "committed", "another mutation", version);
    owner.Begin(session, lease, "committed");
    owner.Commit(session, lease, "committed", version, [] {}, "saved");
    io->closed = true;
    check(connection.Pump() == ConnectionState::Closed && !owner.IsWriterActive(),
          "Disconnect did not revoke writer ownership.");

    auto reconnect = std::make_unique<FakeStream>();
    auto* reconnectIo = reconnect.get();
    reconnectIo->chunk = 4096;
    reconnectIo->input = EncodeFrame(request(credential).dump());
    ServerConnection second(std::move(reconnect), owner);
    check(second.Pump() == ConnectionState::Ready, "Reconnect failed.");
    reconnectIo->output.clear();
    const auto frame = EncodeFrame(statusRequest.dump());
    reconnectIo->input.insert(reconnectIo->input.end(), frame.begin(), frame.end());
    second.Pump();
    check(output(*reconnectIo)["result"]["state"] == "cancelled",
          "Request status was not reconciled after reconnect.");
    reconnectIo->output.clear();
    auto committedStatus = statusRequest;
    committedStatus["params"]["request_id"] = "committed";
    const auto committedFrame = EncodeFrame(committedStatus.dump());
    reconnectIo->input.insert(reconnectIo->input.end(), committedFrame.begin(), committedFrame.end());
    second.Pump();
    const auto reconciled = output(*reconnectIo);
    check(reconciled["result"]["state"] == "committed" &&
              reconciled["result"]["result"] == "saved",
          "Committed result was not retained across disconnect.");
}

void testSocketDisconnectDuringCommit() {
    auto listener = CreatePrivateUnixListener();
    const auto credential = GenerateCredential();
    Ownership owner(credential, "runner", Permission::Writer, "document");
    const DocumentVersion version{"document", 0, 0};
    auto connectClient = [&] {
        const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        check(fd >= 0, "Could not create commit-boundary socket.");
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        const auto endpoint = listener->Endpoint();
        std::memcpy(address.sun_path, endpoint.c_str(), endpoint.size() + 1);
        check(connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0,
              "Could not connect commit-boundary socket.");
        return fd;
    };
    auto exchange = [&](int fd, ServerConnection& server, const Json& value) {
        const auto frame = EncodeFrame(value.dump());
        check(send(fd, frame.data(), frame.size(), MSG_NOSIGNAL) == static_cast<ssize_t>(frame.size()),
              "Could not send commit-boundary request.");
        FrameDecoder decoder;
        const auto deadline = ServerHandshake::Clock::now() + std::chrono::seconds(5);
        while (ServerHandshake::Clock::now() < deadline) {
            server.Pump();
            std::array<std::byte, 4096> bytes{};
            const auto count = recv(fd, bytes.data(), bytes.size(), MSG_DONTWAIT);
            check(count > 0 || (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)),
                  "Commit-boundary reply connection failed.");
            if (count > 0) decoder.Feed(std::span(bytes).first(count));
            if (const auto payload = decoder.Pop()) return Json::parse(*payload);
            std::this_thread::yield();
        }
        throw std::runtime_error("Commit-boundary reply timed out.");
    };
    const int client = connectClient();
    ServerConnection server(listener->Accept(), owner);
    check(exchange(client, server, request(credential))["type"] == "handshake_ok",
          "Commit-boundary client did not authenticate.");
    const auto session = *server.Session();
    const auto lease = owner.AcquireWriter(session, "document");
    owner.Submit(session, lease, "during", "body", version);
    Worker worker(owner);
    int commits = 0;
    std::promise<void> commitEntered;
    auto entered = commitEntered.get_future();
    // Close only after the commit callback is entered, before it returns.
    auto disconnect = std::async(std::launch::async, [&] {
        if (entered.wait_for(std::chrono::seconds(5)) != std::future_status::ready) return false;
        return close(client) == 0;
    });
    const auto ownerThread = std::this_thread::get_id();
    worker.Start(session, lease, "during", [&](std::stop_token) {
        return PreparedOperation{[&] {
            check(std::this_thread::get_id() == ownerThread, "Commit escaped its owning thread.");
            commitEntered.set_value();
            check(disconnect.get(), "Client did not close during the commit callback.");
            ++commits;
        }, "saved"};
    });
    std::optional<RequestStatus> result;
    const auto deadline = ServerHandshake::Clock::now() + std::chrono::seconds(5);
    while (!(result = worker.Poll(version))) {
        check(ServerHandshake::Clock::now() < deadline, "Commit-boundary worker timed out.");
        std::this_thread::yield();
    }
    check(result->state == RequestState::Committed && commits == 1,
          "A socket closing during commit lost the committed outcome.");
    check(server.Pump() == ConnectionState::Closed && !owner.IsWriterActive(),
          "Post-commit pump did not observe disconnect and revoke the lease.");
    const int reconnected = connectClient();
    ServerConnection second(listener->Accept(), owner);
    check(exchange(reconnected, second, request(credential))["type"] == "handshake_ok",
          "Commit-boundary reconnect did not authenticate.");
    const auto status = exchange(reconnected, second,
        {{"type", "request"}, {"id", "status"}, {"method", "request.status"},
         {"params", {{"request_id", "during"}}}});
    check(status["result"]["state"] == "committed" && status["result"]["result"] == "saved" && commits == 1,
          "Socket reconciliation lost or repeated the commit.");
    close(reconnected);
}

void testRequestBackpressure() {
    const auto credential = GenerateCredential();
    Ownership owner(credential, "runner", Permission::ReadOnly, "document");
    auto stream = std::make_unique<FakeStream>();
    auto* io = stream.get();
    io->chunk = 4096;
    io->input = EncodeFrame(request(credential).dump());
    ServerConnection connection(std::move(stream), owner);
    check(connection.Pump() == ConnectionState::Ready, "Backpressure handshake failed.");
    io->output.clear();
    io->blockWrites = true;
    const auto frame = EncodeFrame(
        R"({"type":"request","id":"same","method":"missing","params":{}})");
    io->input.insert(io->input.end(), frame.begin(), frame.end());
    io->input.insert(io->input.end(), frame.begin(), frame.end());
    for (int i = 0; i < 4; ++i) connection.Pump();
    check(io->output.empty(), "Blocked connection wrote data.");
    io->blockWrites = false;
    for (int i = 0; i < 4; ++i) connection.Pump();
    FrameDecoder decoder;
    decoder.Feed(io->output);
    const auto first = decoder.Pop();
    const auto second = decoder.Pop();
    check(first && second && Json::parse(*first)["error"]["code"] == "capability" &&
              Json::parse(*second)["error"]["code"] == "conflict",
          "Pending duplicate request was not rejected.");
    io->input.push_back(std::byte{0});
    io->closed = true;
    bool failed = false;
    try { connection.Pump(); } catch (const std::runtime_error&) { failed = true; }
    check(failed && connection.State() == ConnectionState::Closed,
          "Truncated frame did not close the connection.");
}

void testNativeProgressBackpressure() {
    const auto credential = GenerateCredential();
    Ownership owner(credential, "runner", Permission::Writer, "document");
    auto stream = std::make_unique<FakeStream>();
    auto* io = stream.get();
    io->chunk = 4096;
    io->input = EncodeFrame(request(credential).dump());
    ServerConnection connection(std::move(stream), owner);
    check(connection.Pump() == ConnectionState::Ready, "Progress test handshake failed.");
    io->output.clear();
    const auto session = *connection.Session();
    const auto lease = owner.AcquireWriter(session, "document");
    owner.Submit(session, lease, "mutation", "body", {"document", 0, 0});
    owner.Begin(session, lease, "mutation");
    io->blockWrites = true;
    const NativeProgress progress{NativeStage::Retrying, 2, 32 * 1024 * 1024};
    for (std::size_t i = 0; i < maxQueuedFrames; ++i) {
        check(connection.PublishProgress("mutation", progress), "Progress queue filled too early.");
    }
    check(!connection.PublishProgress("mutation", progress),
          "Progress exceeded the bounded output queue.");
    check(connection.Pump() == ConnectionState::Ready && io->output.empty(),
          "Blocked progress delivery did not remain nonblocking.");
    io->blockWrites = false;
    FrameDecoder decoder;
    for (int i = 0; i < 10; ++i) connection.Pump();
    decoder.Feed(io->output);
    io->output.clear();
    for (std::size_t i = 0; i < maxQueuedFrames; ++i) {
        const auto frame = decoder.Pop();
        check(frame.has_value(), "Queued progress was lost.");
        const auto event = Json::parse(*frame);
        check(event["request_id"] == "mutation" && event["stage"] == "retrying" &&
              event["attempt"] == 2 && event["fraction"] == 0 &&
              event["worker_memory_limit_bytes"] == "33554432",
              "Retry progress was incorrectly encoded.");
    }
    check(!decoder.Pop(), "Rejected progress was unexpectedly queued.");
    owner.Cancel(session, "mutation");
    bool rejected = false;
    try { connection.PublishProgress("mutation", progress); }
    catch (const std::logic_error&) { rejected = true; }
    check(rejected, "Cancelled request continued to publish progress.");
    owner.FinishCancelledPreparation("mutation");
}

void testRequestQueueLimit() {
    const auto credential = GenerateCredential();
    Ownership owner(credential, "runner", Permission::ReadOnly, "document");
    auto stream = std::make_unique<FakeStream>();
    auto* io = stream.get();
    io->chunk = 4096;
    io->input = EncodeFrame(request(credential).dump());
    ServerConnection connection(std::move(stream), owner);
    check(connection.Pump() == ConnectionState::Ready, "Queue test handshake failed.");
    io->output.clear();
    io->blockWrites = true;
    for (std::size_t i = 0; i < maxQueuedFrames; ++i) {
        Json requestValue = {{"type", "request"}, {"id", std::to_string(i)},
                             {"method", "not.available"}, {"params", Json::object()}};
        const auto frame = EncodeFrame(requestValue.dump());
        io->input.insert(io->input.end(), frame.begin(), frame.end());
    }
    for (int i = 0; i < 10; ++i) connection.Pump();
    io->blockWrites = false;
    for (int i = 0; i < 10; ++i) connection.Pump();
    FrameDecoder decoder;
    decoder.Feed(io->output);
    for (std::size_t i = 0; i < maxQueuedFrames; ++i) {
        const auto response = decoder.Pop();
        check(response && Json::parse(*response)["id"] == std::to_string(i),
              "Backpressure lost or reordered a response.");
    }
    check(!decoder.Pop(), "Unexpected response after bounded queue test.");
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--closed-fd") {
        const int fd = std::stoi(argv[2]);
        return fcntl(fd, F_GETFD) == -1 && errno == EBADF ? 0 : 1;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--provision-child") {
        try {
            const auto info = ReadConnectionInfo(3);
            Credential expected{};
            for (std::size_t i = 0; i < expected.size(); ++i) {
                expected[i] = static_cast<std::byte>(i + 1);
            }
            return info.endpoint == "/tmp/oswald-test/socket" && info.client == "runner" &&
                           info.credential == expected ? 0 : 1;
        } catch (const std::exception&) { return 2; }
    }
    try {
        testProvisioning();
        testHandshake();
        testInvalidHandshakes();
        testUnixHandshake();
        testRequestConnection();
        testSocketDisconnectDuringCommit();
        testRequestBackpressure();
        testNativeProgressBackpressure();
        testRequestQueueLimit();
        std::cout << "Automation handshake tests passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Automation handshake test failed: " << error.what() << '\n';
        return 1;
    }
}
