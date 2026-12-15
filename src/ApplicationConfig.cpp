#include "ApplicationConfig.hpp"

#include <toml++/toml.hpp>

#include <cerrno>
#include <cstdio>
#include <cstdint>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

namespace {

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
            key.str() != "automation_history_limit_mib") {
            throw std::runtime_error(path.string() + ": unknown configuration key '" +
                                     std::string(key.str()) + "'.");
        }
    }
    return {readLimit(table, "automation_preparation_limit_mib", path),
            readLimit(table, "automation_history_limit_mib", path)};
}
