#include "AutomationHost.hpp"
#include "ApplicationConfig.hpp"
#include "AutomationManagedRunner.hpp"
#include "CameraController.hpp"
#include "GlobeRenderer.hpp"
#include "OperationsService.hpp"
#include "ProjectFile.hpp"

#include <GLFW/glfw3.h>
#include <nlohmann/json.hpp>

#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cerrno>
#include <cmath>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <numbers>
#include <thread>

namespace {

using namespace automation;
using Json = nlohmann::json;
constexpr std::size_t mib = 1024 * 1024;

void check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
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

class Peer {
public:
    Host& host;
    int client = -1;
    std::vector<Json> events;
    FrameDecoder decoder;

    Peer(Host& host, const ConnectionInfo& info) : host(host) {
        client = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        check(client >= 0, "Could not create mutation test socket.");
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        std::memcpy(address.sun_path, info.endpoint.c_str(), info.endpoint.size() + 1);
        check(connect(client, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0,
              "Could not connect mutation test socket.");
    }
    ~Peer() { if (client >= 0) close(client); }
    Peer(const Peer&) = delete;
    Peer& operator=(const Peer&) = delete;

    Json Authenticate(const ConnectionInfo& info) {
        return Exchange({{"type", "handshake"},
            {"protocol", {{"major", 1}, {"minor", 0}}}, {"api", {{"major", 1}, {"minor", 0}}},
            {"client", info.client}, {"credential", hex(info.credential)}});
    }
    void Send(const Json& value) {
        const auto frame = EncodeFrame(value.dump());
        SendBytes(frame);
    }
    void SendBytes(std::span<const std::byte> bytes) {
        check(send(client, bytes.data(), bytes.size(), MSG_NOSIGNAL) ==
              static_cast<ssize_t>(bytes.size()), "Could not send mutation test request.");
    }
    Json Exchange(const Json& value) {
        Send(value);
        return ReadReply();
    }
    Json ReadReply() {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (std::chrono::steady_clock::now() < deadline) {
            host.Pump();
            std::array<std::byte, 4096> buffer;
            const auto received = recv(client, buffer.data(), buffer.size(), MSG_DONTWAIT);
            check(received != 0 && (received >= 0 || errno == EAGAIN || errno == EWOULDBLOCK),
                  "Mutation test connection unexpectedly closed or failed.");
            if (received > 0) decoder.Feed(std::span(buffer).first(received));
            std::optional<Json> reply;
            while (const auto message = decoder.Pop()) {
                auto decoded = Json::parse(*message);
                if (decoded["type"] == "event") events.push_back(std::move(decoded));
                else reply = std::move(decoded);
            }
            if (reply) return *reply;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        throw std::runtime_error("Mutation test reply timed out.");
    }
    void AwaitClosed() {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (std::chrono::steady_clock::now() < deadline) {
            host.Pump();
            std::array<std::byte, 4096> buffer{};
            const auto received = recv(client, buffer.data(), buffer.size(), MSG_DONTWAIT);
            if (received == 0 || (received < 0 && errno == ECONNRESET)) return;
            check(received > 0 || errno == EAGAIN || errno == EWOULDBLOCK,
                  "Unexpected receive failure awaiting protocol rejection.");
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        throw std::runtime_error("Rejected client connection was not closed.");
    }
    Json Request(std::string id, std::string method, Json params) {
        return Exchange({{"type", "request"}, {"id", std::move(id)},
                         {"method", std::move(method)}, {"params", std::move(params)}});
    }
};

class Fixture {
public:
    SphericalGrid grid{GridOptions{1000, 0.0, 43}};
    GlobeRenderer renderer{std::filesystem::path(OSWALD_RESOURCE_DIR) / "shaders"};
    UndoStack history;
    OperationsService operations{grid, renderer, history};
    bool gated = false;
    bool allowGate = true;
    std::size_t releases = 0;
    std::vector<std::string> errors;
    Host host;
    ConnectionInfo info;
    std::unique_ptr<Peer> peer;
    std::string lease;

    explicit Fixture(ApplicationConfig config = {1024 * mib, 2048ULL * mib},
                     std::filesystem::path executable = OSWALD_NATIVE_WORKER,
                     Permission permission = Permission::Writer, bool enableInput = false)
        : host(operations, config, [&](auto message) { errors.emplace_back(message); },
               [&] { if (!allowGate || gated) return false; gated = true; return true; },
               [&] { check(gated, "Gate released twice."); gated = false; ++releases; },
               std::move(executable)) {
        renderer.UploadGrid(*grid.GetSnapshot());
        if (enableInput) host.EnableDataValueInput();
        const auto pipe = host.Start("runner", permission);
        info = ReadConnectionInfo(pipe.ReadFd());
        peer = std::make_unique<Peer>(host, info);
        const auto hello = peer->Authenticate(info);
        check(hello["type"] == "handshake_ok", "Mutation fixture did not authenticate.");
        const auto& capabilities = hello["capabilities"];
        check(std::find(capabilities.begin(), capabilities.end(), "mapper.sample") != capabilities.end(),
              "Mapper capability was not advertised.");
        check((std::find(capabilities.begin(), capabilities.end(), "brushes.fill") !=
               capabilities.end()) == (permission == Permission::Writer),
              "Mutation capabilities do not match run permission.");
        check((std::find(capabilities.begin(), capabilities.end(), "selection.by_radius") !=
               capabilities.end()) == (permission == Permission::Writer),
              "Radius selection capability does not match run permission.");
        check((std::find(capabilities.begin(), capabilities.end(), "input.data_value") !=
               capabilities.end()) == enableInput,
              "Data input capability does not match host configuration.");
        for (const auto* capability : {"input.float_slider", "input.integer_slider", "input.integer_spin",
                                       "input.choice", "input.layers"}) {
            check((std::find(capabilities.begin(), capabilities.end(), capability) != capabilities.end()) == enableInput,
                  "Input capability does not match host configuration.");
        }
        check(hello["limits"]["preparation_limit_bytes"] ==
                  std::to_string(config.automationPreparationLimitBytes) &&
              hello["limits"]["automation_history_limit_bytes"] ==
                  std::to_string(config.automationHistoryLimitBytes) &&
              hello["limits"]["max_pending_requests"] == maxQueuedFrames &&
              hello["limits"]["max_executing_mutations"] == 1,
              "Host handshake did not advertise its effective configured limits.");
        if (permission == Permission::Writer) Acquire();
    }
    ~Fixture() { peer.reset(); host.Stop(); }
    void Acquire() {
        lease = Request("acquire", "writer.acquire", {{"document_id", grid.GetDocumentId()}})
                    ["result"]["writer_lease_id"].get<std::string>();
    }
    void Reconnect() {
        peer.reset();
        peer = std::make_unique<Peer>(host, info);
        check(peer->Authenticate(info)["type"] == "handshake_ok", "Reconnect failed.");
    }
    Json Request(std::string id, std::string method, Json params) {
        return peer->Request(std::move(id), std::move(method), std::move(params));
    }
    Json Parameters(bool target = true) const {
        Json result{{"document_id", grid.GetDocumentId()},
            {"expected_revision", std::to_string(grid.GetDocumentRevision())},
            {"expected_mesh_revision", std::to_string(grid.GetMeshRevision())},
            {"writer_lease_id", lease}};
        if (target) result["layer"] = grid.GetActiveLayer().GetIdentity()->value;
        return result;
    }
    Json Wait(std::string_view id) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (std::chrono::steady_clock::now() < deadline) {
            auto result = Request("status", "request.status", {{"request_id", id}})["result"];
            if (result["state"] != "preparing" && result["state"] != "queued") {
                while (gated && std::chrono::steady_clock::now() < deadline) {
                    host.Pump();
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
                check(!gated && host.PreparationBudget().Reserved() == 0,
                      "Completed mutation retained its gate or reservations.");
                return result;
            }
        }
        throw std::runtime_error("Native mutation completion timed out.");
    }
};

class WorkerFixture {
public:
    std::filesystem::path directory;
    std::filesystem::path executable;

    WorkerFixture() {
        std::string pattern = (std::filesystem::temp_directory_path() /
                               "oswald-lifecycle-XXXXXX").string();
        check(mkdtemp(pattern.data()) != nullptr, "Could not create worker fixture directory.");
        directory = pattern;
        executable = directory / "worker";
        std::filesystem::create_symlink(OSWALD_WORKER_FIXTURE, executable);
        Mode("result");
    }
    ~WorkerFixture() {
        for (const auto* name : {"worker", "mode", "ready", "release", "pid"}) {
            std::filesystem::remove(directory / name);
        }
        std::filesystem::remove(directory);
    }
    void Mode(std::string_view mode) {
        for (const auto* name : {"ready", "release", "pid"}) {
            std::filesystem::remove(directory / name);
        }
        std::ofstream file(directory / "mode");
        file << mode;
        file.close();
        check(static_cast<bool>(file), "Could not configure native worker fixture.");
    }
    void Await(Fixture& fixture) const {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (!std::filesystem::exists(directory / "ready")) {
            fixture.host.Pump();
            check(fixture.gated && std::chrono::steady_clock::now() < deadline,
                  "Native worker did not reach its barrier with the gate held.");
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        check(fixture.gated && fixture.host.PreparationBudget().Reserved() > 0 &&
              fixture.history.Size() == 0, "Held native preparation released resources or committed.");
    }
    void Release() const {
        std::ofstream file(directory / "release");
        file << "release\n";
        file.close();
        check(static_cast<bool>(file), "Could not release native worker fixture.");
    }
    void CheckReaped() const {
        pid_t pid = -1;
        std::ifstream file(directory / "pid");
        check(static_cast<bool>(file >> pid) && pid > 0, "Worker fixture did not publish its PID.");
        check(kill(pid, 0) == -1 && errno == ESRCH, "Native worker survived completion/cancellation.");
        int status = 0;
        check(waitpid(pid, &status, WNOHANG) == -1 && errno == ECHILD,
              "Native worker was not reaped.");
    }
};

Json fillParameters(const Fixture& fixture, float value = 88) {
    auto params = fixture.Parameters();
    params.update({{"id", "fill"}, {"operation", "replace"}, {"value_ft", value}});
    return params;
}

void checkUnchanged(const Fixture& fixture, std::uint64_t revision) {
    const auto& layer = fixture.grid.GetElevationLayer();
    check(fixture.grid.GetDocumentRevision() == revision && fixture.history.Size() == 0 &&
          fixture.history.AutomationRetainedBytes() == 0 && !fixture.grid.GetSnapshot()->HasSelection() &&
          std::all_of(layer.GetValues().begin(), layer.GetValues().end(), [](float v) { return v == 0; }) &&
          std::all_of(layer.GetValidity().begin(), layer.GetValidity().end(), [](auto v) { return v == 1; }),
          "Discarded native work changed the document or history.");
}

void checkRecovery(Fixture& fixture, WorkerFixture& worker, std::size_t expectedErrors = 0) {
    worker.Mode("normal");
    const auto releases = fixture.releases;
    check(fixture.Request("recovery", "filters.apply", fillParameters(fixture))["result"]["state"] ==
          "preparing", "A cleaned-up host did not admit another mutation.");
    const auto status = fixture.Wait("recovery");
    const auto& layer = fixture.grid.GetElevationLayer();
    check(status["state"] == "committed" && fixture.history.Size() == 1 &&
          fixture.releases == releases + 1 &&
          std::all_of(layer.GetValues().begin(), layer.GetValues().end(), [](float v) { return v == 88; }) &&
          std::all_of(layer.GetValidity().begin(), layer.GetValidity().end(), [](auto v) { return v == 1; }),
          "A subsequent native mutation did not commit.");
    worker.CheckReaped();
    check(fixture.history.Undo() && fixture.grid.GetElevationLayer().GetValues()[0] == 0 &&
          fixture.history.Redo() && fixture.grid.GetElevationLayer().GetValues()[0] == 88,
          "Recovered mutation did not retain working undo/redo.");
    check(fixture.errors.size() == expectedErrors, "Recovery produced an unexpected host error.");
}

void testNativeFailureRecovery() {
    for (const auto* mode : {"crash", "size", "nan", "validity"}) {
        WorkerFixture worker;
        worker.Mode(mode);
        Fixture fixture({1024 * mib, 2048ULL * mib}, worker.executable);
        const auto revision = fixture.grid.GetDocumentRevision();
        const auto params = fillParameters(fixture);
        check(fixture.Request("broken", "filters.apply", params)["result"]["state"] == "preparing",
              "Native output failure test was not admitted.");
        const auto status = fixture.Wait("broken");
        const auto error = Json::parse(status["result"].get<std::string>());
        const auto expected = std::string_view(mode) == "crash" ? "terminated unexpectedly" :
            std::string_view(mode) == "size" ? "invalid output size" : "invalid values";
        check(status["state"] == "failed" && error["code"] == "operation" &&
              error["message"].get<std::string>().find(expected) != std::string::npos &&
              fixture.releases == 1, "Invalid native output was not a cleaned-up structured failure.");
        checkUnchanged(fixture, revision);
        worker.CheckReaped();
        check(fixture.Request("broken", "filters.apply", params)["result"] == status &&
              fixture.releases == 1, "A failed duplicate was executed again.");
        checkRecovery(fixture, worker);
    }
}

void testCancellationBoundaries() {
    for (const auto* stage : {"before", "result"}) {
        WorkerFixture worker;
        worker.Mode(stage);
        Fixture fixture({1024 * mib, 2048ULL * mib}, worker.executable);
        const auto revision = fixture.grid.GetDocumentRevision();
        const auto params = fillParameters(fixture);
        check(fixture.Request("cancel-boundary", "filters.apply", params)["result"]["state"] == "preparing",
              "Boundary cancellation was not admitted.");
        worker.Await(fixture);
        check(fixture.Request("cancel-boundary", "filters.apply", params)["result"]["state"] == "preparing" &&
              fixture.releases == 0, "In-flight duplicate started another operation.");
        auto different = params;
        different["value_ft"] = 99;
        check(fixture.Request("cancel-boundary", "filters.apply", different)["error"]["code"] == "conflict",
              "In-flight duplicate accepted different parameters.");
        check(fixture.Request("other", "filters.apply", params)["error"]["code"] == "conflict",
              "A second mutation bypassed the occupied preparation slot.");
        check(fixture.Request("cancel", "request.cancel", {{"request_id", "cancel-boundary"}})
                  ["result"]["state"] == "cancelled", "Boundary cancellation was not acknowledged.");
        check(fixture.Wait("cancel-boundary")["state"] == "cancelled" && fixture.releases == 1,
              "Boundary cancellation did not release its resources exactly once.");
        worker.CheckReaped();
        checkUnchanged(fixture, revision);
        check(fixture.Request("cancel-boundary", "filters.apply", params)["result"]["state"] == "cancelled" &&
              fixture.releases == 1, "Cancelled duplicate was executed again.");
        checkRecovery(fixture, worker);
    }
}

void testLeaseReleaseWhilePreparing() {
    WorkerFixture worker;
    Fixture fixture({1024 * mib, 2048ULL * mib}, worker.executable);
    const auto revision = fixture.grid.GetDocumentRevision();
    const auto params = fillParameters(fixture);
    check(fixture.Request("released", "filters.apply", params)["result"]["state"] == "preparing",
          "Lease-release test was not admitted.");
    worker.Await(fixture);
    check(fixture.Request("release", "writer.release", {{"writer_lease_id", fixture.lease}})
              ["result"] == Json::object(), "Writer release was not acknowledged.");
    check(fixture.Wait("released")["state"] == "cancelled" && fixture.releases == 1,
          "Lease release did not cancel its native work.");
    worker.CheckReaped();
    checkUnchanged(fixture, revision);
    fixture.Acquire();
    check(fixture.Request("old-lease", "filters.apply", params)["error"]["code"] == "conflict",
          "Released lease was reused.");
    checkRecovery(fixture, worker);
}

void testMeshRevisionWhilePreparing() {
    WorkerFixture worker;
    Fixture fixture({1024 * mib, 2048ULL * mib}, worker.executable);
    check(fixture.Request("mesh", "filters.apply", fillParameters(fixture))["result"]["state"] == "preparing",
          "Mesh revision test was not admitted.");
    worker.Await(fixture);
    // Simulate an out-of-band change despite the UI gate.
    fixture.grid.AdvanceMeshRevision();
    const auto revision = fixture.grid.GetDocumentRevision();
    worker.Release();
    const auto status = fixture.Wait("mesh");
    check(status["state"] == "failed" &&
          Json::parse(status["result"].get<std::string>())["code"] == "conflict" && fixture.releases == 1,
          "A native result with stale mesh authority was committed.");
    worker.CheckReaped();
    checkUnchanged(fixture, revision);
    checkRecovery(fixture, worker);
}

void testHistoryPreflightWhilePreparing() {
    class ExistingHistory final : public UndoableCommand {
        void redo() override {}
        void undo() override {}
    };
    WorkerFixture worker;
    Fixture probe;
    const auto limit = probe.operations.HistoryBytesUpperBound(true);
    Fixture fixture({1024 * mib, limit}, worker.executable);
    const auto revision = fixture.grid.GetDocumentRevision();
    check(fixture.Request("history", "filters.apply", fillParameters(fixture))["result"]["state"] == "preparing",
          "History preflight test was not admitted.");
    worker.Await(fixture);
    // Occupy the budget after capture without altering the document revision.
    fixture.history.ExecuteAutomation(std::make_unique<ExistingHistory>(), limit, limit);
    worker.Release();
    const auto status = fixture.Wait("history");
    check(status["state"] == "failed" &&
          Json::parse(status["result"].get<std::string>())["code"] == "operation" &&
          fixture.releases == 1 && fixture.grid.GetDocumentRevision() == revision &&
          fixture.grid.GetElevationLayer().GetValues()[0] == 0 && fixture.history.Size() == 1 &&
          fixture.history.AutomationRetainedBytes() == limit,
          "Late history rejection applied an edit, evicted history, or became indeterminate.");
    worker.CheckReaped();
    check(fixture.history.Undo() && fixture.history.Redo(), "Late rejection damaged existing undo/redo.");
    fixture.history.Clear();
    checkRecovery(fixture, worker);
}

void testDisconnectAndSessionIsolation() {
    for (const auto* stage : {"before", "result"}) {
        WorkerFixture worker;
        worker.Mode(stage);
        Fixture fixture({1024 * mib, 2048ULL * mib}, worker.executable);
        Peer observer(fixture.host, fixture.info);
        check(observer.Authenticate(fixture.info)["type"] == "handshake_ok", "Observer did not authenticate.");
        check(observer.Request("acquire", "writer.acquire", {{"document_id", fixture.grid.GetDocumentId()}})
                  ["error"]["code"] == "conflict", "Second connection stole the writer lease.");
        const auto revision = fixture.grid.GetDocumentRevision();
        const auto oldParams = fillParameters(fixture);
        check(fixture.Request("disconnected", "filters.apply", oldParams)["result"]["state"] == "preparing",
              "Disconnect test was not admitted.");
        worker.Await(fixture);
        check(observer.Request("query", "project.info", Json::object())["result"]["document_id"] ==
              fixture.grid.GetDocumentId(), "Query was blocked by held native preparation.");
        check(observer.Request("cancel", "request.cancel", {{"request_id", "disconnected"}})
                  ["error"]["code"] == "conflict", "Another session cancelled the owner's operation.");
        check(observer.events.empty(), "Native progress leaked to another session.");
        fixture.peer.reset();
        fixture.host.Pump();
        fixture.Reconnect();
        check(fixture.Wait("disconnected")["state"] == "cancelled" && fixture.releases == 1,
              "Disconnected native work committed or failed to clean up.");
        worker.CheckReaped();
        checkUnchanged(fixture, revision);
        fixture.Acquire();
        check(fixture.Request("old-lease", "filters.apply", oldParams)["error"]["code"] == "conflict",
              "Reconnected session reused a revoked lease.");
        // Closing with unread progress may produce ECONNRESET rather than EOF.
        check(fixture.errors.size() <= 1 &&
              (fixture.errors.empty() ||
               (fixture.errors.front().starts_with("Automation connection failed:") &&
                (fixture.errors.front().ends_with("Connection reset by peer") ||
                 fixture.errors.front().ends_with("Broken pipe")))),
              "Disconnect produced an unrelated host failure.");
        checkRecovery(fixture, worker, fixture.errors.size());
        check(observer.Request("status", "request.status", {{"request_id", "recovery"}})
                  ["result"]["state"] == "committed" && observer.events.empty(),
              "Reconciled result or progress routing was incorrect.");
    }
}

void testStopAndRestartBoundaries() {
    for (const auto* stage : {"before", "result"}) {
        WorkerFixture worker;
        worker.Mode(stage);
        Fixture fixture({1024 * mib, 2048ULL * mib}, worker.executable);
        const auto revision = fixture.grid.GetDocumentRevision();
        check(fixture.Request("stopped", "filters.apply", fillParameters(fixture))["result"]["state"] ==
              "preparing", "Stop test was not admitted.");
        worker.Await(fixture);
        const auto oldInfo = fixture.info;
        fixture.host.Stop();
        check(!fixture.host.Running() && !fixture.gated && fixture.releases == 1 &&
              fixture.host.PreparationBudget().Reserved() == 0 &&
              !std::filesystem::exists(oldInfo.endpoint), "Stop retained run resources.");
        worker.CheckReaped();
        checkUnchanged(fixture, revision);
        fixture.host.Stop();
        check(fixture.releases == 1, "Repeated Stop released the gate twice.");
        const auto pipe = fixture.host.Start("runner", Permission::Writer);
        fixture.info = ReadConnectionInfo(pipe.ReadFd());
        check(fixture.info.credential != oldInfo.credential && fixture.info.endpoint != oldInfo.endpoint,
              "Restart reused provisioned connection authority.");
        auto staleInfo = oldInfo;
        staleInfo.endpoint = fixture.info.endpoint;
        {
            Peer stale(fixture.host, staleInfo);
            check(stale.Authenticate(staleInfo)["type"] == "handshake_error",
                  "Old run credential authenticated to a restarted host.");
        }
        fixture.Reconnect();
        fixture.Acquire();
        check(fixture.Request("status", "request.status", {{"request_id", "stopped"}})
                  ["error"]["code"] == "stale_handle", "New run retained an old run's request IDs.");
        checkRecovery(fixture, worker);
    }
}

void testReplacementWhilePreparing() {
    WorkerFixture worker;
    Fixture fixture({1024 * mib, 2048ULL * mib}, worker.executable);
    check(fixture.Request("replace", "filters.apply", fillParameters(fixture))["result"]["state"] ==
          "preparing", "Replacement test was not admitted.");
    worker.Await(fixture);
    const auto endpoint = fixture.info.endpoint;
    SphericalGrid replacement({1000, 0.0, 99});
    ProjectFile::Install(fixture.grid, replacement);
    const auto newDocument = fixture.grid.GetDocumentId();
    const auto revision = fixture.grid.GetDocumentRevision();
    fixture.host.Pump();
    check(!fixture.host.Running() && !fixture.gated && fixture.releases == 1 &&
          fixture.host.PreparationBudget().Reserved() == 0 && !std::filesystem::exists(endpoint) &&
          fixture.grid.GetDocumentId() == newDocument && fixture.errors.size() == 1,
          "Document replacement retained old authority or resources.");
    worker.CheckReaped();
    checkUnchanged(fixture, revision);
}

void testCommitReconciliationAfterDisconnect() {
    Fixture fixture;
    check(fixture.Request("committed", "filters.apply", fillParameters(fixture))["result"]["state"] ==
          "preparing", "Post-commit disconnect test was not admitted.");
    // Let the host commit without consuming progress or querying its result.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (fixture.gated && std::chrono::steady_clock::now() < deadline) {
        fixture.host.Pump();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    check(!fixture.gated && fixture.history.Size() == 1, "Unobserved mutation did not commit.");
    fixture.peer.reset();
    fixture.host.Pump();
    fixture.Reconnect();
    check(fixture.Wait("committed")["state"] == "committed" && fixture.history.Size() == 1 &&
          fixture.releases == 1 && fixture.grid.GetElevationLayer().GetValues()[0] == 88,
          "Reconnect lost or repeated an unobserved commit.");
    check(fixture.peer->events.empty(), "Reconnect replayed old progress.");
    check(fixture.history.Undo() && fixture.grid.GetElevationLayer().GetValues()[0] == 0,
          "Committed mutation stopped being undoable after disconnect.");
}

void testReadOnlyHost() {
    Fixture fixture({1024 * mib, 2048ULL * mib}, OSWALD_NATIVE_WORKER, Permission::ReadOnly);
    check(fixture.Request("query", "project.info", Json::object())["result"]["document_id"] ==
          fixture.grid.GetDocumentId(), "Read-only host could not query.");
    check(fixture.Request("acquire", "writer.acquire", {{"document_id", fixture.grid.GetDocumentId()}})
              ["error"]["code"] == "connection", "Read-only connection acquired a writer lease.");
    fixture.lease = "1";
    check(fixture.Request("mutation", "filters.apply", fillParameters(fixture))["error"]["code"] ==
          "conflict", "Read-only connection mutated using a guessed lease.");
    check(!fixture.gated && fixture.releases == 0 && fixture.history.Size() == 0 &&
          fixture.host.PreparationBudget().Reserved() == 0, "Read-only rejection allocated mutation resources.");
}

void testNoopMutations() {
    Fixture fixture;
    const auto revision = fixture.grid.GetDocumentRevision();
    check(fixture.Request("noop-clear", "selection.clear", fixture.Parameters(false))["result"]["state"] ==
          "preparing", "No-op clear was not admitted.");
    auto status = fixture.Wait("noop-clear");
    check(status["state"] == "committed" &&
          Json::parse(status["result"].get<std::string>())["changed"] == false,
          "No-op clear reported an edit.");
    checkUnchanged(fixture, revision);
    check(fixture.Request("noop-fill", "filters.apply", fillParameters(fixture, 0))["result"]["state"] ==
          "preparing", "No-op fill was not admitted.");
    status = fixture.Wait("noop-fill");
    check(status["state"] == "committed" &&
          Json::parse(status["result"].get<std::string>())["changed"] == false && fixture.releases == 2,
          "No-op fill reported an edit or leaked its gate.");
    checkUnchanged(fixture, revision);
}

void testProtocolAcceptance() {
    Fixture fixture;
    const auto revision = fixture.grid.GetDocumentRevision();
    const Json hello{{"type", "handshake"},
        {"protocol", {{"major", 1}, {"minor", 0}}}, {"api", {{"major", 1}, {"minor", 0}}},
        {"client", fixture.info.client}, {"credential", hex(fixture.info.credential)}};
    for (const auto* version : {"protocol", "api"}) {
        Peer rejected(fixture.host, fixture.info);
        auto incompatible = hello;
        incompatible[version]["major"] = 2;
        check(rejected.Exchange(incompatible)["type"] == "handshake_error",
              "Incompatible major version was accepted over the socket.");
        rejected.AwaitClosed();
    }
    {
        Peer rejected(fixture.host, fixture.info);
        auto unauthorized = fixture.info;
        unauthorized.credential[0] ^= std::byte{1};
        check(rejected.Authenticate(unauthorized)["type"] == "handshake_error",
              "Incorrect credential was accepted over the socket.");
        rejected.AwaitClosed();
    }
    {
        Peer rejected(fixture.host, fixture.info);
        const auto oversized = EncodeFrame(std::string(maxHandshakeBytes + 1, 'x'));
        rejected.SendBytes(oversized);
        check(rejected.ReadReply()["type"] == "handshake_error",
              "Oversized handshake was accepted over the socket.");
        rejected.AwaitClosed();
    }
    for (const auto* payload : {"{", R"({"type":"request","id":"one","id":"two","method":"project.info","params":{}})"}) {
        const auto frame = EncodeFrame(payload);
        fixture.peer->SendBytes(frame);
        check(fixture.peer->ReadReply()["error"]["code"] == "validation",
              "Malformed/duplicate-field JSON did not return a validation error.");
    }
    for (const auto header : {
            std::array{std::byte{0}, std::byte{0}, std::byte{0}, std::byte{0}},
            std::array{std::byte{0}, std::byte{0x10}, std::byte{0}, std::byte{1}}}) {
        Peer rejected(fixture.host, fixture.info);
        check(rejected.Authenticate(fixture.info)["type"] == "handshake_ok",
              "Bad-frame test did not authenticate.");
        rejected.SendBytes(header);
        rejected.AwaitClosed();
    }
    {
        Peer truncated(fixture.host, fixture.info);
        check(truncated.Authenticate(fixture.info)["type"] == "handshake_ok",
              "Truncated-frame test did not authenticate.");
        const auto frame = EncodeFrame(R"({"type":"request"})");
        truncated.SendBytes(std::span(frame).first(frame.size() - 1));
        check(shutdown(truncated.client, SHUT_WR) == 0, "Could not half-close truncated request.");
        truncated.AwaitClosed();
    }
    // A client stalled halfway through a handshake must not stall editor pumps
    // or an unrelated authenticated connection. No I/O timeout should be needed.
    {
        Peer stalled(fixture.host, fixture.info);
        const auto frame = EncodeFrame(hello.dump());
        stalled.SendBytes(std::span(frame).first(3));
        const auto start = ServerHandshake::Clock::now();
        for (int i = 0; i < 100; ++i) fixture.host.Pump(start);
        const auto elapsed = ServerHandshake::Clock::now() - start;
        check(elapsed < std::chrono::seconds(1), "Partial handshake blocked the owner thread.");
        check(fixture.Request("live", "project.info", Json::object())["result"]["document_id"] ==
              fixture.grid.GetDocumentId(), "Stalled handshake blocked an authenticated query.");
        fixture.host.Pump(start + handshakeTimeout);
        stalled.AwaitClosed();
        std::cout << "Acceptance: 100 partial-handshake pumps completed in "
                  << std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count()
                  << " us (limit 1000000 us).\n";
    }
    check(fixture.host.Running() && !fixture.gated && fixture.releases == 0 &&
          fixture.host.PreparationBudget().Reserved() == 0,
          "Rejected protocol clients disrupted the run or admitted mutation work.");
    checkUnchanged(fixture, revision);
    check(fixture.Request("healthy", "project.info", Json::object())["result"]["document_id"] ==
          fixture.grid.GetDocumentId(), "Protocol rejection left the host unusable.");
}

void testSocketRequestBurst() {
    Fixture fixture;
    constexpr std::size_t count = maxQueuedFrames * 2;
    std::vector<std::byte> burst;
    for (std::size_t i = 0; i < count; ++i) {
        const auto frame = EncodeFrame(Json{{"type", "request"}, {"id", std::to_string(i)},
            {"method", "not.available"}, {"params", Json::object()}}.dump());
        burst.insert(burst.end(), frame.begin(), frame.end());
    }
    fixture.peer->SendBytes(burst);
    for (int i = 0; i < 100; ++i) fixture.host.Pump();
    std::size_t receivedReplies = 0;
    const auto deadline = ServerHandshake::Clock::now() + std::chrono::seconds(5);
    while (receivedReplies < count && ServerHandshake::Clock::now() < deadline) {
        fixture.host.Pump();
        std::array<std::byte, 4096> buffer{};
        const auto bytes = recv(fixture.peer->client, buffer.data(), buffer.size(), MSG_DONTWAIT);
        check(bytes > 0 || (bytes < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)),
              "Bounded request burst closed the connection.");
        if (bytes > 0) fixture.peer->decoder.Feed(std::span(buffer).first(bytes));
        while (const auto payload = fixture.peer->decoder.Pop()) {
            const auto reply = Json::parse(*payload);
            check(reply["id"] == std::to_string(receivedReplies) &&
                  reply["error"]["code"] == "capability", "Burst replies were lost/reordered.");
            ++receivedReplies;
        }
        if (bytes < 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    check(receivedReplies == count && fixture.errors.empty() && fixture.history.Size() == 0,
          "Host did not drain a burst larger than its pending queue without losing replies.");
}

void testMutations() {
    Fixture fixture;
    auto params = fixture.Parameters();
    params.update({{"brush", "elevation"}, {"parameters", {{"Operation", "Replace"}, {"Elevation", 123}}}});
    const auto accepted = fixture.Request("brush", "brushes.fill", params);
    check(accepted["result"]["state"] == "preparing", "Brush was not admitted.");
    check(fixture.gated && fixture.host.PreparationBudget().Reserved() > 0,
          "Mutation was not gated and reserved.");
    auto done = fixture.Wait("brush");
    check(done["state"] == "committed" && Json::parse(done["result"].get<std::string>())["changed"] == true,
          "Brush did not commit.");
    check(!fixture.peer->events.empty(), "Native preparation progress did not reach the connection.");
    bool prepared = false;
    for (const auto& event : fixture.peer->events) {
        check(event["type"] == "event" && event["event"] == "progress" &&
              event["request_id"] == "brush" && event["phase"] == "preparation" &&
              event["attempt"].get<std::size_t>() >= 1 &&
              event["fraction"].get<double>() >= 0 && event["fraction"].get<double>() <= 1 &&
              event["worker_memory_limit_bytes"].is_string(),
              "Native progress event has an invalid shape.");
        if (event["stage"] == "prepared") {
            prepared = true;
            check(event["fraction"] == 1, "Prepared milestone was not complete.");
        }
    }
    check(prepared, "Final preparation milestone was not delivered.");
    check(fixture.history.Size() == 1 && fixture.grid.GetElevationLayer().GetValues()[0] == 123,
          "Brush did not produce native history and layer data.");
    const auto diagnostics = fixture.host.Diagnostics().Snapshot();
    check(diagnostics.find("native stage=starting attempt=1 worker_memory_limit_bytes=") != std::string::npos &&
          diagnostics.find("native stage=prepared attempt=") != std::string::npos &&
          diagnostics.find("mutation finished state=committed\n") != std::string::npos,
          "Native progress or completion did not reach run diagnostics.");
    const auto repeated = fixture.Request("brush", "brushes.fill", params);
    check(repeated["result"]["state"] == "committed" && fixture.history.Size() == 1,
          "Duplicate mutation executed twice.");
    params = fixture.Parameters();
    params.update({{"minimum_ft", 100}, {"maximum_ft", 150}, {"feather_percent", 0}});
    check(fixture.Request("select", "selection.by_value", params)["result"]["state"] == "preparing",
          "Selection not admitted.");
    check(fixture.Wait("select")["state"] == "committed" && fixture.grid.GetSnapshot()->HasSelection(),
          "Selection not committed.");
    params = fixture.Parameters();
    params.update({{"id", "fill"}, {"operation", "raise"}, {"value_ft", 10}});
    check(fixture.Request("fill", "filters.apply", params)["result"]["state"] == "preparing",
          "Filter not admitted.");
    check(fixture.Wait("fill")["state"] == "committed" &&
          fixture.grid.GetElevationLayer().GetValues()[0] == 133, "Filter result was wrong.");
    check(fixture.Request("clear", "selection.clear", fixture.Parameters(false))["result"]["state"] == "preparing",
          "Clear not admitted.");
    check(fixture.Wait("clear")["state"] == "committed" && !fixture.grid.GetSnapshot()->HasSelection(),
          "Clear not committed.");
    check(fixture.history.Size() == 4 && fixture.history.AutomationRetainedBytes() > 0,
          "Incorrect automation history accounting.");
    check(fixture.history.Undo() && fixture.grid.GetSnapshot()->HasSelection(), "Clear undo failed.");
    check(fixture.history.Undo() && fixture.grid.GetElevationLayer().GetValues()[0] == 123,
          "Terrain undo failed.");
    check(fixture.history.Redo() && fixture.grid.GetElevationLayer().GetValues()[0] == 133,
          "Terrain redo failed.");
    check(fixture.errors.empty(), "Host reported an unexpected error.");
}

void testRadiusSelection() {
    Fixture fixture;
    constexpr double longitude = 179.0;
    constexpr double latitude = 35.0;
    const double lon = longitude * std::numbers::pi / 180.0;
    const double lat = latitude * std::numbers::pi / 180.0;
    const glm::dvec3 center(std::cos(lat) * std::cos(lon),
                            std::cos(lat) * std::sin(lon), std::sin(lat));
    const auto original = fixture.grid.GetSnapshot();
    const double planetRadius = original->GetOptions().planetRadius;
    const double radius = planetRadius * std::numbers::pi / 2.0;
    auto params = fixture.Parameters(false);
    params.update({{"longitude_deg", longitude}, {"latitude_deg", latitude},
                   {"radius_km", radius}, {"falloff_percent", 50}});
    for (const auto& invalid : std::array<Json, 6>{
             Json{{"longitude_deg", 181}}, Json{{"latitude_deg", -91}},
             Json{{"radius_km", 0}}, Json{{"radius_km", -1}},
             Json{{"falloff_percent", 101}}, Json{{"longitude_deg", true}}}) {
        auto bad = params;
        bad.update(invalid);
        check(fixture.Request("invalid", "selection.by_radius", bad)["error"]["code"] == "validation",
              "Invalid radius selection was accepted.");
    }
    check(fixture.Request("radius", "selection.by_radius", params)["result"]["state"] == "preparing",
          "Radius selection not admitted.");
    check(fixture.Wait("radius")["state"] == "committed", "Radius selection did not commit.");
    const auto selected = fixture.grid.GetSnapshot();
    check(selected->HasSelection(), "Radius selection did not activate selection.");
    bool plateau = false, slope = false, outside = false;
    for (const auto& vertex : selected->GetVertices()) {
        const auto point = glm::normalize(glm::dvec3(vertex.position));
        const double distance = std::atan2(glm::length(glm::cross(center, point)),
                                           glm::dot(center, point)) * planetRadius;
        const double expected = std::clamp((radius - distance) / (radius * 0.5), 0.0, 1.0);
        check(std::abs(vertex.selectionWeight - expected) < 1e-5,
              "Radius selection differs from the expected spherical falloff.");
        plateau |= expected == 1;
        slope |= expected > 0 && expected < 1;
        outside |= expected == 0;
    }
    check(plateau && slope && outside, "Radius selection did not cover all falloff regions.");
    const auto expected = selected->GetVertices();
    check(fixture.history.Undo() && !fixture.grid.GetSnapshot()->HasSelection(),
          "Radius selection undo failed.");
    check(fixture.history.Redo(), "Radius selection redo failed.");
    const auto redone = fixture.grid.GetSnapshot();
    for (std::size_t i = 0; i < expected.size(); ++i)
        check(redone->GetVertices()[i].selectionWeight == expected[i].selectionWeight,
              "Radius selection redo changed weights.");

    params = fixture.Parameters(false);
    params.update({{"longitude_deg", 0}, {"latitude_deg", 90},
                   {"radius_km", planetRadius * 0.5}, {"falloff_percent", 0}});
    check(fixture.Request("hard", "selection.by_radius", params)["result"]["state"] == "preparing" &&
          fixture.Wait("hard")["state"] == "committed", "Hard radius selection failed.");
    for (const auto& vertex : fixture.grid.GetSnapshot()->GetVertices()) {
        const auto point = glm::normalize(glm::dvec3(vertex.position));
        const double distance = std::acos(std::clamp(point.z, -1.0, 1.0));
        check(vertex.selectionWeight == (distance <= 0.5 ? 1.0F : 0.0F),
              "Hard radius selection did not replace the previous mask.");
    }
    params = fixture.Parameters(false);
    params.update({{"longitude_deg", 0}, {"latitude_deg", 0},
                   {"radius_km", planetRadius}, {"falloff_percent", 100}});
    check(fixture.Request("full-falloff", "selection.by_radius", params)["result"]["state"] == "preparing" &&
          fixture.Wait("full-falloff")["state"] == "committed", "Full falloff selection failed.");
    for (const auto& vertex : fixture.grid.GetSnapshot()->GetVertices()) {
        const auto point = glm::normalize(glm::dvec3(vertex.position));
        const double distance = std::acos(std::clamp(point.x, -1.0, 1.0));
        const double weight = std::max(0.0, 1.0 - distance);
        check(std::abs(vertex.selectionWeight - weight) < 1e-5,
              "Full falloff selection produced the wrong weight.");
    }
    fixture.grid.DeactivateActiveLayer();
    params = fixture.Parameters(false);
    params.update({{"longitude_deg", -180}, {"latitude_deg", -90},
                   {"radius_km", planetRadius}, {"falloff_percent", 0}});
    check(fixture.Request("no-layer", "selection.by_radius", params)["result"]["state"] == "preparing" &&
          fixture.Wait("no-layer")["state"] == "committed",
          "Radius selection required an active layer.");
}

void testDataValueInput() {
    Fixture fixture({1024 * mib, 2048ULL * mib}, OSWALD_NATIVE_WORKER, Permission::ReadOnly, true);
    check(fixture.Request("invalid", "input.data_value", {{"logarithmic", 1}})["error"]["code"] == "validation",
          "Non-boolean logarithmic parameter was accepted.");
    check(fixture.Request("missing", "input.data_value", Json::object())["error"]["code"] == "validation",
          "Missing logarithmic parameter was accepted.");
    fixture.allowGate = false;
    check(fixture.Request("busy", "input.data_value", {{"logarithmic", false}})["error"]["code"] == "conflict",
          "Busy editor accepted an input dialog.");
    fixture.allowGate = true;
    const auto request = [&](const char* id, bool logarithmic) {
        fixture.peer->Send({{"type", "request"}, {"id", id}, {"method", "input.data_value"},
                            {"params", {{"logarithmic", logarithmic}}}});
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!fixture.host.PendingDataValue() && std::chrono::steady_clock::now() < deadline)
            fixture.host.Pump();
        const auto prompt = fixture.host.PendingDataValue();
        check(prompt.has_value() && prompt->logarithmic == logarithmic && !fixture.gated,
              "Data value prompt was not published.");
        return prompt->token;
    };
    const auto token = request("prompt", true);
    check(fixture.Request("other", "input.data_value", {{"logarithmic", false}})["error"]["code"] == "conflict",
          "Concurrent prompt was accepted.");
    check(fixture.Request("prompt", "input.data_value", {{"logarithmic", false}})["error"]["code"] == "conflict",
          "Duplicate pending request was accepted.");
    bool invalid = false;
    try { fixture.host.CompleteDataValue(token, 32768); }
    catch (const std::invalid_argument&) { invalid = true; }
    check(invalid && fixture.host.PendingDataValue().has_value(), "Out-of-range value was accepted.");
    fixture.host.CompleteDataValue(token, -32767);
    const auto result = fixture.peer->ReadReply();
    check(result["id"] == "prompt" && result["result"] == -32767, "Data value response was incorrect.");
    const auto cancel = request("cancel-input", false);
    fixture.host.CompleteDataValue(cancel, std::nullopt);
    check(fixture.peer->ReadReply()["error"]["code"] == "cancelled", "Input cancellation was not reported.");
    const auto disconnect = request("disconnect-input", false);
    fixture.peer.reset();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (fixture.host.PendingDataValue() && std::chrono::steady_clock::now() < deadline)
        fixture.host.Pump();
    check(!fixture.host.PendingDataValue(), "Disconnected input prompt was retained.");
    bool stale = false;
    try { fixture.host.CompleteDataValue(disconnect, 0); }
    catch (const std::logic_error&) { stale = true; }
    check(stale, "Disconnected input prompt could still complete.");
    check(fixture.errors.empty(), "Data input produced an unexpected host error.");

    Fixture writer({1024 * mib, 2048ULL * mib}, OSWALD_NATIVE_WORKER, Permission::Writer, true);
    writer.peer->Send({{"type", "request"}, {"id", "writer-prompt"}, {"method", "input.data_value"},
                       {"params", {{"logarithmic", false}}}});
    const auto writerDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!writer.host.PendingDataValue() && std::chrono::steady_clock::now() < writerDeadline)
        writer.host.Pump();
    check(writer.host.PendingDataValue().has_value(), "Writer prompt was not published.");
    check(writer.Request("blocked-edit", "selection.clear", writer.Parameters(false))["error"]["code"] == "conflict",
          "Mutation was admitted while an input dialog was pending.");
    writer.host.CompleteDataValue(writer.host.PendingDataValue()->token, 32767);
    check(writer.peer->ReadReply()["result"] == 32767, "Positive input boundary was not returned.");
}

void testAdditionalInput() {
    Fixture fixture({1024 * mib, 2048ULL * mib}, OSWALD_NATIVE_WORKER, Permission::ReadOnly, true);
    auto invalid = [&](const char* method, Json params) {
        check(fixture.Request("invalid", method, std::move(params))["error"]["code"] == "validation",
              "Invalid input parameters were accepted.");
    };
    invalid("input.float_slider", {{"minimum", 2}, {"maximum", 1}, {"logarithmic", false}});
    invalid("input.float_slider", {{"minimum", true}, {"maximum", 1}, {"logarithmic", false}});
    invalid("input.integer_slider", {{"minimum", -2147483649LL}, {"maximum", 1}, {"logarithmic", false}});
    invalid("input.integer_spin", {{"minimum", 1.5}, {"maximum", 2}});
    invalid("input.choice", {{"choices", Json::array()}, {"multiple", false}});
    invalid("input.choice", {{"choices", {"same", "same"}}, {"multiple", true}});
    invalid("input.layers", {{"multiple", 1}});
    const auto request = [&](const char* id, const char* method, Json params) {
        fixture.peer->Send({{"type", "request"}, {"id", id}, {"method", method}, {"params", params}});
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!fixture.host.PendingInput() && std::chrono::steady_clock::now() < deadline)
            fixture.host.Pump();
        const auto prompt = fixture.host.PendingInput();
        check(prompt.has_value(), "Input prompt was not published.");
        return *prompt;
    };
    auto prompt = request("float", "input.float_slider",
                          {{"minimum", -2.5}, {"maximum", 10}, {"logarithmic", true}});
    check(prompt.kind == InputKind::FloatSlider && prompt.logarithmic &&
          prompt.minimum == -2.5 && prompt.maximum == 10,
          "Float prompt bounds differ.");
    fixture.host.CompleteInput(prompt.token, InputValue{1.25});
    check(fixture.peer->ReadReply()["result"] == 1.25, "Float response was incorrect.");
    for (const auto* method : {"input.integer_slider", "input.integer_spin"}) {
        Json params{{"minimum", -2147483648LL}, {"maximum", 2147483647}};
        if (std::string_view(method) == "input.integer_slider") params["logarithmic"] = true;
        prompt = request("integer", method, params);
        check(prompt.kind == (std::string_view(method) == "input.integer_spin" ?
              InputKind::IntegerSpin : InputKind::IntegerSlider), "Wrong integer input kind.");
        fixture.host.CompleteInput(prompt.token, InputValue{std::int64_t(-2147483648LL)});
        check(fixture.peer->ReadReply()["result"] == -2147483648LL, "Integer boundary was incorrect.");
    }
    prompt = request("choice", "input.choice", {{"choices", {"Alpha", "Beta"}}, {"multiple", true}});
    bool rejected = false;
    try { fixture.host.CompleteInput(prompt.token, InputValue{std::vector<std::string>{"missing"}}); }
    catch (const std::invalid_argument&) { rejected = true; }
    check(rejected, "Unlisted option was accepted.");
    fixture.host.CompleteInput(prompt.token, InputValue{std::vector<std::string>{"Alpha", "Beta"}});
    check(fixture.peer->ReadReply()["result"] == Json::array({"Alpha", "Beta"}),
          "Multi-choice response was incorrect.");
    const auto originalId = fixture.grid.GetActiveLayer().GetIdentity()->value;
    const auto& other = fixture.grid.AddElevationLayer("Other", "relief.map", "grayscale.map");
    const auto otherId = other.GetIdentity()->value;
    prompt = request("layers", "input.layers", {{"multiple", true}});
    check(prompt.kind == InputKind::Layers && prompt.options.size() == 2 &&
          prompt.options[0].label == "Elevation" && prompt.options[0].value == originalId &&
          prompt.options[1].label == "Other" && prompt.options[1].value == otherId,
          "Layer options do not contain document-scoped IDs.");
    fixture.host.CompleteInput(prompt.token, InputValue{std::vector<std::string>{originalId, otherId}});
    check(fixture.peer->ReadReply()["result"] == Json::array({originalId, otherId}),
          "Layer selection did not return layer IDs.");
    prompt = request("cancel-choice", "input.choice", {{"choices", {"A"}}, {"multiple", false}});
    fixture.host.CompleteInput(prompt.token, std::nullopt);
    check(fixture.peer->ReadReply()["error"]["code"] == "cancelled", "Choice cancel failed.");
}

void testGeolocationQuery() {
    SphericalGrid grid{GridOptions{1000, 0.0, 43}};
    GlobeRenderer renderer{std::filesystem::path(OSWALD_RESOURCE_DIR) / "shaders"};
    UndoStack history;
    OperationsService operations{grid, renderer, history};
    CameraController camera;
    bool invalidLocation = false;
    Host host(operations, {1024 * mib, 2048ULL * mib},
              [](std::string_view message) { throw std::runtime_error(std::string(message)); });
    host.SetGeolocationQuery([&camera, &invalidLocation] {
        if (invalidLocation) return std::pair{181.0, 0.0};
        const auto location = camera.GetCenterGeolocation();
        return std::pair{location.x, location.y};
    });
    const auto pipe = host.Start("runner", Permission::ReadOnly);
    const auto info = ReadConnectionInfo(pipe.ReadFd());
    Peer peer(host, info);
    const auto hello = peer.Authenticate(info);
    check(std::find(hello["capabilities"].begin(), hello["capabilities"].end(), "input.geolocation") !=
          hello["capabilities"].end(), "Geolocation capability was not advertised.");
    check(peer.Request("invalid", "input.geolocation", {{"extra", true}})["error"]["code"] == "validation",
          "Geolocation accepted extra parameters.");
    const auto revision = grid.GetDocumentRevision();
    auto result = peer.Request("location", "input.geolocation", Json::object())["result"];
    check(result["longitude_deg"] == -90 && result["latitude_deg"] == 0,
          "Default geolocation reply was incorrect.");
    camera.SetProjection(ViewProjection::Equirectangular);
    camera.HandleMouseButton(true, 400, 200, 1, 800, 400, false, false);
    camera.HandleCursorPosition(500, 300, true, false);
    result = peer.Request("location2", "input.geolocation", Json::object())["result"];
    check(std::abs(result["longitude_deg"].get<double>() + 135) < 1e-10 &&
          std::abs(result["latitude_deg"].get<double>() - 45) < 1e-10 &&
          grid.GetDocumentRevision() == revision && history.Size() == 0,
          "Geolocation query did not reflect the live camera or changed the document.");
    invalidLocation = true;
    check(peer.Request("bad-camera", "input.geolocation", Json::object())["error"]["code"] == "operation",
          "Invalid camera coordinates were not reported as an error.");
}

void testMapperQuery() {
    Fixture fixture({1024 * mib, 2048ULL * mib}, OSWALD_NATIVE_WORKER, Permission::ReadOnly);
    auto peer = fixture.peer.get();
    const auto revision = fixture.grid.GetDocumentRevision();
    Json points = Json::array({
        {{"input", -100}, {"output", 100}, {"interpolation", "quadratic"}, {"control", {0, 100}}},
        {{"input", 100}, {"output", -100}, {"interpolation", "linear"}, {"control", nullptr}}});
    const auto sample = [&](const char* id, const Json& curve, double value) {
        return peer->Request(id, "mapper.sample", {{"points", curve}, {"value", value}});
    };
    check(std::abs(sample("quad", points, 0)["result"].get<double>() - 50) < 1e-10,
          "Mapper did not use native quadratic interpolation.");
    check(sample("left", points, -32767)["result"] == 100 &&
          sample("right", points, 32767)["result"] == -100,
          "Mapper endpoint extension differed.");
    points[0]["interpolation"] = "square";
    points[0]["control"] = nullptr;
    check(sample("square", points, 0)["result"] == 100, "Square mapping failed.");
    points[0]["interpolation"] = "linear";
    check(sample("linear", points, 0)["result"] == 0, "Linear mapping failed.");
    auto invalid = points;
    invalid[1]["input"] = -100;
    check(sample("duplicate", invalid, 0)["error"]["code"] == "validation",
          "Duplicate mapping inputs were accepted.");
    invalid = points;
    invalid[0]["interpolation"] = "quadratic";
    invalid[0]["control"] = {101, 0};
    check(sample("bad-control", invalid, 0)["error"]["code"] == "validation",
          "Out-of-segment control was accepted.");
    invalid = points;
    invalid[1]["input"] = true;
    check(sample("bad-number", invalid, 0)["error"]["code"] == "validation",
          "Boolean mapping input was accepted.");
    invalid = points;
    invalid[1]["interpolation"] = "quadratic";
    invalid[1]["control"] = {100, 0};
    check(sample("last-control", invalid, 0)["error"]["code"] == "validation",
          "A control point on the last mapping point was accepted.");
    Json maximum = Json::array();
    for (int i = 0; i < 256; ++i)
        maximum.push_back({{"input", i}, {"output", i}, {"interpolation", "linear"}, {"control", nullptr}});
    check(sample("maximum", maximum, 127.5)["result"] == 127.5,
          "Mapper did not accept the maximum number of points.");
    check(sample("empty", Json::array(), 0)["error"]["code"] == "validation" &&
          sample("too-many", Json::array_t(257, points[0]), 0)["error"]["code"] == "validation" &&
          sample("out-of-range", points, 32768)["error"]["code"] == "validation" &&
          peer->Request("extra", "mapper.sample", {{"points", points}, {"value", 0}, {"x", 1}})
              ["error"]["code"] == "validation",
          "Invalid mapper request was accepted.");
    check(fixture.grid.GetDocumentRevision() == revision && fixture.history.Size() == 0,
          "Read-only mapper changed the document.");
}

void testPythonMapperIntegration() {
    SphericalGrid grid{GridOptions{1000, 0.0, 43}};
    GlobeRenderer renderer{std::filesystem::path(OSWALD_RESOURCE_DIR) / "shaders"};
    UndoStack history;
    OperationsService operations{grid, renderer, history};
    Host host(operations, {1024 * mib, 2048ULL * mib},
              [](std::string_view message) { throw std::runtime_error(std::string(message)); });
    auto pipe = host.Start("runner", Permission::ReadOnly);
    ManagedRunner runner(std::filesystem::canonical("/usr/bin/python3"), OSWALD_MAPPER_FIXTURE);
    runner.Start(std::move(pipe));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (runner.Running() && std::chrono::steady_clock::now() < deadline) {
        host.Pump();
        runner.Pump();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    runner.Pump();
    const auto result = runner.Snapshot();
    if (result.exitCode != 0) {
        throw std::runtime_error("Python mapper integration failed: " + result.stderrText);
    }
    check(history.Size() == 0, "Python mapper modified document history.");
}

void testLimitsAndFailures() {
    for (const auto config : {ApplicationConfig{1, 2048ULL * mib}, ApplicationConfig{1024 * mib, 1}}) {
        Fixture fixture(config);
        auto params = fixture.Parameters();
        params.update({{"id", "fill"}, {"operation", "replace"}, {"value_ft", 50}});
        check(fixture.Request("limited", "filters.apply", params)["error"]["code"] == "conflict",
              "Configured budget was not enforced before admission.");
        check(!fixture.gated && fixture.history.Size() == 0 &&
              fixture.host.PreparationBudget().Reserved() == 0, "Rejected mutation leaked resources.");
    }
    for (const auto executable : {std::filesystem::path(OSWALD_NATIVE_WORKER),
                                 std::filesystem::path("/bin/false"),
                                 std::filesystem::path("/no/such/oswald-worker")}) {
        Fixture fixture({8 * mib, 2048ULL * mib}, executable);
        auto params = fixture.Parameters();
        params.update({{"id", "fill"}, {"operation", "replace"}, {"value_ft", 50}});
        check(fixture.Request("failure", "filters.apply", params)["result"]["state"] == "preparing",
              "Failure test mutation not admitted.");
        const auto result = fixture.Wait("failure");
        check(result["state"] == "failed" &&
              Json::parse(result["result"].get<std::string>())["code"] == "operation",
              "Worker failure did not produce a structured error.");
        check(fixture.history.Size() == 0 && fixture.grid.GetElevationLayer().GetValues()[0] == 0,
              "Worker failure mutated the document.");
    }
    Fixture fixture;
    fixture.allowGate = false;
    check(fixture.Request("busy", "selection.clear", fixture.Parameters(false))["error"]["code"] == "conflict",
          "Unavailable UI gate did not reject mutation.");
    fixture.allowGate = true;
    check(fixture.Request("cancel", "selection.clear", fixture.Parameters(false))["result"]["state"] == "preparing",
          "Cancellation test mutation not admitted.");
    fixture.Request("cancel-request", "request.cancel", {{"request_id", "cancel"}});
    check(fixture.Wait("cancel")["state"] == "cancelled" && fixture.history.Size() == 0,
          "Cancelled mutation committed.");
    check(fixture.host.Diagnostics().Snapshot().find("mutation finished state=cancelled\n") !=
          std::string::npos, "Cancellation was not retained in run diagnostics.");
}

void testRetainedHistoryAndStaleResults() {
    Fixture probe;
    const auto historyLimit = probe.operations.HistoryBytesUpperBound(true);
    Fixture fixture({1024 * mib, historyLimit});
    auto params = fixture.Parameters();
    params.update({{"id", "fill"}, {"operation", "replace"}, {"value_ft", 50}});
    check(fixture.Request("first", "filters.apply", params)["result"]["state"] == "preparing",
          "First budgeted history entry was rejected.");
    check(fixture.Wait("first")["state"] == "committed", "First history entry did not commit.");
    check(fixture.history.AutomationRetainedBytes() <= historyLimit, "History exceeded its configured maximum.");
    params = fixture.Parameters();
    params.update({{"id", "fill"}, {"operation", "replace"}, {"value_ft", 60}});
    check(fixture.Request("second", "filters.apply", params)["error"]["code"] == "conflict",
          "Accumulated history limit was not enforced.");
    check(fixture.history.Size() == 1 && fixture.grid.GetElevationLayer().GetValues()[0] == 50,
          "History rejection discarded history or changed the document.");
    fixture.history.Clear();
    params = fixture.Parameters();
    params.update({{"id", "fill"}, {"operation", "replace"}, {"value_ft", 70}});
    check(fixture.Request("stale", "filters.apply", params)["result"]["state"] == "preparing",
          "Stale result test was not admitted.");
    // Simulate an out-of-band model change despite the acquired UI gate.
    fixture.grid.SetMetadata({"changed", "", ""});
    const auto failed = fixture.Wait("stale");
    check(failed["state"] == "failed" && fixture.grid.GetElevationLayer().GetValues()[0] == 50 &&
          Json::parse(failed["result"].get<std::string>())["code"] == "conflict",
          "Stale native result was committed.");
    check(fixture.host.Diagnostics().Snapshot().find("mutation finished state=failed\n") !=
          std::string::npos, "Failed completion was not retained in run diagnostics.");
}

void testProgressDoesNotHoldGateForReader() {
    Fixture fixture;
    auto params = fixture.Parameters();
    params.update({{"id", "fill"}, {"operation", "replace"}, {"value_ft", 88}});
    check(fixture.Request("unread", "filters.apply", params)["result"]["state"] == "preparing",
          "Unread progress test was not admitted.");
    // Keep pumping the editor but do not read progress from the client socket.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (fixture.gated && std::chrono::steady_clock::now() < deadline) {
        fixture.host.Pump();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    check(!fixture.gated && fixture.host.PreparationBudget().Reserved() == 0 &&
          fixture.history.Size() == 1 && fixture.grid.GetElevationLayer().GetValues()[0] == 88,
          "Unread progress prevented commit or retained the gate/reservations.");
    check(fixture.Wait("unread")["state"] == "committed",
          "Progress interfered with terminal status reconciliation.");
    const auto count = fixture.peer->events.size();
    for (int i = 0; i < 3; ++i) {
        check(fixture.Request("status", "request.status", {{"request_id", "unread"}})
                  ["result"]["state"] == "committed", "Terminal state changed after progress.");
    }
    check(fixture.peer->events.size() == count, "Terminal request continued to publish progress.");
}

void testMacroHistoryPreservesEarlierSuccess() {
    WorkerFixture worker;
    Fixture fixture({1024 * mib, 2048ULL * mib}, worker.executable);

    worker.Mode("normal");
    check(fixture.Request("success", "filters.apply", fillParameters(fixture, 88))["result"]["state"]
              == "preparing",
          "First successful macro operation was not admitted.");
    check(fixture.Wait("success")["state"] == "committed",
          "First successful macro operation did not commit.");
    check(fixture.history.Size() == 1 && fixture.grid.GetElevationLayer().GetValues()[0] == 88,
          "First successful macro operation lacked exactly one history entry.");

    worker.Mode("crash");
    check(fixture.Request("failure", "filters.apply", fillParameters(fixture, 99))["result"]["state"]
              == "preparing",
          "Later failing macro operation was not admitted.");
    check(fixture.Wait("failure")["state"] == "failed",
          "Later macro operation did not fail atomically.");
    check(fixture.history.Size() == 1 && fixture.history.AutomationRetainedBytes() > 0,
          "Later failure damaged earlier macro history accounting.");
    check(fixture.grid.GetElevationLayer().GetValues()[0] == 88,
          "Later failure changed the successful macro result.");

    check(fixture.history.Undo() && fixture.grid.GetElevationLayer().GetValues()[0] == 0,
          "Macro history undo did not restore the earlier state.");
    check(fixture.history.Redo() && fixture.grid.GetElevationLayer().GetValues()[0] == 88,
          "Macro history redo reread or recomputed instead of restoring the recorded result.");
}

} // namespace

int main() {
    InitializeApplicationResourcesDirectory(std::filesystem::path(OSWALD_RESOURCE_DIR) / "assets");
    if (glfwInit() != GLFW_TRUE) return 1;
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    auto* window = glfwCreateWindow(64, 64, "Native mutation test", nullptr, nullptr);
    int result = 1;
    try {
        check(window != nullptr, "Could not create mutation test context.");
        glfwMakeContextCurrent(window);
        check(gladLoadGL(glfwGetProcAddress) != 0, "Could not load mutation test OpenGL.");
        testMutations();
        testLimitsAndFailures();
        testRetainedHistoryAndStaleResults();
        testProgressDoesNotHoldGateForReader();
        testNativeFailureRecovery();
        testCancellationBoundaries();
        testLeaseReleaseWhilePreparing();
        testMeshRevisionWhilePreparing();
        testHistoryPreflightWhilePreparing();
        testDisconnectAndSessionIsolation();
        testStopAndRestartBoundaries();
        testReplacementWhilePreparing();
        testCommitReconciliationAfterDisconnect();
        testReadOnlyHost();
        testNoopMutations();
        testProtocolAcceptance();
        testSocketRequestBurst();
        testMacroHistoryPreservesEarlierSuccess();
        testRadiusSelection();
        testDataValueInput();
        testAdditionalInput();
        testGeolocationQuery();
        testMapperQuery();
        testPythonMapperIntegration();
        std::cout << "Native mutation tests passed.\n";
        result = 0;
    } catch (const std::exception& error) {
        std::cerr << "Native mutation test failed: " << error.what() << '\n';
    }
    if (window) glfwDestroyWindow(window);
    glfwTerminate();
    return result;
}
