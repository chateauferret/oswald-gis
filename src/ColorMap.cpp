#include "ColorMap.hpp"

#include <array>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

ColorMap::ColorMap(std::vector<glm::vec4> stops, std::vector<glm::vec2> alphaStops,
                                     bool interpolate)
        : stops_(std::move(stops)), alphaStops_(std::move(alphaStops)),
            interpolate_(interpolate) {}

ColorMap ColorMap::Create(std::vector<glm::vec4> stops) {
    return Create(std::move(stops), {{-32767.0F, 1.0F}, {32767.0F, 1.0F}}, true);
}

ColorMap ColorMap::Create(std::vector<glm::vec4> stops, std::vector<glm::vec2> alphaStops,
                          bool interpolate) {
    if (stops.size() < 2) {
        throw std::invalid_argument("A colour map needs at least two stops.");
    }
    for (const auto& stop : stops) {
        if (!std::isfinite(stop.x) || stop.x < -32767.0F || stop.x > 32767.0F) {
            throw std::invalid_argument("Colour-map elevations must be finite and in [-32767, +32767].");
        }
        for (glm::length_t component = 1; component < 4; ++component) {
            if (!std::isfinite(stop[component]) || stop[component] < 0.0F || stop[component] > 1.0F) {
                throw std::invalid_argument("Colour-map RGB components must be finite and in [0, 1].");
            }
        }
    }
    std::sort(stops.begin(), stops.end(), [](const glm::vec4& a, const glm::vec4& b) {
        return a.x < b.x;
    });
    if (stops.front().x != -32767.0F || stops.back().x != 32767.0F) {
        throw std::invalid_argument("A colour map must span -32767 to +32767.");
    }
    for (std::size_t i = 1; i < stops.size(); ++i) {
        if (stops[i].x <= stops[i - 1].x) {
            throw std::invalid_argument("Colour-map stop elevations must be strictly increasing.");
        }
    }
    if (alphaStops.empty()) throw std::invalid_argument("A colour map needs at least one alpha stop.");
    for (const auto& stop : alphaStops) {
        if (!std::isfinite(stop.x) || stop.x < -32767.0F || stop.x > 32767.0F ||
            !std::isfinite(stop.y) || stop.y < 0.0F || stop.y > 1.0F) {
            throw std::invalid_argument("Alpha stops must have distinct elevations in [-32767, +32767] and finite alpha in [0, 1].");
        }
    }
    std::sort(alphaStops.begin(), alphaStops.end(), [](const auto& a, const auto& b) {
        return a.x < b.x;
    });
    for (std::size_t i = 1; i < alphaStops.size(); ++i) {
        if (alphaStops[i].x <= alphaStops[i - 1].x) {
            throw std::invalid_argument("Alpha stops must have distinct elevations in [-32767, +32767] and finite alpha in [0, 1].");
        }
    }
    return ColorMap(std::move(stops), std::move(alphaStops), interpolate);
}

void ColorMap::Save(const std::filesystem::path& path) const {
    const auto temporary = path.parent_path() / (path.filename().string() + ".tmp");
    {
        std::ofstream output(temporary, std::ios::trunc);
        if (!output) {
            throw std::runtime_error("Cannot open colour map for writing: " + temporary.string());
        }
        output << "# Elevation (nominally feet) and normalized RGB components; alpha lines contain elevation and opacity.\n";
        output << "# Keep the endpoints -32767 and +32767 for a complete colour map.\n";
        output << "interpolate " << (interpolate_ ? "true" : "false") << '\n';
        output << std::showpoint << std::setprecision(9);
        for (const auto& stop : stops_) {
            output << stop.x << ' '
                   << stop.y << ' ' << stop.z << ' ' << stop.w << '\n';
        }
        for (const auto& stop : alphaStops_) output << "alpha " << stop.x << ' ' << stop.y << '\n';
        if (!output) {
            throw std::runtime_error("Failed to write colour map: " + temporary.string());
        }
    }
    std::error_code error;
    std::filesystem::remove(path, error);
    if (error) {
        throw std::runtime_error("Cannot replace colour map: " + path.string());
    }
    std::filesystem::rename(temporary, path, error);
    if (error) {
        std::filesystem::remove(temporary, error);
        throw std::runtime_error("Cannot replace colour map: " + path.string());
    }
}

float ColorMap::SampleAlpha(float elevation) const {
    if (!std::isfinite(elevation)) throw std::invalid_argument("Colour-map elevation must be finite.");
    if (elevation <= alphaStops_.front().x) return alphaStops_.front().y;
    if (elevation >= alphaStops_.back().x) return alphaStops_.back().y;
    const auto upper = std::upper_bound(alphaStops_.begin(), alphaStops_.end(), elevation,
        [](float value, const glm::vec2& stop) { return value < stop.x; });
    const auto& lower = *(upper - 1);
    return glm::mix(lower.y, upper->y, (elevation - lower.x) / (upper->x - lower.x));
}

glm::vec4 ColorMap::SampleRgba(float elevation) const {
    return glm::vec4(Sample(elevation), SampleAlpha(elevation));
}

bool ColorMap::IsOpaque() const {
    return std::all_of(alphaStops_.begin(), alphaStops_.end(),
                       [](const auto& stop) { return stop.y == 1.0F; });
}

std::vector<glm::vec4> ColorMap::PackRgbaStops() const {
    std::vector<float> positions;
    positions.reserve(stops_.size() + alphaStops_.size());
    for (const auto& stop : stops_) positions.push_back(stop.x);
    for (const auto& stop : alphaStops_) positions.push_back(stop.x);
    std::sort(positions.begin(), positions.end());
    positions.erase(std::unique(positions.begin(), positions.end()), positions.end());
    std::vector<glm::vec4> result;
    result.reserve(positions.size() * 2);
    for (float elevation : positions) {
        const auto colorStop = std::lower_bound(stops_.begin(), stops_.end(), elevation,
            [](const glm::vec4& stop, float value) { return stop.x < value; });
        const auto alphaStop = std::lower_bound(alphaStops_.begin(), alphaStops_.end(), elevation,
            [](const glm::vec2& stop, float value) { return stop.x < value; });
        const glm::vec3 color = colorStop != stops_.end() && colorStop->x == elevation
            ? glm::vec3(colorStop->y, colorStop->z, colorStop->w) : Sample(elevation);
        const float alpha = alphaStop != alphaStops_.end() && alphaStop->x == elevation
            ? alphaStop->y : SampleAlpha(elevation);
        const glm::vec4 rgba(color, alpha);
        result.emplace_back(elevation, rgba.r, rgba.g, rgba.b);
        result.emplace_back(rgba.a, 0, 0, 0);
    }
    return result;
}

glm::vec3 ColorMap::Sample(float elevation) const {
    if (!std::isfinite(elevation)) {
        throw std::invalid_argument("Colour-map elevation must be finite.");
    }
    const float value = std::clamp(elevation, stops_.front().x, stops_.back().x);
    if (value >= stops_.back().x) {
        const auto& stop = stops_.back();
        return glm::vec3(stop.y, stop.z, stop.w);
    }
    auto upper = std::upper_bound(stops_.begin() + 1, stops_.end() - 1, value,
        [](float height, const glm::vec4& stop) { return height < stop.x; });
    const auto& lower = *(upper - 1);
    const float blend = (value - lower.x) / (upper->x - lower.x);
    if (!interpolate_) return glm::vec3(lower.y, lower.z, lower.w);
    return glm::mix(glm::vec3(lower.y, lower.z, lower.w),
                    glm::vec3(upper->y, upper->z, upper->w), blend);
}

ColorMap ColorMap::Load(const std::filesystem::path& path) {
    std::ifstream input(path);
    if (!input) {
        throw std::runtime_error("Cannot open colour map: " + path.string());
    }
    std::vector<glm::vec4> stops;
    std::vector<glm::vec2> alphaStops;
    std::vector<glm::vec2> inlineAlphaStops;
    bool hasInlineAlpha = false;
    bool interpolate = true;
    bool hasInterpolationSetting = false;
    std::size_t lineNumber = 0;
    const auto fail = [&](const std::string& reason) {
        throw std::runtime_error("Invalid colour map " + path.string() + ":" +
                                 std::to_string(lineNumber) + ": " + reason);
    };
    std::string line;
    while (std::getline(input, line)) {
        ++lineNumber;
        line = line.substr(0, line.find('#'));
        std::istringstream fields(line);
        std::string token;
        if (!(fields >> token)) {
            continue;
        }
        if (token == "interpolate") {
            std::string setting;
            std::string extra;
            if (hasInterpolationSetting || !(fields >> setting) || (fields >> extra) ||
                (setting != "true" && setting != "false")) {
                fail("Expected a single 'interpolate true' or 'interpolate false' setting.");
            }
            interpolate = setting == "true";
            hasInterpolationSetting = true;
            continue;
        }
        if (token == "alpha") {
            float elevation = 0, alpha = 0;
            std::string extra;
            if (!(fields >> elevation >> alpha) || (fields >> extra) ||
                !std::isfinite(elevation) || elevation < -32767.0F || elevation > 32767.0F ||
                !std::isfinite(alpha) || alpha < 0 || alpha > 1 ||
                (!alphaStops.empty() && elevation <= alphaStops.back().x)) {
                fail("Expected alpha followed by a strictly increasing elevation and opacity in [0, 1].");
            }
            alphaStops.emplace_back(elevation, alpha);
            continue;
        }
        const auto elevation = token;
        std::array<std::string, 4> rgb;
        std::size_t colorFields = 0;
        while (fields >> token) {
            if (colorFields == rgb.size()) {
                fail("Expected elevation followed by RRGGBB, RRGGBBAA, RGB or RGBA components.");
            }
            rgb[colorFields++] = token;
        }
        glm::vec4 stop{};
        if (colorFields != 1 && colorFields != 3 && colorFields != 4) {
            fail("Expected elevation followed by RRGGBB, RRGGBBAA, RGB or RGBA components.");
        }
        const auto parseFloat = [&](const std::string& value) {
            std::istringstream number(value);
            float result = 0.0F;
            if (!(number >> result) || !number.eof() || !std::isfinite(result)) {
                fail("Expected a finite decimal number.");
            }
            return result;
        };
        stop.x = parseFloat(elevation);
        if (!std::isfinite(stop.x) || stop.x < -32767.0F || stop.x > 32767.0F) {
            fail("Elevations must be finite and in [-32767, +32767].");
        }
        if (colorFields == 1) {
            const auto& value = rgb[0];
            unsigned int color = 0;
            const auto result = std::from_chars(value.data(), value.data() + value.size(), color, 16);
            if ((value.size() != 6 && value.size() != 8) ||
                value.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos ||
                result.ec != std::errc{} || result.ptr != value.data() + value.size()) {
                fail("Hex colour must contain six or eight digits: RRGGBB or RRGGBBAA.");
            }
            if (value.size() == 8) {
                hasInlineAlpha = true;
                inlineAlphaStops.emplace_back(stop.x, static_cast<float>(color & 255) / 255.0F);
                color >>= 8;
            } else {
                hasInlineAlpha |= colorFields == 4;
                inlineAlphaStops.emplace_back(stop.x, 1.0F);
            }
            stop.y = static_cast<float>((color >> 16) & 255) / 255.0F;
            stop.z = static_cast<float>((color >> 8) & 255) / 255.0F;
            stop.w = static_cast<float>(color & 255) / 255.0F;
        } else {
            bool floating = false;
            for (std::size_t i = 0; i < colorFields; ++i) {
                floating |= rgb[i].find_first_of(".eE") != std::string::npos;
            }
            float opacity = 1.0F;
            for (std::size_t i = 0; i < colorFields; ++i) {
                float component = 0.0F;
                if (floating) {
                    component = parseFloat(rgb[i]);
                    if (component < 0.0F || component > 1.0F) {
                        fail("Floating RGB components must be in [0, 1].");
                    }
                } else {
                    const auto& value = rgb[i];
                    unsigned int byte = 0;
                    const auto result = std::from_chars(value.data(), value.data() + value.size(),
                                                        byte, 10);
                    if (result.ec != std::errc{} || result.ptr != value.data() + value.size() ||
                        byte > 255) {
                        fail("Decimal RGB bytes must be integers in [0, 255].");
                    }
                    component = static_cast<float>(byte) / 255.0F;
                }
                if (i == 3) opacity = component;
                else stop[static_cast<glm::vec4::length_type>(i + 1)] = component;
            }
            inlineAlphaStops.emplace_back(stop.x, opacity);
        }
        if (!stops.empty() && stop.x <= stops.back().x) {
            fail("Stop elevations must be strictly increasing.");
        }
        stops.push_back(stop);
    }
    if (input.bad()) {
        throw std::runtime_error("Failed to read colour map: " + path.string());
    }
    if (stops.size() < 2 || stops.front().x != -32767.0F || stops.back().x != 32767.0F) {
        fail("The map needs at least two stops with endpoints -32767 and +32767.");
    }
    if (!alphaStops.empty() && hasInlineAlpha) {
        fail("Use either inline alpha components or separate alpha stops, not both.");
    }
    if (alphaStops.empty()) {
        const bool opaque = std::all_of(inlineAlphaStops.begin(), inlineAlphaStops.end(),
                                        [](const auto& stop) { return stop.y == 1.0F; });
        alphaStops = opaque ? std::vector<glm::vec2>{{-32767.0F, 1.0F}, {32767.0F, 1.0F}}
                            : std::move(inlineAlphaStops);
    }
    return ColorMap(std::move(stops), std::move(alphaStops), interpolate);
}
