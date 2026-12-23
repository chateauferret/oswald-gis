#include "AutomationNativeProcess.hpp"

#include "ApplicationConfig.hpp"
#include "BrushScriptFile.hpp"
#include "OperationsService.hpp"

#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <system_error>
#include <type_traits>
#include <thread>
#include <utility>

extern char** environ;

namespace automation {
namespace {

constexpr int inputFd = 3;
constexpr int outputFd = 4;
constexpr int controlFd = 5;
constexpr std::size_t initialAllowance = 16 * 1024 * 1024;
constexpr std::uint32_t wireMagic = 0x4f535731;

struct Input {
    std::uint32_t magic = wireMagic;
    NativeSettings settings;
    GridOptions options;
    std::uint64_t vertices;
    std::uint64_t triangles;
    std::uint64_t scriptBytes;
    bool selectionActive;
};
enum class Outcome : std::uint32_t { Ready, Success, Grow, Failed, Progress };
struct Message {
    Outcome outcome;
    std::uint64_t bytes = 0;
    std::array<char, 512> error{};
    NativeStage stage = NativeStage::Starting;
};

[[noreturn]] void systemFailure(const char* operation) {
    throw std::system_error(errno, std::generic_category(), operation);
}

class Fd {
public:
    explicit Fd(int fd) : fd_(fd) { if (fd < 0) systemFailure("Native worker descriptor"); }
    ~Fd() { if (fd_ >= 0) close(fd_); }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    int Get() const { return fd_; }
    void Close() { if (fd_ >= 0) { close(fd_); fd_ = -1; } }
private:
    int fd_;
};

void writeAll(int fd, const void* data, std::size_t bytes) {
    const auto* cursor = static_cast<const char*>(data);
    while (bytes) {
        const auto count = write(fd, cursor, bytes);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) systemFailure("Write native preparation data");
        cursor += count;
        bytes -= static_cast<std::size_t>(count);
    }
}

void readAll(int fd, void* data, std::size_t bytes) {
    auto* cursor = static_cast<char*>(data);
    while (bytes) {
        const auto count = read(fd, cursor, bytes);
        if (count < 0 && errno == EINTR) continue;
        if (count < 0) systemFailure("Read native preparation data");
        if (!count) throw std::runtime_error("Native preparation data was truncated.");
        cursor += count;
        bytes -= static_cast<std::size_t>(count);
    }
}

template<class T>
void writeValues(int fd, std::span<const T> values) {
    static_assert(std::is_trivially_copyable_v<T>);
    writeAll(fd, values.data(), values.size_bytes());
}

template<class T>
std::vector<T> readValues(int fd, std::size_t count) {
    std::vector<T> values(count);
    readAll(fd, values.data(), values.size() * sizeof(T));
    return values;
}

void rewindFile(int fd) {
    if (lseek(fd, 0, SEEK_SET) < 0) systemFailure("Rewind native preparation data");
}

class Child {
public:
    Child(const std::filesystem::path& executable, int input, int output, int control) {
        // Duplicates above the fixed child descriptor range avoid dup2 collisions.
        Fd in(fcntl(input, F_DUPFD_CLOEXEC, 10));
        Fd out(fcntl(output, F_DUPFD_CLOEXEC, 10));
        Fd channel(fcntl(control, F_DUPFD_CLOEXEC, 10));
        const auto path = executable.string();
        posix_spawn_file_actions_t actions;
        const auto init = posix_spawn_file_actions_init(&actions);
        if (init) throw std::system_error(init, std::generic_category(), "Native spawn actions");
        int error = posix_spawn_file_actions_adddup2(&actions, in.Get(), inputFd);
        if (!error) error = posix_spawn_file_actions_adddup2(&actions, out.Get(), outputFd);
        if (!error) error = posix_spawn_file_actions_adddup2(&actions, channel.Get(), controlFd);
        // No editor or provisioning descriptors are inherited beyond the three inputs.
        if (!error) error = posix_spawn_file_actions_addclosefrom_np(&actions, 6);
        std::array<char*, 2> args{const_cast<char*>(path.c_str()), nullptr};
        if (!error) error = posix_spawn(&pid_, path.c_str(), &actions, nullptr, args.data(), environ);
        posix_spawn_file_actions_destroy(&actions);
        if (error) throw std::system_error(error, std::generic_category(), "Start native preparation");
    }
    ~Child() {
        if (pid_ > 0) {
            kill(pid_, SIGKILL);
            int status;
            while (waitpid(pid_, &status, 0) < 0 && errno == EINTR) {}
        }
    }
    void Reap(std::stop_token stop) {
        int status = 0;
        for (;;) {
            if (stop.stop_requested()) throw std::runtime_error("Native preparation cancelled.");
            const auto result = waitpid(pid_, &status, WNOHANG);
            if (result < 0 && errno == EINTR) continue;
            if (result < 0) systemFailure("Wait for native preparation");
            if (result > 0) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        pid_ = -1;
        if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
            throw std::runtime_error("Native preparation process terminated unexpectedly.");
        }
    }
private:
    pid_t pid_ = -1;
};

Message receive(int fd, std::stop_token stop) {
    for (;;) {
        if (stop.stop_requested()) throw std::runtime_error("Native preparation cancelled.");
        pollfd descriptor{fd, POLLIN, 0};
        const auto ready = poll(&descriptor, 1, 10);
        if (ready < 0 && errno == EINTR) continue;
        if (ready < 0) systemFailure("Poll native preparation");
        if (!ready) continue;
        Message message{};
        const auto bytes = recv(fd, &message, sizeof(message), MSG_TRUNC);
        if (bytes < 0 && errno == EINTR) continue;
        if (bytes != sizeof(message)) {
            throw std::runtime_error("Native preparation process closed its control channel.");
        }
        return message;
    }
}

void sendMessage(int fd, const Message& message) {
    if (send(fd, &message, sizeof(message), MSG_NOSIGNAL) != sizeof(message)) {
        throw std::runtime_error("Native preparation control channel failed.");
    }
}

std::size_t virtualBytes() {
    auto* file = std::fopen("/proc/self/statm", "r");
    if (!file) systemFailure("Read native worker memory");
    unsigned long pages = 0;
    const auto read = std::fscanf(file, "%lu", &pages);
    std::fclose(file);
    const auto pageSize = sysconf(_SC_PAGESIZE);
    if (read != 1 || pageSize <= 0 ||
        pages > std::numeric_limits<std::size_t>::max() / static_cast<std::size_t>(pageSize)) {
        throw std::runtime_error("Invalid native worker memory size.");
    }
    return pages * static_cast<std::size_t>(pageSize);
}

void prepareChild() {
    sendMessage(controlFd, {Outcome::Progress, 0, {}, NativeStage::ReadingInput});
    Input header{};
    readAll(inputFd, &header, sizeof(header));
    if (header.magic != wireMagic || header.vertices == 0 ||
        header.vertices > GridOptions::maximumPointCount ||
        header.triangles > header.vertices * 6 || header.triangles % 3 != 0) {
        throw std::invalid_argument("Invalid native preparation input.");
    }
    auto vertices = readValues<GridVertex>(inputFd, header.vertices);
    auto triangles = readValues<std::uint32_t>(inputFd, header.triangles);
    auto validity = readValues<std::uint8_t>(inputFd, header.vertices);
    if (header.scriptBytes > 1024 * 1024) throw std::invalid_argument("Native brush definition is too large.");
    auto script = readValues<char>(inputFd, header.scriptBytes);
    sendMessage(controlFd, {Outcome::Progress, 0, {}, NativeStage::RebuildingMesh});
    auto snapshot = SphericalGridSnapshot::FromPreparationData(
        header.options, std::move(vertices), std::move(triangles), header.selectionActive);
    MemoryBudget unused(std::numeric_limits<std::size_t>::max());
    const auto& settings = header.settings;
    const bool selection = settings.operation == NativeOperation::ClearSelection ||
                           settings.operation == NativeOperation::SelectByValue ||
                           settings.operation == NativeOperation::SelectByRadius;
    sendMessage(controlFd, {Outcome::Progress, 0, {}, NativeStage::Preparing});
    if (selection) {
        SelectionOperationInput input{unused.Reserve(0), snapshot, std::move(validity), {}, {}, 0, 0};
        auto result = [&]() {
            if (settings.operation == NativeOperation::ClearSelection)
                return OperationsService::PrepareClearSelection(std::move(input));
            if (settings.operation == NativeOperation::SelectByRadius)
                return OperationsService::PrepareSelectionByRadius(
                    std::move(input), settings.longitude, settings.latitude,
                    settings.radius, settings.feather);
            return OperationsService::PrepareSelectionByValue(
                std::move(input), settings.value, settings.maximum, settings.feather);
        }();
        // A no-op clear still returns a fixed-size, validated result.
        if (result.after.empty()) result.after.resize(header.vertices, 0);
        sendMessage(controlFd, {Outcome::Progress, 0, {}, NativeStage::WritingOutput});
        writeValues<float>(outputFd, result.after);
    } else {
        TerrainOperationInput input{unused.Reserve(0), snapshot, std::move(validity), {}, {}, 0, 0};
        auto result = [&]() {
            if (settings.operation == NativeOperation::Fill) {
                if (settings.mode > 4) throw std::invalid_argument("Invalid fill operation.");
                FillFilter filter;
                filter.SetSettings({static_cast<FillOperation>(settings.mode),
                                    static_cast<float>(settings.value)});
                return OperationsService::PrepareTerrainFill(std::move(input), filter);
            }
            if (settings.operation != NativeOperation::Elevation || settings.mode > 2) {
                throw std::invalid_argument("Unsupported native operation.");
            }
            const auto definition = BrushScriptFile::Parse(
                std::string_view(script.data(), script.size()), "elevation.toml");
            ScriptedBrushTool brush;
            brush.SetScript(definition.script, definition.parameters);
            auto parameters = brush.GetParameters();
            bool operationSet = false;
            bool elevationSet = false;
            for (std::size_t i = 0; i < parameters.size(); ++i) {
                if (parameters[i].name == "Operation") {
                    constexpr const char* names[] = {"Replace", "Minimum", "Maximum"};
                    brush.SetParameterValue(i, std::string(names[settings.mode]));
                    operationSet = true;
                } else if (parameters[i].name == "Elevation") {
                    brush.SetParameterValue(i, settings.value);
                    elevationSet = true;
                } else {
                    throw std::invalid_argument("Unsupported Elevation brush parameter.");
                }
            }
            if (!operationSet || !elevationSet || definition.application != BrushApplication::Elevation) {
                throw std::invalid_argument("Unsupported Elevation brush definition.");
            }
            ScriptedBrushSettings scriptSettings;
            scriptSettings.application = definition.application;
            if (definition.output) scriptSettings.output = *definition.output;
            brush.GetSettings() = scriptSettings;
            return OperationsService::PrepareTerrainBrush(std::move(input), brush, {});
        }();
        sendMessage(controlFd, {Outcome::Progress, 0, {}, NativeStage::WritingOutput});
        writeValues<float>(outputFd, result.after);
        writeValues<std::uint8_t>(outputFd, result.afterValidity);
    }
}

} // namespace

const char* NativeStageName(NativeStage stage) {
    switch (stage) {
    case NativeStage::Starting: return "starting";
    case NativeStage::ReadingInput: return "reading_input";
    case NativeStage::RebuildingMesh: return "rebuilding_mesh";
    case NativeStage::Preparing: return "preparing";
    case NativeStage::WritingOutput: return "writing_output";
    case NativeStage::Retrying: return "retrying";
    case NativeStage::ValidatingResult: return "validating_result";
    case NativeStage::Prepared: return "prepared";
    }
    throw std::invalid_argument("Invalid native preparation progress stage.");
}

double NativeStageFraction(NativeStage stage) {
    switch (stage) {
    case NativeStage::Starting:
    case NativeStage::Retrying: return 0;
    case NativeStage::ReadingInput: return 0.05;
    case NativeStage::RebuildingMesh: return 0.15;
    case NativeStage::Preparing: return 0.25;
    case NativeStage::WritingOutput: return 0.8;
    case NativeStage::ValidatingResult: return 0.9;
    case NativeStage::Prepared: return 1;
    }
    throw std::invalid_argument("Invalid native preparation progress stage.");
}

NativeResult PrepareInNativeProcess(
    const std::filesystem::path& executable, const SphericalGridSnapshot& snapshot,
    std::span<const std::uint8_t> validity, const NativeSettings& settings,
    MemoryBudget& budget, std::stop_token stop, NativeProgressReporter progress) {
    const auto count = snapshot.GetVertices().size();
    if ((!validity.empty() && validity.size() != count) || count == 0) {
        throw std::invalid_argument("Invalid native process input validity.");
    }
    const bool selection = settings.operation == NativeOperation::ClearSelection ||
                           settings.operation == NativeOperation::SelectByValue ||
                           settings.operation == NativeOperation::SelectByRadius;
    const auto brushPath = ApplicationResourcesDirectory() / "brushes/elevation.toml";
    const auto scriptBytes = settings.operation == NativeOperation::Elevation
        ? std::filesystem::file_size(brushPath) : 0;
    if (scriptBytes > 1024 * 1024) throw std::length_error("Native brush definition is too large.");
    MemoryEstimate transfer;
    transfer.Add(1, sizeof(Input));
    transfer.Add(1, 64 * 1024);
    transfer.Add(scriptBytes, 2);
    transfer.Add(count, sizeof(GridVertex) + sizeof(std::uint8_t));
    transfer.Add(snapshot.GetTriangleIndices().size(), sizeof(std::uint32_t));
    // Both the output backing file and editor-side received vectors coexist.
    transfer.Add(count, 2 * (sizeof(float) + (selection ? 0 : sizeof(std::uint8_t))));
    NativeResult result{budget.Reserve(transfer.Bytes()), budget.Reserve(0), {}, {}, 0};
    Fd input(memfd_create("oswald-preparation-input", MFD_CLOEXEC));
    Fd output(memfd_create("oswald-preparation-output", MFD_CLOEXEC));
    const Input header{wireMagic, settings, snapshot.GetOptions(), count,
                       snapshot.GetTriangleIndices().size(), scriptBytes, snapshot.HasSelection()};
    writeAll(input.Get(), &header, sizeof(header));
    writeValues<GridVertex>(input.Get(), snapshot.GetVertices());
    writeValues<std::uint32_t>(input.Get(), snapshot.GetTriangleIndices());
    if (validity.empty()) {
        std::array<std::uint8_t, 4096> valid;
        valid.fill(1);
        for (std::size_t i = 0; i < count; i += valid.size()) {
            writeAll(input.Get(), valid.data(), std::min(valid.size(), count - i));
        }
    } else {
        writeValues<std::uint8_t>(input.Get(), validity);
    }
    if (scriptBytes) {
        Fd scriptFd(open(brushPath.c_str(), O_RDONLY | O_CLOEXEC));
        const auto script = readValues<char>(scriptFd.Get(), scriptBytes);
        writeValues<char>(input.Get(), script);
    }
    std::size_t allowance = initialAllowance;
    const auto report = [&](NativeStage stage, std::size_t bytes) {
        if (progress) progress({stage, result.attempts, bytes});
    };
    for (;;) {
        if (stop.stop_requested()) throw std::runtime_error("Native preparation cancelled.");
        rewindFile(input.Get());
        if (ftruncate(output.Get(), 0) < 0) systemFailure("Clear native preparation output");
        rewindFile(output.Get());
        int sockets[2];
        if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sockets) < 0) {
            systemFailure("Create native preparation control channel");
        }
        Fd parent(sockets[0]);
        Fd child(sockets[1]);
        Child process(executable, input.Get(), output.Get(), child.Get());
        child.Close();
        ++result.attempts;
        const auto ready = receive(parent.Get(), stop);
        if (ready.outcome != Outcome::Ready) throw std::runtime_error("Native worker did not initialize.");
        // Charge the whole worker address space, including code, libraries and
        // unused virtual mappings, rather than pretending its runtime is free.
        const auto maximum = budget.Available() + result.processReservation.Bytes();
        if (ready.bytes >= maximum) throw std::length_error("Native worker baseline exceeds preparation budget.");
        allowance = std::min(allowance, maximum - static_cast<std::size_t>(ready.bytes));
        const auto limit = static_cast<std::size_t>(ready.bytes) + allowance;
        if (limit > result.processReservation.Bytes()) result.processReservation.GrowTo(limit);
        report(NativeStage::Starting, limit);
        sendMessage(parent.Get(), {Outcome::Ready, limit, {}});
        auto outcome = receive(parent.Get(), stop);
        auto expectedStage = NativeStage::ReadingInput;
        while (outcome.outcome == Outcome::Progress) {
            if (outcome.stage != expectedStage ||
                expectedStage > NativeStage::WritingOutput) {
                throw std::runtime_error("Invalid native worker progress sequence.");
            }
            report(outcome.stage, limit);
            expectedStage = static_cast<NativeStage>(static_cast<std::uint32_t>(expectedStage) + 1);
            outcome = receive(parent.Get(), stop);
        }
        process.Reap(stop);
        if (outcome.outcome == Outcome::Grow) {
            if (limit >= maximum) throw std::length_error("Native preparation reached its configured memory limit.");
            allowance = std::min(maximum - static_cast<std::size_t>(ready.bytes),
                                 allowance > maximum / 2 ? maximum : allowance * 2);
            report(NativeStage::Retrying, limit);
            continue;
        }
        if (outcome.outcome != Outcome::Success) {
            throw std::runtime_error(std::string("Native preparation failed: ") +
                                     std::string(outcome.error.data(),
                                         strnlen(outcome.error.data(), outcome.error.size())));
        }
        if (expectedStage != NativeStage::Retrying) {
            throw std::runtime_error("Native preparation completed without all progress stages.");
        }
        report(NativeStage::ValidatingResult, limit);
        struct stat outputInfo{};
        if (fstat(output.Get(), &outputInfo) < 0) systemFailure("Check native preparation output");
        const auto expectedBytes = count * (sizeof(float) + (selection ? 0 : sizeof(std::uint8_t)));
        if (outputInfo.st_size < 0 || static_cast<std::uint64_t>(outputInfo.st_size) != expectedBytes) {
            throw std::runtime_error("Native preparation returned an invalid output size.");
        }
        rewindFile(output.Get());
        result.values = readValues<float>(output.Get(), count);
        if (!selection) result.validity = readValues<std::uint8_t>(output.Get(), count);
        if (std::any_of(result.values.begin(), result.values.end(), [&](float value) {
                return !std::isfinite(value) ||
                    (selection ? value < 0 || value > 1 : value < -32767 || value > 32767);
            }) || std::any_of(result.validity.begin(), result.validity.end(),
                              [](auto value) { return value > 1; })) {
            throw std::runtime_error("Native preparation returned invalid values.");
        }
        report(NativeStage::Prepared, limit);
        return result;
    }
}

int RunNativePreparationChild() {
    // Error reporting uses a fixed packet so bad_alloc recovery needs no heap.
    Message result{Outcome::Failed, 0, {}};
    try {
        const auto parent = getppid();
        if (prctl(PR_SET_PDEATHSIG, SIGKILL) < 0) systemFailure("Set native worker parent-death signal");
        if (parent == 1 || getppid() != parent) return 1;
        sendMessage(controlFd, {Outcome::Ready, virtualBytes(), {}});
        Message grant{};
        if (recv(controlFd, &grant, sizeof(grant), 0) != sizeof(grant) ||
            grant.outcome != Outcome::Ready || grant.bytes == 0) return 1;
        const rlimit limit{grant.bytes, grant.bytes};
        if (setrlimit(RLIMIT_AS, &limit) < 0) systemFailure("Set native worker memory limit");
        const rlimit noCore{0, 0};
        if (setrlimit(RLIMIT_CORE, &noCore) < 0) systemFailure("Disable native worker core dumps");
        prepareChild();
        result.outcome = Outcome::Success;
    } catch (const std::bad_alloc&) {
        result.outcome = Outcome::Grow;
    } catch (const std::exception& error) {
        std::snprintf(result.error.data(), result.error.size(), "%s", error.what());
    }
    const auto sent = send(controlFd, &result, sizeof(result), MSG_NOSIGNAL);
    return sent == sizeof(result) ? 0 : 1;
}

} // namespace automation
