#pragma once

#include "BrushTool.hpp"
#include "StampProjection.hpp"

#include <filesystem>
#include <optional>
#include <span>
#include <vector>

class StampRaster {
public:
    static StampRaster Load(const std::filesystem::path& path);
    int Width() const { return width_; }
    int Height() const { return height_; }
    bool HasAlpha() const { return hasAlpha_; }
    float Luminance(double u, double v) const;
    float Alpha(double u, double v) const;

private:
    friend class ElevationRaster;
    int width_ = 0;
    int height_ = 0;
    bool hasAlpha_ = false;
    std::vector<float> luminance_;
    std::vector<float> alpha_;
};

enum class StampMask { None, Alpha, Image, Falloff };

struct StampSettings {
    StampProjection projection = StampProjection::Orthographic;
    StampMask mask = StampMask::None;
    NoiseSettings::Operation operation = NoiseSettings::Operation::Replace;
    double kilometresPerPixel = 1.0;
    double clockwiseDegrees = 0.0;
    double falloffPercent = 25.0;
    float rangeBetween = -32767.0F;
    float rangeAnd = 32767.0F;
};

// The same footprint and mask are used for application and preview.
class RasterStamp {
public:
    RasterStamp(const StampRaster& image, const StampRaster* mask, StampSettings settings,
                glm::dvec3 centre, double planetRadiusKm);
    std::optional<glm::dvec2> Coordinates(glm::dvec3 point) const;
    std::optional<glm::dvec3> Point(double u, double v) const;
    float Weight(double u, double v) const;
    float Value(double u, double v) const;
    std::vector<std::size_t> Apply(const SphericalGridSnapshot& grid,
                                   std::vector<float>& elevations,
                                   std::span<const std::uint8_t> validity = {}) const;

private:
    const StampRaster& image_;
    const StampRaster* mask_;
    StampSettings settings_;
    StampProjectionTransform transform_;
    double widthKm_;
    double heightKm_;
    double planetRadiusKm_;
};
