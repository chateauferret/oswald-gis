#pragma once

#include <glm/glm.hpp>

#include <filesystem>
#include <span>
#include <vector>

class ColorMap {
public:
    static ColorMap Load(const std::filesystem::path& path);
    static ColorMap Create(std::vector<glm::vec4> stops);
    static ColorMap Create(std::vector<glm::vec4> stops, std::vector<glm::vec2> alphaStops,
                           bool interpolate = true);

    void Save(const std::filesystem::path& path) const;

    // Each stop contains elevation (nominally feet), followed by normalized RGB.
    std::span<const glm::vec4> GetStops() const { return stops_; }
    // Independent elevation/alpha keys, linearly interpolated and clamped at the endpoints.
    std::span<const glm::vec2> GetAlphaStops() const { return alphaStops_; }
    glm::vec3 Sample(float elevation) const;
    float SampleAlpha(float elevation) const;
    glm::vec4 SampleRgba(float elevation) const;
    bool IsInterpolated() const { return interpolate_; }
    bool IsOpaque() const;
    // Two vec4 entries per combined breakpoint: elevation/RGB, then alpha in x.
    std::vector<glm::vec4> PackRgbaStops() const;

private:
    ColorMap(std::vector<glm::vec4> stops, std::vector<glm::vec2> alphaStops,
             bool interpolate);
    std::vector<glm::vec4> stops_;
    std::vector<glm::vec2> alphaStops_;
    bool interpolate_ = true;
};
