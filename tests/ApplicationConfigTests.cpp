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
        check(config.applicationResourcesDirectory.empty(), "Absent resources path must use the default.");
        const auto install = fixture.Path().parent_path();
        const auto fallback = install / "resources/assets";
        check(ResolveApplicationResourcesDirectory({}, install) == fallback,
              "Missing resources key did not select the installation fallback.");
        check(ResolveApplicationResourcesDirectory("missing-oswald-resource-directory", install) == fallback,
              "Missing configured directory did not select the installation fallback.");
        check(std::filesystem::equivalent(ResolveApplicationResourcesDirectory(".", install), install),
              "Relative resource directory was not resolved against the installation.");
        check(ResolveApplicationResourcesDirectory(install, "/unused") == install,
              "Existing absolute resource directory was not selected.");
        try {
            (void)ResolveApplicationResourcesDirectory(fixture.Path(), install);
            throw std::runtime_error("A file was accepted as the resources directory.");
        } catch (const std::runtime_error& error) {
            check(std::string(error.what()).find("not a directory") != std::string::npos,
                  "Invalid resources path did not produce an explicit error.");
        }
        const auto missingProgramDirectory =
            std::filesystem::path(fixture.Path().string() + ".missing");
        check(ResolveProgramResourceDirectory(missingProgramDirectory, install) == install,
              "Missing configured program resources did not select the bundle.");
        check(ResolveProgramResourceDirectory(install, missingProgramDirectory) == install,
              "Configured program resources did not take precedence.");
        check(ResolveProgramResourceDirectory(missingProgramDirectory, {}) == missingProgramDirectory,
              "Absent bundle changed the configured program resource path.");
        const auto bundledAssets = std::filesystem::path(OSWALD_RESOURCE_DIR) / "assets";
        const auto shaders = ResolveProgramResourceDirectory(
            missingProgramDirectory / "shaders", bundledAssets / "shaders");
        const auto python = ResolveProgramResourceDirectory(
            missingProgramDirectory / "python", bundledAssets / "python");
        check(shaders == bundledAssets / "shaders" &&
              std::filesystem::is_regular_file(shaders / "globe.vert") &&
              std::filesystem::is_regular_file(shaders / "compute/terrain.comp"),
              "Bundled rendering and compute shaders were not resolved.");
        check(python == bundledAssets / "python" &&
              std::filesystem::is_regular_file(python / "managed_setup.py") &&
              std::filesystem::is_regular_file(python / "pyproject.toml"),
              "Bundled Python resources were not resolved.");
        try {
            (void)ResolveProgramResourceDirectory(fixture.Path(), install);
            throw std::runtime_error("A file was accepted as a program resource directory.");
        } catch (const std::runtime_error& error) {
            check(std::string(error.what()).find("not a directory") != std::string::npos,
                  "Invalid program resource path did not produce an explicit error.");
        }
        fixture.Write(custom + "application_resources_directory = 'custom/resources'\n");
        check(ApplicationConfig::Load(fixture.Path()).applicationResourcesDirectory == "custom/resources",
              "Configured resource directory was not read.");
        for (const auto* invalid : {"''", "42", "true"}) {
            fixture.Write(custom + "application_resources_directory = " + invalid + "\n");
            expectFailure(fixture.Path(), "application_resources_directory");
        }
        InitializeApplicationResourcesDirectory(missingProgramDirectory, bundledAssets);
        check(ApplicationResourcesDirectory() == missingProgramDirectory,
              "Global resources directory was not initialized.");
        check(ApplicationShadersDirectory() == shaders && ApplicationPythonDirectory() == python,
              "Program resources did not use the resolved bundled directories.");
        try {
            InitializeApplicationResourcesDirectory(install);
            throw std::runtime_error("Global resources directory was changed.");
        } catch (const std::logic_error&) {
        }
        check(ApplicationResourcesDirectory() == missingProgramDirectory,
              "Global resources directory was not constant.");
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
