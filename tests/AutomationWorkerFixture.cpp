#include "AutomationNativeProcess.hpp"

#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <csignal>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <thread>

namespace {
void barrier(const std::filesystem::path& directory) {
    std::ofstream ready(directory / "ready");
    ready << getpid() << '\n';
    ready.close();
    if (!ready) throw std::runtime_error("Could not publish worker barrier.");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (!std::filesystem::exists(directory / "release")) {
        if (std::chrono::steady_clock::now() >= deadline) {
            throw std::runtime_error("Worker fixture barrier timed out.");
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}
}

// A test-only wrapper: exercise the real native worker/protocol, holding its
// process exit so the host cannot commit before a test releases the barrier.
int main(int argc, char** argv) {
    try {
        if (argc != 1) return 70;
        const rlimit noCore{0, 0};
        if (setrlimit(RLIMIT_CORE, &noCore) != 0) return 71;
        const auto directory = std::filesystem::path(argv[0]).parent_path();
        std::string mode;
        std::ifstream input(directory / "mode");
        if (!(input >> mode)) return 72;
        input.close();
        std::ofstream pid(directory / "pid");
        pid << getpid() << '\n';
        pid.close();
        if (!pid) return 80;
        if (mode == "before") {
            barrier(directory);
            return automation::RunNativePreparationChild();
        }
        const auto child = fork();
        if (child < 0) return 73;
        if (child == 0) _exit(automation::RunNativePreparationChild());
        int status = 0;
        while (waitpid(child, &status, 0) < 0) {
            if (errno != EINTR) return 74;
        }
        if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) return 75;
        if (mode == "result") {
            barrier(directory);
        } else if (mode == "crash") {
            raise(SIGKILL);
        } else if (mode == "size") {
            if (ftruncate(4, 1) != 0) return 76;
        } else if (mode == "nan") {
            const auto value = std::numeric_limits<float>::quiet_NaN();
            if (pwrite(4, &value, sizeof(value), 0) != sizeof(value)) return 77;
        } else if (mode == "validity") {
            struct stat output{};
            if (fstat(4, &output) != 0 || output.st_size <= 0) return 81;
            const unsigned char invalid = 2;
            if (pwrite(4, &invalid, 1, output.st_size - 1) != 1) return 82;
        } else if (mode != "normal") {
            return 78;
        }
        return 0;
    } catch (const std::exception&) {
        return 79;
    }
}
