#pragma once

#include "AutomationHandshake.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>
#include <sys/types.h>

namespace automation {

enum class ManagedRunnerState {
    Idle,
    Starting,
    Running,
    Stopping,
    Exited,
    Failed,
};

struct ManagedRunnerSnapshot {
    ManagedRunnerState state = ManagedRunnerState::Idle;
    std::optional<int> exitCode;
    std::string stdoutText;
    std::string stderrText;
    std::string startupError;
    bool stdoutTruncated = false;
    bool stderrTruncated = false;
    std::uint64_t stopElapsedMilliseconds = 0;
    bool stopRequiredForce = false;
};

// Linux-only managed Python process lifecycle. This intentionally has no
// shell-command interface: the selected interpreter and trusted script are
// passed directly to exec, and run credentials use the existing private pipe.
class ManagedRunner {
public:
    static constexpr std::size_t defaultOutputLimit = 64 * 1024;

    ManagedRunner(std::filesystem::path interpreter,
                  std::filesystem::path script,
                  std::size_t stdoutLimit = defaultOutputLimit,
                  std::size_t stderrLimit = defaultOutputLimit,
                  std::vector<std::string> arguments = {});
    ~ManagedRunner();

    ManagedRunner(const ManagedRunner&) = delete;
    ManagedRunner& operator=(const ManagedRunner&) = delete;

    // Starts one fresh process. The pipe is consumed and the child closes its
    // copy immediately after reading connection information.
    ManagedRunnerSnapshot Start(CredentialPipe&& credentialPipe);
    ManagedRunnerSnapshot StartWithoutCredentials();
    void Pump();
    void Stop();

    bool Running() const;
    ManagedRunnerState State() const;
    ManagedRunnerSnapshot Snapshot() const;

    const std::filesystem::path& Interpreter() const;
    const std::filesystem::path& Script() const;

private:
    struct OutputCapture {
        explicit OutputCapture(std::size_t limit);
        void Append(const std::byte* data, std::size_t size);
        std::string Text() const;
        std::size_t limit;
        std::size_t discarded = 0;
        std::string text;
        bool truncated = false;
    };

    void CloseParentPipes() noexcept;
    void DrainPipes();
    void FinishWaitedProcess(bool stopping);
    ManagedRunnerSnapshot StartProcess(int provisionRead);

    std::filesystem::path interpreter_;
    std::filesystem::path script_;
    std::vector<std::string> arguments_;
    ManagedRunnerState state_ = ManagedRunnerState::Idle;
    OutputCapture stdout_;
    OutputCapture stderr_;
    std::optional<int> exitCode_;
    std::string startupError_;
    std::uint64_t stopElapsedMilliseconds_ = 0;
    bool stopRequiredForce_ = false;
    pid_t pid_ = -1;
    bool processGroup_ = false;
    int stdoutRead_ = -1;
    int stderrRead_ = -1;
    int credentialRead_ = -1;
};

} // namespace automation
