#include "StampRaster.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

RasterStamp::RasterStamp(const StampRaster& image, const StampRaster* mask,
                         StampSettings settings, glm::dvec3 centre, double planetRadiusKm)
    : image_(image), mask_(mask), settings_(settings),
      transform_(settings.projection, centre, planetRadiusKm,
                 settings.projection == StampProjection::Equirectangular ? 0.0 :
                 settings.clockwiseDegrees),
      widthKm_(image.Width() * settings.kilometresPerPixel),
      heightKm_(image.Height() * settings.kilometresPerPixel),
      planetRadiusKm_(planetRadiusKm) {
    if (image.Width() <= 0 || image.Height() <= 0 ||
        !std::isfinite(settings.kilometresPerPixel) || settings.kilometresPerPixel <= 0.0 ||
        !std::isfinite(widthKm_) || !std::isfinite(heightKm_) ||
        !std::isfinite(settings.falloffPercent) || settings.falloffPercent < 0 ||
        settings.falloffPercent > 100 || !std::isfinite(settings.rangeBetween) ||
        !std::isfinite(settings.rangeAnd) || std::abs(settings.rangeBetween) > 32767.0F ||
        std::abs(settings.rangeAnd) > 32767.0F) {
        throw std::invalid_argument("Invalid stamp dimensions, scale, falloff, or elevation range.");
    }
    if (settings.mask == StampMask::Alpha && !image.HasAlpha()) {
        throw std::invalid_argument("The stamp image has no alpha channel.");
    }
    if (settings.mask == StampMask::Image &&
        (!mask || mask->Width() != image.Width() || mask->Height() != image.Height())) {
        throw std::invalid_argument("The mask image must have the same dimensions as the stamp.");
    }
    if (settings.mask != StampMask::None && settings.mask != StampMask::Alpha &&
        settings.mask != StampMask::Image && settings.mask != StampMask::Falloff) {
        throw std::invalid_argument("Invalid stamp mask source.");
    }
    if (settings.operation < NoiseSettings::Operation::Replace ||
        settings.operation > NoiseSettings::Operation::Maximum) {
        throw std::invalid_argument("Invalid stamp blend operation.");
    }
}

std::optional<glm::dvec2> RasterStamp::Coordinates(glm::dvec3 point) const {
    const auto position = transform_.Project(point);
    if (!position) return std::nullopt;
    const glm::dvec2 uv(position->x / widthKm_ + 0.5, 0.5 - position->y / heightKm_);
    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) return std::nullopt;
    return uv;
}

std::optional<glm::dvec3> RasterStamp::Point(double u, double v) const {
    return transform_.Unproject({(u - 0.5) * widthKm_, (0.5 - v) * heightKm_});
}

float RasterStamp::Weight(double u, double v) const {
    switch (settings_.mask) {
    case StampMask::None: return 1.0F;
    case StampMask::Alpha: return image_.Alpha(u, v);
    case StampMask::Image: return mask_->Luminance(u, v);
    case StampMask::Falloff:
        if (settings_.falloffPercent == 0.0) return 1.0F;
        return static_cast<float>(std::clamp(
            2.0 * std::min({u, 1.0 - u, v, 1.0 - v}) /
                (settings_.falloffPercent / 100.0), 0.0, 1.0));
    }
    throw std::logic_error("Invalid stamp mask.");
}

float RasterStamp::Value(double u, double v) const {
    return image_.Luminance(u, v);
}

std::vector<std::size_t> RasterStamp::Apply(const SphericalGridSnapshot& grid,
                                            std::vector<float>& elevations,
                                            std::span<const std::uint8_t> validity) const {
    const auto& vertices = grid.GetVertices();
    if (elevations.size() != vertices.size()) {
        throw std::invalid_argument("Stamp elevation count must match the grid.");
    }
    if (!validity.empty() &&
        (validity.size() != elevations.size() ||
         std::any_of(validity.begin(), validity.end(), [](auto value) { return value > 1; }))) {
        throw std::invalid_argument("Stamp validity must contain one boolean per vertex.");
    }
    std::vector<std::pair<std::size_t, float>> updates;
    const double low = std::min(settings_.rangeBetween, settings_.rangeAnd);
    const double high = std::max(settings_.rangeBetween, settings_.rangeAnd);
    const double diagonal = std::hypot(widthKm_ / 2.0, heightKm_ / 2.0);
    double candidateAngle;
    if (settings_.projection == StampProjection::Orthographic) {
        candidateAngle = std::asin(std::min(1.0, diagonal / planetRadiusKm_));
    } else if (settings_.projection == StampProjection::AzimuthalEquidistant) {
        candidateAngle = std::min(std::numbers::pi, diagonal / planetRadiusKm_);
    } else {
        // A path along a meridian and then a parallel bounds great-circle distance.
        candidateAngle = std::min(std::numbers::pi,
            (widthKm_ / 2.0 + heightKm_ / 2.0) / planetRadiusKm_);
    }
    const auto centre = Point(0.5, 0.5);
    if (!centre) throw std::logic_error("Stamp projection has no centre.");
    const auto candidates = grid.FindWithinRadius(
        *centre, (candidateAngle + 1e-10) * planetRadiusKm_, planetRadiusKm_);
    for (const auto i : candidates) {
        const auto uv = Coordinates(glm::dvec3(vertices[i].position));
        if (!uv) continue;
        const double selection = grid.HasSelection() ? vertices[i].selectionWeight : 1.0;
        const double weight = Weight(uv->x, uv->y) * selection;
        if (weight <= 0.0) continue;
        const bool missing = !validity.empty() && !validity[i];
        const double current = missing ? 0.0 : elevations[i];
        if (!std::isfinite(current) || std::abs(current) > 32767.0) {
            throw std::invalid_argument("Stamp input elevations must be finite and in range.");
        }
        const double generated = low + Value(uv->x, uv->y) * (high - low);
        double target = generated;
        switch (settings_.operation) {
        case NoiseSettings::Operation::Replace: break;
        case NoiseSettings::Operation::Add: target = current + generated; break;
        case NoiseSettings::Operation::Subtract: target = current - generated; break;
        case NoiseSettings::Operation::Minimum: target = std::min(current, generated); break;
        case NoiseSettings::Operation::Maximum: target = std::max(current, generated); break;
        }
        target = std::clamp(target, -32767.0, 32767.0);
        const float result = static_cast<float>(std::clamp(
            current + weight * (target - current), -32767.0, 32767.0));
        if (result != elevations[i] || missing) updates.emplace_back(i, result);
    }
    std::vector<std::size_t> changed;
    changed.reserve(updates.size());
    for (const auto& [index, value] : updates) {
        elevations[index] = value;
        changed.push_back(index);
    }
    return changed;
}
