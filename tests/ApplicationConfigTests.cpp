#include "ApplicationConfig.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

class Fixture {
public:
    Fixture()
        : path_(std::filesystem::temp_directory_path() /
                ("oswald-config-test-" + std::to_string(
                    std::chrono::steady_clock::now().time_since_epoch().count()) + ".toml")) {}
    ~Fixture() {
        std::error_code error;
        std::filesystem::remove(path_, error);
        if (error) std::cerr << "Could not remove test configuration: " << error.message() << '\n';
    }

    void Write(std::string_view text) const {
        std::ofstream file(path_);
        file << text;
        if (!file) throw std::runtime_error("Could not write test configuration.");
    }
    const std::filesystem::path& Path() const { return path_; }

private:
    std::filesystem::path path_;
};

void expectFailure(const std::filesystem::path& path, std::string_view expected) {
    try {
        ApplicationConfig::Load(path);
    } catch (const std::runtime_error& error) {
        const std::string message = error.what();
        check(message.find(path.string()) != std::string::npos, "Error did not name the file.");
        check(message.find(expected) != std::string::npos, "Error did not explain the failure.");
        return;
    }
    throw std::runtime_error("Invalid configuration was accepted.");
}

std::string readText(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("Could not read test configuration.");
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

} // namespace

int main() {
    try {
        constexpr std::size_t mib = 1024 * 1024;
        Fixture fixture;
        const auto defaults = ApplicationConfig::Load(fixture.Path());
        check(std::filesystem::is_regular_file(fixture.Path()) &&
              defaults.automationPreparationLimitBytes == 1024 * mib &&
              defaults.automationHistoryLimitBytes == 2048ULL * mib,
              "Missing configuration was not created with the agreed defaults.");
        const std::string custom =
            "# Keep this comment and these custom values.\n"
            "automation_preparation_limit_mib = 17\n"
            "automation_history_limit_mib = 29\n";
        fixture.Write(custom);
        const auto config = ApplicationConfig::Load(fixture.Path());
        check(config.automationPreparationLimitBytes == 17 * mib &&
              config.automationHistoryLimitBytes == 29 * mib,
              "Configured limits were not converted to bytes.");
        check(readText(fixture.Path()) == custom, "Existing configuration was modified.");
        expectFailure(fixture.Path() / "missing-parent" / "oswald.toml",
                      "Cannot create default configuration");
        const auto shipped = ApplicationConfig::Load(OSWALD_CONFIG_FILE);
        check(shipped.automationPreparationLimitBytes > 0 && shipped.automationHistoryLimitBytes > 0,
              "The shipped configuration must have positive limits.");
        for (const auto* invalid : {"0", "-1", "1.5", "true", "'12'", "9223372036854775807"}) {
            fixture.Write("automation_preparation_limit_mib = " + std::string(invalid) +
                          "\nautomation_history_limit_mib = 2048\n");
            expectFailure(fixture.Path(), "automation_preparation_limit_mib");
        }
        fixture.Write("automation_preparation_limit_mib = 1\n");
        expectFailure(fixture.Path(), "automation_history_limit_mib");
        fixture.Write("automation_preparation_limit_mib = 1\n"
                      "automation_history_limit_mib = 2\nother = 3\n");
        expectFailure(fixture.Path(), "other");
        fixture.Write("automation_preparation_limit_mib =\n");
        expectFailure(fixture.Path(), "Cannot load configuration");
        check(readText(fixture.Path()) == "automation_preparation_limit_mib =\n",
              "Malformed configuration was overwritten.");
        fixture.Write("automation_preparation_limit_mib = 1\n"
                      "automation_history_limit_mib = 0\n");
        expectFailure(fixture.Path(), "automation_history_limit_mib");
        std::cout << "Application configuration tests passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
