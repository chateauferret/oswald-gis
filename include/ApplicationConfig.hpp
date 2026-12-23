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
void InitializeApplicationResourcesDirectory(const std::filesystem::path& directory);
const std::filesystem::path& ApplicationResourcesDirectory();
