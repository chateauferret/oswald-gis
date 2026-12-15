#pragma once

#include <cstddef>
#include <filesystem>

struct ApplicationConfig {
    std::size_t automationPreparationLimitBytes;
    std::size_t automationHistoryLimitBytes;

    static ApplicationConfig Load(const std::filesystem::path& path);
};
