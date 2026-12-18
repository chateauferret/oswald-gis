#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <variant>
#include <vector>

namespace automation {

enum class InputKind { DataValue, FloatSlider, IntegerSlider, IntegerSpin, Choice, Layers };

struct InputOption {
    std::string label;
    std::string value;
};

struct InputPrompt {
    std::uint64_t token = 0;
    InputKind kind = InputKind::DataValue;
    bool logarithmic = false;
    bool multiple = false;
    double minimum = -32767;
    double maximum = 32767;
    std::vector<InputOption> options;
};

using InputValue = std::variant<std::int64_t, double, std::vector<std::string>>;
inline constexpr std::size_t maxInputOptions = 256;
inline constexpr std::size_t maxInputTextBytes = 16 * 1024;
inline constexpr double maxInputFloat = std::numeric_limits<double>::max();
inline constexpr std::int64_t minInputInteger = -2147483648LL;
inline constexpr std::int64_t maxInputInteger = 2147483647LL;

} // namespace automation
