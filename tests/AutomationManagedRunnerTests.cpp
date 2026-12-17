#include "AutomationManagedRunner.hpp"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
}

int main() {
    try {
        const auto python = std::filesystem::canonical("/usr/bin/python3");
        const auto script = std::filesystem::canonical(OSWALD_PYTHON_FIXTURE);

        automation::ConnectionInfo info;
        info.endpoint = "/tmp/oswald-managed-runner-test.sock";
        info.client = "managed-runner-test";
        info.credential = automation::GenerateCredential();

        {
            automation::ManagedRunner runner(python, script, 1024, 1024, {"setup"});
            runner.StartWithoutCredentials();
            for (int i = 0; i < 500 && runner.Running(); ++i) {
                runner.Pump();
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            runner.Pump();
            const auto snapshot = runner.Snapshot();
            check(snapshot.exitCode == 0, "setup runner failed");
            check(snapshot.stdoutText.find("setup-without-credential") != std::string::npos,
                  "setup runner output was not captured");
        }

        {
            automation::ManagedRunner runner(python, script, 1024, 1024);
            automation::CredentialPipe pipe(info);
            auto started = runner.Start(std::move(pipe));
            check(runner.Running() || started.state == automation::ManagedRunnerState::Exited,
                  "runner did not start");
            for (int i = 0; i < 500 && runner.Running(); ++i) {
                runner.Pump();
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            runner.Pump();
            const auto snapshot = runner.Snapshot();
            check(snapshot.state == automation::ManagedRunnerState::Exited,
                  "managed runner did not exit");
            check(snapshot.exitCode == 0, "managed runner returned a nonzero exit");
            check(snapshot.stdoutText.find("provisioned") != std::string::npos,
                  "managed runner did not receive the credential pipe");
        }

        {
            automation::ManagedRunner runner(python, script, 256, 256);
            automation::CredentialPipe pipe(info);
            runner.Start(std::move(pipe));
            runner.Stop();
            const auto stopped = runner.Snapshot();
            check(!runner.Running(), "stopped runner still reports running");
            check(!stopped.stopRequiredForce,
                  "short-lived fixture unexpectedly required forced termination");
        }

        {
            automation::ManagedRunner runner(python, script, 256, 256, {"large"});
            automation::CredentialPipe pipe(info);
            runner.Start(std::move(pipe));
            for (int i = 0; i < 500 && runner.Running(); ++i) {
                runner.Pump();
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            runner.Pump();
            const auto snapshot = runner.Snapshot();
            check(snapshot.exitCode == 7, "large-output runner failed to exit normally");
            check(snapshot.stdoutTruncated && snapshot.stderrTruncated,
                  "large-output runner did not capture and truncate both streams");
        }

        {
            automation::ManagedRunner runner(python, script, 256, 256, {"sleep"});
            automation::CredentialPipe pipe(info);
            runner.Start(std::move(pipe));
            for (int i = 0; i < 50; ++i) {
                runner.Pump();
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            runner.Stop();
            const auto stopped = runner.Snapshot();
            check(!runner.Running(), "forced-stop runner still reports running");
            check(stopped.stopRequiredForce,
                  "sleeping fixture did not require forced termination");
            check(stopped.stopElapsedMilliseconds >= 1900,
                  "Stop did not honor the two-second grace target");
        }

        std::cout << "managed runner tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "managed runner test failed: " << error.what() << '\n';
        return 1;
    }
}
