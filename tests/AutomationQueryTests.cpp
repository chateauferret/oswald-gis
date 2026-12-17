#include "AutomationConnection.hpp"
#include "AutomationHost.hpp"
#include "GlobeRenderer.hpp"
#include "OperationsService.hpp"
#include "ProjectFile.hpp"

#include <GLFW/glfw3.h>
#include <nlohmann/json.hpp>

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <filesystem>
#include <future>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace automation;
using Json = nlohmann::json;

void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

class TestStream : public ByteStream {
public:
    std::vector<std::byte> input;
    std::vector<std::byte> output;
    std::size_t offset = 0;
    bool blockWrites = false;
    IoResult Read(std::span<std::byte> buffer) override {
        if (offset == input.size()) return {IoStatus::WouldBlock, 0};
        const auto count = std::min(buffer.size(), input.size() - offset);
        std::copy_n(input.begin() + offset, count, buffer.begin());
        offset += count;
        return {IoStatus::Progress, count};
    }
    IoResult Write(std::span<const std::byte> bytes) override {
        if (blockWrites) return {IoStatus::WouldBlock, 0};
        output.insert(output.end(), bytes.begin(), bytes.end());
        return {IoStatus::Progress, bytes.size()};
    }
    void Send(const Json& value) {
        const auto frame = EncodeFrame(value.dump());
        input.insert(input.end(), frame.begin(), frame.end());
    }
    Json Receive() {
        FrameDecoder decoder;
        decoder.Feed(output);
        const auto frame = decoder.Pop();
        check(frame.has_value() && !decoder.Pop(), "Expected one complete reply.");
        output.clear();
        return Json::parse(*frame);
    }
};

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

void testQueries() {
    SphericalGrid grid({1000, 0.0, 43});
    GlobeRenderer renderer(std::filesystem::path(OSWALD_RESOURCE_DIR) / "shaders");
    UndoStack history;
    OperationsService operations(grid, renderer, history);
    auto& top = grid.AddElevationLayer("Upper", "relief.map", "grayscale.map");
    top.SetDescription("Upper layer");
    top.SetOpacity(0.5F);
    top.SetBlendMode(LayerBlendMode::Add);
    const auto topId = top.GetIdentity()->value;
    grid.SetMetadata({"Project description", "Author", "saved"});
    const auto revision = grid.GetDocumentRevision();
    const auto meshRevision = grid.GetMeshRevision();
    const auto historySize = history.Size();

    const auto credential = GenerateCredential();
    Ownership owner(credential, "runner", Permission::ReadOnly, grid.GetDocumentId());
    auto stream = std::make_unique<TestStream>();
    auto* io = stream.get();
    ServerConnection connection(std::move(stream), owner, operations);
    io->Send({{"type", "handshake"}, {"protocol", {{"major", 1}, {"minor", 0}}},
              {"api", {{"major", 1}, {"minor", 0}}}, {"client", "runner"},
              {"credential", hex(credential)}});
    check(connection.Pump() == ConnectionState::Ready, "Handshake failed.");
    const auto hello = io->Receive();
    check(hello["capabilities"] ==
              Json::array({"request.status", "request.cancel", "project.info", "layers.list",
                           "selection.info", "brushes.list", "brushes.describe",
                           "filters.list", "filters.describe"}),
          "Query capabilities were not advertised.");
    auto query = [&](const char* method, Json params = Json::object()) {
        io->Send({{"type", "request"}, {"id", "query"}, {"method", method}, {"params", params}});
        for (int i = 0; i < 10 && io->output.empty(); ++i) connection.Pump();
        return io->Receive();
    };
    const auto project = query("project.info")["result"];
    check(project["document_id"] == grid.GetDocumentId() &&
          project["revision"] == std::to_string(revision) &&
          project["mesh_revision"] == std::to_string(meshRevision) &&
          project["radius_km"] == 6371.0 && project["active_layer_id"] == topId &&
          project["metadata"]["description"] == "Project description" &&
          project["metadata"]["author"] == "Author" && project["metadata"]["saved_at"] == "saved",
          "Project query returned incorrect values.");
    const auto layers = query("layers.list")["result"];
    check(layers.size() == 2 && layers[0]["id"] == topId &&
          layers[0]["name"] == "Upper" && layers[0]["description"] == "Upper layer" &&
          layers[0]["visible"] == true && layers[0]["opacity"] == 0.5 &&
          layers[0]["blend_mode"] == "add" && layers[0]["color_map"] == "relief.map" &&
          layers[0]["selection_color_map"] == "grayscale.map" &&
          layers[0]["data_type"] == "float32" && layers[0]["site_count"] == "1000" &&
          layers[0]["validity_count"] == "0" && layers[1]["name"] == "Elevation",
          "Layer query returned incorrect values or order.");
    check(query("project.info", {{"extra", true}})["error"]["code"] == "validation" &&
          query("layers.list", {{"extra", true}})["error"]["code"] == "validation" &&
          query("selection.clear")["error"]["code"] == "capability",
          "Query validation or mutation rejection failed.");
    check(grid.GetDocumentRevision() == revision && grid.GetMeshRevision() == meshRevision &&
          history.Size() == historySize, "Queries modified the document or history.");

    auto listener = CreatePrivateUnixListener();
    const int client = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    check(client >= 0, "Could not create query client socket.");
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    const auto endpoint = listener->Endpoint();
    std::memcpy(address.sun_path, endpoint.c_str(), endpoint.size() + 1);
    check(connect(client, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0,
          "Could not connect query client socket.");
    ServerConnection unixConnection(listener->Accept(), owner, operations);
    auto exchange = [&](const Json& value) {
        const auto frame = EncodeFrame(value.dump());
        check(send(client, frame.data(), frame.size(), MSG_NOSIGNAL) ==
                  static_cast<ssize_t>(frame.size()), "Could not send query frame.");
        unixConnection.Pump();
        std::array<std::byte, 4096> bytes{};
        const auto count = recv(client, bytes.data(), bytes.size(), 0);
        check(count > 0, "Could not receive query frame.");
        FrameDecoder decoder;
        decoder.Feed(std::span(bytes).first(static_cast<std::size_t>(count)));
        const auto reply = decoder.Pop();
        check(reply.has_value(), "Incomplete query frame.");
        return Json::parse(*reply);
    };
    const auto unixHello = exchange({{"type", "handshake"},
                                     {"protocol", {{"major", 1}, {"minor", 0}}},
                                     {"api", {{"major", 1}, {"minor", 0}}},
                                     {"client", "runner"}, {"credential", hex(credential)}});
    check(unixHello["type"] == "handshake_ok", "Unix query handshake failed.");
    const auto unixProject = exchange({{"type", "request"}, {"id", "unix"},
                                       {"method", "project.info"}, {"params", Json::object()}});
    check(unixProject["result"]["document_id"] == grid.GetDocumentId(),
          "Unix project query failed.");
    const auto unixLayers = exchange({{"type", "request"}, {"id", "unix-layers"},
                                      {"method", "layers.list"}, {"params", Json::object()}});
    check(unixLayers["result"][0]["id"] == topId, "Unix layer query failed.");
    close(client);

    grid.DeactivateActiveLayer();
    check(query("project.info")["result"]["active_layer_id"].is_null(),
          "Inactive layer was not represented as null.");
    top.SetDescription(std::string(50000, 'x'));
    check(query("layers.list")["result"][0]["description"].get<std::string>().size() == 50000,
          "A query reply larger than 32 KiB was rejected.");
    top.SetDescription(std::string(600000, 'y'));
    io->blockWrites = true;
    for (const auto* id : {"first", "second"}) {
        io->Send({{"type", "request"}, {"id", id}, {"method", "layers.list"},
                  {"params", Json::object()}});
    }
    for (int i = 0; i < 10; ++i) connection.Pump();
    check(io->output.empty(), "Blocked query responses were written.");
    io->blockWrites = false;
    for (int i = 0; i < 10; ++i) connection.Pump();
    check(io->output.size() > 1200000, "Large queued query replies were not delivered.");
    auto readFrame = [&](std::size_t& offset) {
        check(offset + 4 <= io->output.size(), "Missing response header.");
        std::size_t length = 0;
        for (int i = 0; i < 4; ++i) {
            length = (length << 8) | std::to_integer<unsigned>(io->output[offset++]);
        }
        check(length <= io->output.size() - offset, "Truncated query response.");
        const auto text = std::string(reinterpret_cast<const char*>(io->output.data() + offset), length);
        offset += length;
        return Json::parse(text);
    };
    std::size_t offset = 0;
    check(readFrame(offset)["id"] == "first" && readFrame(offset)["id"] == "second" &&
          offset == io->output.size(), "Large deferred replies were lost or reordered.");
    io->output.clear();
    top.SetDescription(std::string(maxFrameBytes + 1, 'x'));
    check(query("layers.list")["error"]["code"] == "operation",
          "Oversized query did not fail explicitly.");
    top.SetDescription("restored");
    check(query("layers.list")["result"][0]["description"] == "restored",
          "Connection did not recover after an oversized query.");
    check(query("selection.info")["result"]["active"] == false &&
          query("selection.info")["result"]["coverage"] == 0.0,
          "Selection discovery returned incorrect initial state.");
    check(query("brushes.list")["result"][0]["id"] == "elevation" &&
          query("brushes.describe", {{"id", "elevation"}})["result"]["id"] == "elevation",
          "Elevation brush discovery failed.");
    check(query("filters.list")["result"][0]["id"] == "fill" &&
          query("filters.describe", {{"id", "fill"}})["result"]["operations"]
              == Json::array({"replace", "raise", "lower", "minimum", "maximum"}),
          "Fill filter discovery failed.");
    check(query("brushes.describe", {{"id", "unknown"}})["error"]["code"] == "capability" &&
          query("filters.describe", {{"id", "unknown"}})["error"]["code"] == "capability",
          "Unknown stable automation IDs were accepted.");
}

void testHost() {
    SphericalGrid grid({1000, 0.0, 43});
    GlobeRenderer renderer(std::filesystem::path(OSWALD_RESOURCE_DIR) / "shaders");
    UndoStack history;
    OperationsService operations(grid, renderer, history);
    std::vector<std::string> errors;
    Host host(operations, {1234, 5678},
              [&](std::string_view message) { errors.emplace_back(message); });
    check(host.HistoryLimitBytes() == 5678, "Host did not retain the history limit.");
    auto reservation = host.PreparationBudget().Reserve(1234);
    check(host.PreparationBudget().Reserved() == 1234, "Host did not use the preparation limit.");
    try {
        host.PreparationBudget().Reserve(1);
        check(false, "Host preparation budget exceeded its configured limit.");
    } catch (const std::length_error&) {
    }
    host.Pump();
    check(!host.Running(), "Host must start dormant.");
    auto pipe = host.Start("runner", Permission::Writer);
    const auto info = ReadConnectionInfo(pipe.ReadFd());
    check(host.Running() && info.client == "runner" && std::filesystem::exists(info.endpoint),
          "Host did not create its provisioned private endpoint.");
    bool duplicateRejected = false;
    try { (void)host.Start("runner", Permission::Writer); }
    catch (const std::logic_error&) { duplicateRejected = true; }
    check(duplicateRejected, "Host accepted a second run.");
    auto otherThread = std::async(std::launch::async, [&] {
        try { host.Pump(); }
        catch (const std::logic_error&) { return true; }
        return false;
    });
    check(otherThread.get(), "Host accepted a pump from another thread.");

    const int client = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    check(client >= 0, "Could not create host test socket.");
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    std::memcpy(address.sun_path, info.endpoint.c_str(), info.endpoint.size() + 1);
    check(connect(client, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0,
          "Could not connect to host.");
    auto exchange = [&](const Json& value) {
        const auto frame = EncodeFrame(value.dump());
        check(send(client, frame.data(), frame.size(), MSG_NOSIGNAL) ==
                  static_cast<ssize_t>(frame.size()), "Could not send host request.");
        host.Pump();
        std::array<std::byte, 4096> bytes{};
        const auto count = recv(client, bytes.data(), bytes.size(), MSG_DONTWAIT);
        check(count > 0, "Host did not reply without blocking.");
        FrameDecoder decoder;
        decoder.Feed(std::span(bytes).first(static_cast<std::size_t>(count)));
        const auto reply = decoder.Pop();
        check(reply.has_value() && !decoder.Pop(), "Host reply was incomplete.");
        return Json::parse(*reply);
    };
    const auto hello = exchange({{"type", "handshake"},
                                 {"protocol", {{"major", 1}, {"minor", 0}}},
                                 {"api", {{"major", 1}, {"minor", 0}}},
                                 {"client", info.client}, {"credential", hex(info.credential)}});
    check(hello["type"] == "handshake_ok" && hello["permission"] == "writer",
          "Host authentication failed.");
    check(hello["limits"]["preparation_limit_bytes"] == "1234" &&
          hello["limits"]["automation_history_limit_bytes"] == "5678" &&
          hello["limits"]["max_run_log_bytes"] == RunLog::maxBytes,
          "Host advertised remaining budget instead of configured maxima.");
    const auto query = exchange({{"type", "request"}, {"id", "query"},
                                 {"method", "project.info"}, {"params", Json::object()}});
    check(query["result"]["document_id"] == grid.GetDocumentId(), "Host query failed.");
    const auto mutation = exchange({{"type", "request"}, {"id", "mutation"},
                                    {"method", "selection.clear"}, {"params", Json::object()}});
    check(mutation["error"]["code"] == "capability" && history.Size() == 0,
          "Host accepted an unsafe mutation.");
    const auto secret = hex(info.credential);
    const auto rejected = exchange({{"type", "request"}, {"id", secret},
        {"method", secret}, {"params", {{"credential", secret}}}});
    check(rejected["error"]["code"] == "capability", "Unsupported request was accepted.");
    check(host.Diagnostics().Snapshot().find(secret) == std::string::npos &&
          host.Diagnostics().Snapshot().find(info.endpoint) == std::string::npos,
          "Run diagnostics retained credentials or raw client input.");

    const auto endpoint = info.endpoint;
    const std::array<std::byte, 4> badFrame{};
    check(send(client, badFrame.data(), badFrame.size(), MSG_NOSIGNAL) ==
              static_cast<ssize_t>(badFrame.size()), "Could not send invalid host frame.");
    host.Pump();
    check(errors.size() == 1 && host.Running(), "Invalid client was not isolated and reported.");
    std::array<char, 1> byte{};
    check(recv(client, byte.data(), byte.size(), MSG_DONTWAIT) == 0,
          "Host did not close the invalid connection.");
    close(client);

    const int idle = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    check(idle >= 0 && connect(idle, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0,
          "Could not connect idle client.");
    const auto now = ServerHandshake::Clock::now();
    host.Pump(now);
    host.Pump(now + handshakeTimeout);
    check(recv(idle, byte.data(), byte.size(), MSG_DONTWAIT) == 0,
          "Host did not close the expired handshake.");
    close(idle);
    const int survivor = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    check(survivor >= 0 &&
              connect(survivor, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0,
          "Host did not accept a subsequent client.");
    const auto helloFrame = EncodeFrame(Json({{"type", "handshake"},
                                             {"protocol", {{"major", 1}, {"minor", 0}}},
                                             {"api", {{"major", 1}, {"minor", 0}}},
                                             {"client", info.client},
                                             {"credential", hex(info.credential)}}).dump());
    check(send(survivor, helloFrame.data(), helloFrame.size(), MSG_NOSIGNAL) ==
              static_cast<ssize_t>(helloFrame.size()), "Could not authenticate subsequent client.");
    host.Pump();
    std::array<std::byte, 4096> helloBytes{};
    const auto count = recv(survivor, helloBytes.data(), helloBytes.size(), MSG_DONTWAIT);
    check(count > 0, "Host did not reply to subsequent client.");
    FrameDecoder helloDecoder;
    helloDecoder.Feed(std::span(helloBytes).first(static_cast<std::size_t>(count)));
    const auto helloReply = helloDecoder.Pop();
    check(helloReply && Json::parse(*helloReply)["type"] == "handshake_ok",
          "Subsequent client authentication failed.");
    host.Stop();
    check(!host.Running() && !std::filesystem::exists(endpoint),
          "Host did not remove the endpoint on stop.");
    const auto diagnostics = host.Diagnostics().Snapshot();
    check(diagnostics.starts_with("run started permission=writer\n") &&
          diagnostics.find("handshake established\n") != std::string::npos &&
          diagnostics.find("request method=project.info outcome=ok\n") != std::string::npos &&
          diagnostics.find("request method=selection.clear outcome=capability\n") != std::string::npos &&
          diagnostics.find("connection error=invalid_input\n") != std::string::npos &&
          diagnostics.find("handshake failed reason=timeout\n") != std::string::npos &&
          diagnostics.ends_with("run stopped\n"), "Host lifecycle diagnostics are complete.");
    host.Stop();
    check(host.Diagnostics().Snapshot() == diagnostics, "Repeated Stop changed completed diagnostics.");
    bool invalidStartRejected = false;
    try { (void)host.Start("", Permission::ReadOnly); }
    catch (const OwnershipError& error) { invalidStartRejected = error.Code() == ErrorCode::Validation; }
    check(invalidStartRejected && !host.Running() && host.Diagnostics().Snapshot() == diagnostics,
          "Failed Start erased the previous run's diagnostics.");
    auto nextRun = host.Start("runner", Permission::ReadOnly);
    check(host.Diagnostics().Snapshot() == "run started permission=read_only\n" &&
          host.Diagnostics().EvictedRecords() == 0, "New run did not reset its diagnostic tail.");
    host.Stop();
    check(recv(survivor, byte.data(), byte.size(), MSG_DONTWAIT) == 0,
          "Host did not close authenticated clients on stop.");
    close(survivor);
    check(errors.size() == 1, "Host reported an unexpected error.");

    auto next = host.Start("runner", Permission::ReadOnly);
    const auto nextInfo = ReadConnectionInfo(next.ReadFd());
    check(nextInfo.endpoint != endpoint && nextInfo.credential != info.credential,
          "New run did not receive a fresh endpoint and credential.");
    SphericalGrid replacement({1000, 0.0, 44});
    ProjectFile::Install(grid, replacement);
    host.Pump();
    check(!host.Running() && !std::filesystem::exists(nextInfo.endpoint) && errors.size() == 2,
          "Host did not stop when the document was replaced.");
    check(host.Diagnostics().Snapshot().find("run stopping reason=document_replaced\n") !=
          std::string::npos && host.Diagnostics().Snapshot().ends_with("run stopped\n"),
          "Document replacement lost its diagnostic stop reason.");
}

} // namespace

int main() {
    if (!glfwInit()) {
        std::cerr << "Could not initialize GLFW.\n";
        return 1;
    }
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* window = glfwCreateWindow(64, 64, "Automation query test", nullptr, nullptr);
    if (!window) {
        glfwTerminate();
        std::cerr << "Could not create OpenGL context.\n";
        return 1;
    }
    glfwMakeContextCurrent(window);
    int result = 0;
    try {
        check(gladLoadGL(glfwGetProcAddress) != 0 && GLAD_GL_VERSION_4_5,
              "Could not load OpenGL 4.5.");
        testQueries();
        testHost();
        std::cout << "Automation query tests passed.\n";
    } catch (const std::exception& error) {
        std::cerr << "Automation query test failed: " << error.what() << '\n';
        result = 1;
    }
    glfwDestroyWindow(window);
    glfwTerminate();
    return result;
}
