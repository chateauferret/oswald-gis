#pragma once

#include <glm/glm.hpp>

#include <optional>

enum class StampProjection {
    Orthographic,
    AzimuthalEquidistant,
    Equirectangular
};

// Coordinates are in kilometres in the source image plane, with x east and y north.
// Equirectangular coordinates use the planet radius as their standard scale.
class StampProjectionTransform {
public:
    StampProjectionTransform(StampProjection projection, glm::dvec3 centre,
                             double planetRadiusKm, double clockwiseDegrees);

    // Points outside a projection's unambiguous domain have no coordinates.
    std::optional<glm::dvec2> Project(glm::dvec3 point) const;
    std::optional<glm::dvec3> Unproject(glm::dvec2 positionKm) const;

private:
    StampProjection projection_;
    glm::dvec3 centre_;
    glm::dvec3 east_;
    glm::dvec3 north_;
    double radius_;
    double latitude_;
    double longitude_;
    double cosine_;
    double sine_;
};
