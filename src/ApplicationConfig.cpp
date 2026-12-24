#include "ApplicationConfig.hpp"

#include <toml++/toml.hpp>

#include <cerrno>
#include <cstdio>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

namespace {

std::optional<const std::filesystem::path> resourcesDirectory;
std::optional<const std::filesystem::path> shadersDirectory;
std::optional<const std::filesystem::path> pythonDirectory;

void createDefaultsIfMissing(const std::filesystem::path& path) {
    constexpr std::string_view defaults =
        "# Limits for automation operations, in mebibytes (MiB).\n"
        "automation_preparation_limit_mib = 1024\n"
        "automation_history_limit_mib = 2048\n";
    // Exclusive creation also protects existing files if two instances start together.
    auto* file = std::fopen(path.string().c_str(), "wbx");
    if (!file) {
        const auto error = errno;
        if (error == EEXIST) return;
        throw std::runtime_error("Cannot create default configuration " + path.string() +
                                 ": " + std::generic_category().message(error));
    }
    const bool written = std::fwrite(defaults.data(), 1, defaults.size(), file) == defaults.size();
    const bool closed = std::fclose(file) == 0;
    if (!written || !closed) {
        throw std::runtime_error("Cannot write default configuration " + path.string() + ".");
    }
}

std::size_t readLimit(const toml::table& table, std::string_view key,
                      const std::filesystem::path& path) {
    const auto* integer = table[key].as_integer();
    constexpr std::size_t bytesPerMiB = 1024 * 1024;
    if (!integer || integer->get() <= 0 ||
        static_cast<std::uint64_t>(integer->get()) >
            std::numeric_limits<std::size_t>::max() / bytesPerMiB) {
        throw std::runtime_error(path.string() + ": " + std::string(key) +
                                 " must be a positive integer in MiB that fits in memory.");
    }
    return static_cast<std::size_t>(integer->get()) * bytesPerMiB;
}

} // namespace

ApplicationConfig ApplicationConfig::Load(const std::filesystem::path& path) {
    createDefaultsIfMissing(path);
    toml::table table;
    try {
        table = toml::parse_file(path.string());
    } catch (const toml::parse_error& error) {
        std::ostringstream message;
        message << "Cannot load configuration " << path.string() << ": "
                << error.description() << " (line " << error.source().begin.line << ")";
        throw std::runtime_error(message.str());
    }
    for (const auto& [key, value] : table) {
        if (key.str() != "automation_preparation_limit_mib" &&
            key.str() != "automation_history_limit_mib" &&
            key.str() != "application_resources_directory") {
            throw std::runtime_error(path.string() + ": unknown configuration key '" +
                                     std::string(key.str()) + "'.");
        }
    }
    std::filesystem::path resources;
    if (const auto* node = table.get("application_resources_directory")) {
        const auto* value = node->as_string();
        if (!value || value->get().empty()) {
            throw std::runtime_error(path.string() +
                                     ": application_resources_directory must be a non-empty string.");
        }
        resources = value->get();
    }
    return {readLimit(table, "automation_preparation_limit_mib", path),
            readLimit(table, "automation_history_limit_mib", path), std::move(resources)};
}

std::filesystem::path ResolveApplicationResourcesDirectory(
    const std::filesystem::path& configuredPath, const std::filesystem::path& installationDirectory) {
    const auto fallback = installationDirectory / "resources/assets";
    if (configuredPath.empty()) return fallback.lexically_normal();
    const auto candidate = (configuredPath.is_absolute()
        ? configuredPath : installationDirectory / configuredPath).lexically_normal();
    std::error_code error;
    const auto status = std::filesystem::status(candidate, error);
    if (error == std::errc::no_such_file_or_directory || !std::filesystem::exists(status)) {
        if (error && error != std::errc::no_such_file_or_directory) {
            throw std::filesystem::filesystem_error("Cannot inspect resources directory", candidate, error);
        }
        return fallback.lexically_normal();
    }
    if (error) {
        throw std::filesystem::filesystem_error("Cannot inspect resources directory", candidate, error);
    }
    if (!std::filesystem::is_directory(status)) {
        throw std::runtime_error("Application resources path is not a directory: " + candidate.string());
    }
    return candidate;
}

std::filesystem::path ResolveProgramResourceDirectory(
    const std::filesystem::path& configuredDirectory,
    const std::filesystem::path& bundledDirectory) {
    std::error_code error;
    const auto status = std::filesystem::status(configuredDirectory, error);
    if (error && error != std::errc::no_such_file_or_directory) {
        throw std::filesystem::filesystem_error(
            "Cannot inspect program resource directory", configuredDirectory, error);
    }
    if (std::filesystem::exists(status)) {
        if (!std::filesystem::is_directory(status)) {
            throw std::runtime_error("Program resource path is not a directory: " +
                                     configuredDirectory.string());
        }
        return configuredDirectory;
    }
    if (bundledDirectory.empty() || bundledDirectory == configuredDirectory) {
        return configuredDirectory;
    }
    error.clear();
    const auto bundledStatus = std::filesystem::status(bundledDirectory, error);
    if (error && error != std::errc::no_such_file_or_directory) {
        throw std::filesystem::filesystem_error(
            "Cannot inspect bundled program resource directory", bundledDirectory, error);
    }
    if (std::filesystem::exists(bundledStatus)) {
        if (!std::filesystem::is_directory(bundledStatus)) {
            throw std::runtime_error("Bundled program resource path is not a directory: " +
                                     bundledDirectory.string());
        }
        return bundledDirectory;
    }
    return configuredDirectory;
}

void InitializeApplicationResourcesDirectory(const std::filesystem::path& directory,
                                             const std::filesystem::path& bundledDirectory) {
    if (resourcesDirectory) {
        throw std::logic_error("Application resources directory was already initialized.");
    }
    if (directory.empty()) throw std::invalid_argument("Application resources directory is empty.");
    const auto bundledShaders = bundledDirectory.empty() ? std::filesystem::path{} :
        bundledDirectory / "shaders";
    const auto bundledPython = bundledDirectory.empty() ? std::filesystem::path{} :
        bundledDirectory / "python";
    const auto shaders = ResolveProgramResourceDirectory(directory / "shaders", bundledShaders);
    const auto python = ResolveProgramResourceDirectory(directory / "python", bundledPython);
    if (shaders != directory / "shaders") {
        std::cerr << "Configured shader directory is missing; using bundled shaders: "
                  << shaders << '\n';
    }
    if (python != directory / "python") {
        std::cerr << "Configured Python resources are missing; using bundled resources: "
                  << python << '\n';
    }
    resourcesDirectory.emplace(directory);
    shadersDirectory.emplace(shaders);
    pythonDirectory.emplace(python);
}

const std::filesystem::path& ApplicationShadersDirectory() {
    if (!shadersDirectory) {
        throw std::logic_error("Application resources directory has not been initialized.");
    }
    return *shadersDirectory;
}

const std::filesystem::path& ApplicationPythonDirectory() {
    if (!pythonDirectory) {
        throw std::logic_error("Application resources directory has not been initialized.");
    }
    return *pythonDirectory;
}

const std::filesystem::path& ApplicationResourcesDirectory() {
    if (!resourcesDirectory) {
        throw std::logic_error("Application resources directory has not been initialized.");
    }
    return *resourcesDirectory;
}
