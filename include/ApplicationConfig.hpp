#pragma once

#include <cstddef>
#include <filesystem>

struct ApplicationConfig {
    std::size_t automationPreparationLimitBytes;
    std::size_t automationHistoryLimitBytes;
    std::filesystem::path applicationResourcesDirectory;

    static ApplicationConfig Load(const std::filesystem::path& path);
};

std::filesystem::path ResolveApplicationResourcesDirectory(
    const std::filesystem::path& configuredPath, const std::filesystem::path& installationDirectory);
std::filesystem::path ResolveProgramResourceDirectory(
    const std::filesystem::path& configuredDirectory,
    const std::filesystem::path& bundledDirectory);
void InitializeApplicationResourcesDirectory(
    const std::filesystem::path& directory,
    const std::filesystem::path& bundledDirectory = {});
const std::filesystem::path& ApplicationResourcesDirectory();
const std::filesystem::path& ApplicationShadersDirectory();
const std::filesystem::path& ApplicationPythonDirectory();
