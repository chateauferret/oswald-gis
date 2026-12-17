#include "AutomationManagedRunner.hpp"

#include <array>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <chrono>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <unistd.h>
#include <sys/wait.h>

extern char** environ;

namespace automation {
namespace {
constexpr std::chrono::milliseconds stopGrace{2000};

void closeFd(int& fd) noexcept {
    if (fd >= 0) {
        close(fd);
        fd = -1;
    }
}

void setNonBlocking(int fd) {
    int flags = fcntl(fd, F_GETFL);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        throw std::system_error(errno, std::generic_category(), "Configure managed runner pipe");
    }
}

bool pipePair(int descriptors[2]) {
    return pipe2(descriptors, O_CLOEXEC) == 0;
}
} // namespace

ManagedRunner::OutputCapture::OutputCapture(std::size_t limit)
    : limit(limit == 0 ? 1 : limit) {}

void ManagedRunner::OutputCapture::Append(const std::byte* data, std::size_t size) {
    if (!size) return;
    if (text.size() >= limit) {
        discarded += size;
        truncated = true;
        return;
    }
    const std::size_t accepted = std::min(size, limit - text.size());
    text.append(reinterpret_cast<const char*>(data), accepted);
    if (accepted != size) {
        discarded += size - accepted;
        truncated = true;
    }
}

std::string ManagedRunner::OutputCapture::Text() const {
    std::string result = text;
    if (truncated) result += "\n[output truncated]";
    return result;
}

ManagedRunner::ManagedRunner(std::filesystem::path interpreter,
                             std::filesystem::path script,
                             std::size_t stdoutLimit,
                             std::size_t stderrLimit,
                             std::vector<std::string> arguments)
    : interpreter_(std::move(interpreter)), script_(std::move(script)), arguments_(std::move(arguments)),
      stdout_(stdoutLimit), stderr_(stderrLimit) {
    if (interpreter_.empty()) throw std::invalid_argument("Managed runner requires an interpreter.");
    if (script_.empty()) throw std::invalid_argument("Managed runner requires a script.");
}

ManagedRunner::~ManagedRunner() {
    if (Running() || state_ == ManagedRunnerState::Stopping) Stop();
    CloseParentPipes();
}

ManagedRunnerSnapshot ManagedRunner::Start(CredentialPipe&& credentialPipe) {
    const int provisionRead = credentialPipe.Release();
    if (provisionRead < 0) {
        throw std::invalid_argument("Managed runner connection pipe is unavailable.");
    }
    return StartProcess(provisionRead);
}

ManagedRunnerSnapshot ManagedRunner::StartWithoutCredentials() {
    return StartProcess(-1);
}

ManagedRunnerSnapshot ManagedRunner::StartProcess(int provisionRead) {
    const bool setupProcess = provisionRead < 0;
    struct ProvisionGuard {
        int& fd;
        ~ProvisionGuard() { closeFd(fd); }
    } provisionGuard{provisionRead};
    if (state_ == ManagedRunnerState::Running || state_ == ManagedRunnerState::Starting ||
        state_ == ManagedRunnerState::Stopping) {
        throw std::logic_error("A managed runner is already active.");
    }
    if (!std::filesystem::is_regular_file(script_) || std::filesystem::is_symlink(script_)) {
        throw std::invalid_argument("Managed runner script must be an explicit regular file.");
    }
    if (interpreter_.is_relative()) {
        throw std::invalid_argument("Managed runner requires an explicit interpreter path.");
    }
    if (!std::filesystem::is_regular_file(interpreter_) && !std::filesystem::is_symlink(interpreter_)) {
        throw std::invalid_argument("Selected Python interpreter does not exist.");
    }

    exitCode_.reset();
    startupError_.clear();
    stopElapsedMilliseconds_ = 0;
    stopRequiredForce_ = false;
    stdout_ = OutputCapture(stdout_.limit);
    stderr_ = OutputCapture(stderr_.limit);
    CloseParentPipes();

    int stdoutPipe[2]{};
    int stderrPipe[2]{};
    if (!pipePair(stdoutPipe)) {
        startupError_ = "Could not create stdout pipe for managed Python process.";
        state_ = ManagedRunnerState::Failed;
        return Snapshot();
    }
    if (!pipePair(stderrPipe)) {
        close(stdoutPipe[0]); close(stdoutPipe[1]);
        startupError_ = "Could not create stderr pipe for managed Python process.";
        state_ = ManagedRunnerState::Failed;
        return Snapshot();
    }
    try {
        setNonBlocking(stdoutPipe[0]);
        setNonBlocking(stderrPipe[0]);
    } catch (const std::system_error&) {
        close(stdoutPipe[0]); close(stdoutPipe[1]);
        close(stderrPipe[0]); close(stderrPipe[1]);
        throw;
    }

    posix_spawn_file_actions_t actions;
    const int actionsError = posix_spawn_file_actions_init(&actions);
    int error = actionsError;
    if (!error) error = posix_spawn_file_actions_adddup2(&actions, stdoutPipe[1], STDOUT_FILENO);
    if (!error) error = posix_spawn_file_actions_adddup2(&actions, stderrPipe[1], STDERR_FILENO);
    if (!error && provisionRead >= 0) error = posix_spawn_file_actions_adddup2(&actions, provisionRead, 3);
    if (!error) error = posix_spawn_file_actions_addclosefrom_np(&actions, provisionRead >= 0 ? 4 : 3);

    posix_spawnattr_t attributes;
    const int attributeError = posix_spawnattr_init(&attributes);
    if (!error && attributeError) error = attributeError;
    if (!error && provisionRead < 0) error = posix_spawnattr_setpgroup(&attributes, 0);
    if (!error && provisionRead < 0) error = posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP);

    std::string interpreter = interpreter_.string();
    std::string script = script_.string();
    std::vector<char*> argv;
    argv.push_back(interpreter.data());
    argv.push_back(const_cast<char*>("-u"));
    argv.push_back(script.data());
    for (auto& argument : arguments_) argv.push_back(argument.data());
    argv.push_back(nullptr);

    pid_t pid = -1;
    const char* previousProvisionFd = getenv("OSWALD_PROVISION_FD");
    std::string previousProvisionFdValue = previousProvisionFd ? previousProvisionFd : std::string{};
    const bool hadPreviousProvisionFd = previousProvisionFd != nullptr;
    if (!error) {
        if (provisionRead >= 0) setenv("OSWALD_PROVISION_FD", "3", 1);
        error = posix_spawn(&pid, interpreter.c_str(), &actions, &attributes, argv.data(), environ);
        if (provisionRead >= 0) {
            if (hadPreviousProvisionFd) setenv("OSWALD_PROVISION_FD", previousProvisionFdValue.c_str(), 1);
            else unsetenv("OSWALD_PROVISION_FD");
        }
    }
    if (!actionsError) posix_spawn_file_actions_destroy(&actions);
    if (!attributeError) posix_spawnattr_destroy(&attributes);

    close(stdoutPipe[1]);
    close(stderrPipe[1]);
    closeFd(provisionRead);

    if (error) {
        close(stdoutPipe[0]); close(stderrPipe[0]);
        startupError_ = std::string("Could not start selected Python interpreter: ") +
                        strerror(error);
        state_ = ManagedRunnerState::Failed;
        return Snapshot();
    }

    stdoutRead_ = stdoutPipe[0];
    stderrRead_ = stderrPipe[0];
    credentialRead_ = -1;
    pid_ = pid;
    processGroup_ = setupProcess;
    state_ = ManagedRunnerState::Starting;
    Pump();
    return Snapshot();
}

void ManagedRunner::Pump() {
    if (pid_ < 0) return;
    DrainPipes();

    int status = 0;
    pid_t result;
    do {
        result = waitpid(pid_, &status, WNOHANG);
    } while (result < 0 && errno == EINTR);

    if (result > 0) {
        pid_ = -1;
        DrainPipes();
        CloseParentPipes();
        if (WIFEXITED(status)) {
            exitCode_ = WEXITSTATUS(status);
            state_ = ManagedRunnerState::Exited;
        } else if (WIFSIGNALED(status)) {
            exitCode_.reset();
            startupError_ = std::string("Managed Python process terminated by signal ") +
                            std::to_string(WTERMSIG(status));
            state_ = ManagedRunnerState::Exited;
        } else {
            state_ = ManagedRunnerState::Failed;
        }
    } else if (result == 0 && state_ == ManagedRunnerState::Starting) {
        state_ = ManagedRunnerState::Running;
    }
}

void ManagedRunner::DrainPipes() {
    pollfd descriptors[2] = {
        {stdoutRead_, POLLIN | POLLHUP, 0},
        {stderrRead_, POLLIN | POLLHUP, 0},
    };
    int ready = poll(descriptors, 2, 0);
    if (ready > 0) {
        for (std::size_t i = 0; i < 2; ++i) {
            if (!(descriptors[i].revents & (POLLIN | POLLHUP))) continue;
            std::array<std::byte, 4096> buffer{};
            for (;;) {
                ssize_t count = read(descriptors[i].fd, buffer.data(), buffer.size());
                if (count > 0) {
                    if (i == 0) stdout_.Append(buffer.data(), static_cast<std::size_t>(count));
                    else stderr_.Append(buffer.data(), static_cast<std::size_t>(count));
                    continue;
                }
                if (count < 0 && errno == EINTR) continue;
                break;
            }
        }
    }
}

void ManagedRunner::Stop() {
    if (pid_ < 0) {
        CloseParentPipes();
        if (state_ == ManagedRunnerState::Running || state_ == ManagedRunnerState::Starting)
            state_ = ManagedRunnerState::Exited;
        return;
    }

    const auto stopStarted = std::chrono::steady_clock::now();
    state_ = ManagedRunnerState::Stopping;
    kill(processGroup_ ? -pid_ : pid_, SIGTERM);
    const auto deadline = stopStarted + stopGrace;
    while (std::chrono::steady_clock::now() < deadline) {
        Pump();
        if (pid_ < 0) {
            stopElapsedMilliseconds_ = static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - stopStarted).count());
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (pid_ >= 0) {
        stopRequiredForce_ = true;
        stopElapsedMilliseconds_ = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - stopStarted).count());
        kill(processGroup_ ? -pid_ : pid_, SIGKILL);
        int status = 0;
        while (waitpid(pid_, &status, 0) < 0 && errno == EINTR) {}
        pid_ = -1;
        CloseParentPipes();
        exitCode_.reset();
        startupError_ = "Managed Python process required forced termination after the Stop grace period.";
        state_ = ManagedRunnerState::Exited;
    }
}

void ManagedRunner::CloseParentPipes() noexcept {
    closeFd(stdoutRead_);
    closeFd(stderrRead_);
    closeFd(credentialRead_);
}

bool ManagedRunner::Running() const {
    return state_ == ManagedRunnerState::Starting || state_ == ManagedRunnerState::Running ||
           state_ == ManagedRunnerState::Stopping;
}

ManagedRunnerState ManagedRunner::State() const { return state_; }

ManagedRunnerSnapshot ManagedRunner::Snapshot() const {
    return {state_, exitCode_, stdout_.Text(), stderr_.Text(), startupError_,
            stdout_.truncated, stderr_.truncated,
            stopElapsedMilliseconds_, stopRequiredForce_};
}

const std::filesystem::path& ManagedRunner::Interpreter() const { return interpreter_; }
const std::filesystem::path& ManagedRunner::Script() const { return script_; }

} // namespace automation
