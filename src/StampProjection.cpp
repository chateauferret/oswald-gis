#include "StampProjection.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace {
constexpr double pi = std::numbers::pi_v<double>;

bool finite(glm::dvec3 value) {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}
}

StampProjectionTransform::StampProjectionTransform(
    StampProjection projection, glm::dvec3 centre, double planetRadiusKm,
    double clockwiseDegrees)
    : projection_(projection), radius_(planetRadiusKm) {
    const double length = glm::length(centre);
    if (!finite(centre) || !std::isfinite(length) || length == 0.0 ||
        !std::isfinite(radius_) || radius_ <= 0.0 ||
        !std::isfinite(clockwiseDegrees) || clockwiseDegrees < -180.0 ||
        clockwiseDegrees > 180.0) {
        throw std::invalid_argument("Invalid stamp projection centre, radius, or rotation.");
    }
    if (projection_ != StampProjection::Orthographic &&
        projection_ != StampProjection::AzimuthalEquidistant &&
        projection_ != StampProjection::Equirectangular) {
        throw std::invalid_argument("Unknown stamp projection.");
    }
    if (projection_ == StampProjection::Equirectangular && clockwiseDegrees != 0.0) {
        throw std::invalid_argument("Equirectangular stamps cannot be rotated.");
    }
    centre_ = centre / length;
    latitude_ = std::asin(std::clamp(centre_.z, -1.0, 1.0));
    longitude_ = std::atan2(centre_.x, -centre_.y);
    east_ = {std::cos(longitude_), std::sin(longitude_), 0.0};
    north_ = glm::cross(centre_, east_);
    const double angle = clockwiseDegrees * pi / 180.0;
    cosine_ = std::cos(angle);
    sine_ = std::sin(angle);
}

std::optional<glm::dvec2> StampProjectionTransform::Project(glm::dvec3 point) const {
    const double length = glm::length(point);
    if (!finite(point) || !std::isfinite(length) || length == 0.0) {
        throw std::invalid_argument("Stamp projection point must be finite and nonzero.");
    }
    point /= length;
    if (projection_ == StampProjection::Equirectangular) {
        const double lon = std::atan2(point.x, -point.y);
        const double lat = std::asin(std::clamp(point.z, -1.0, 1.0));
        return glm::dvec2(radius_ * std::remainder(lon - longitude_, 2.0 * pi),
                          radius_ * (lat - latitude_));
    }
    const double east = glm::dot(point, east_);
    const double north = glm::dot(point, north_);
    const double forward = std::clamp(glm::dot(point, centre_), -1.0, 1.0);
    double scale = radius_;
    if (projection_ == StampProjection::Orthographic) {
        if (forward < 0.0) return std::nullopt;
    } else {
        const double tangent = std::hypot(east, north);
        if (tangent < 1e-14 && forward < 0.0) return std::nullopt;
        if (tangent > 0.0) scale *= std::atan2(tangent, forward) / tangent;
    }
    return glm::dvec2(scale * (cosine_ * east - sine_ * north),
                      scale * (sine_ * east + cosine_ * north));
}

std::optional<glm::dvec3> StampProjectionTransform::Unproject(glm::dvec2 positionKm) const {
    if (!std::isfinite(positionKm.x) || !std::isfinite(positionKm.y)) {
        throw std::invalid_argument("Stamp coordinates must be finite.");
    }
    if (projection_ == StampProjection::Equirectangular) {
        const double latitude = latitude_ + positionKm.y / radius_;
        const double deltaLongitude = positionKm.x / radius_;
        if (latitude < -pi / 2.0 || latitude > pi / 2.0 ||
            std::abs(deltaLongitude) > pi) return std::nullopt;
        const double longitude = longitude_ + deltaLongitude;
        const double radial = std::cos(latitude);
        return glm::dvec3(radial * std::sin(longitude), -radial * std::cos(longitude),
                          std::sin(latitude));
    }
    const double east = cosine_ * positionKm.x + sine_ * positionKm.y;
    const double north = -sine_ * positionKm.x + cosine_ * positionKm.y;
    const double distance = std::hypot(east, north) / radius_;
    double angle;
    if (projection_ == StampProjection::Orthographic) {
        if (distance > 1.0) return std::nullopt;
        angle = std::asin(distance);
    } else {
        if (distance >= pi) return std::nullopt;
        angle = distance;
    }
    if (distance == 0.0) return centre_;
    return std::cos(angle) * centre_ +
           std::sin(angle) * (east * east_ + north * north_) / (distance * radius_);
}
