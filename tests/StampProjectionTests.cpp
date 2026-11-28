#include "StampProjection.hpp"

#include <cmath>
#include <iostream>
#include <numbers>
#include <stdexcept>

namespace {
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void testProjection(StampProjection projection, glm::dvec3 centre, double rotation) {
    const StampProjectionTransform transform(projection, centre, 6371.0, rotation);
    const double northing = projection == StampProjection::Equirectangular && centre.z == 1.0
        ? -200.0 : 200.0;
    for (const glm::dvec2 coordinates : {glm::dvec2(0, 0), glm::dvec2(100, northing),
                                         glm::dvec2(-300, -400)}) {
        const auto point = transform.Unproject(coordinates);
        check(point.has_value(), "Expected valid unprojected point.");
        const auto result = transform.Project(*point);
        check(result.has_value() && glm::length(*result - coordinates) < 1e-8,
              "Projection round trip failed.");
    }
}
}

int main() {
    try {
        for (const auto projection : {StampProjection::Orthographic,
                                      StampProjection::AzimuthalEquidistant,
                                      StampProjection::Equirectangular}) {
            const double rotation = projection == StampProjection::Equirectangular ? 0.0 : 43.0;
            testProjection(projection, {0, -1, 0}, rotation);
            testProjection(projection, {0, 1, 0}, rotation);
            testProjection(projection, {0, 0, 1}, rotation);
        }
        const StampProjectionTransform orthographic(StampProjection::Orthographic,
                                                    {0, -1, 0}, 6371.0, 90.0);
        const auto rotated = orthographic.Unproject({100, 0});
        check(rotated && rotated->z < 0.0, "Positive rotation must be clockwise.");
        check(!orthographic.Project({0, 1, 0}) && !orthographic.Unproject({6372, 0}),
              "Orthographic projection accepted the far hemisphere.");
        const StampProjectionTransform equidistant(StampProjection::AzimuthalEquidistant,
                                                    {0, -1, 0}, 6371.0, 0.0);
        check(!equidistant.Project({0, 1, 0}) &&
              !equidistant.Unproject({std::numbers::pi * 6371.0, 0}),
              "Azimuthal projection accepted the antipode.");
        const StampProjectionTransform map(StampProjection::Equirectangular,
                                            {0, 1, 0}, 6371.0, 0.0);
        check(!map.Unproject({0, 6371.0 * std::numbers::pi}),
              "Equirectangular projection crossed a pole.");
        const auto acrossSeam = map.Project({0.01, 1.0, 0});
        check(acrossSeam && std::abs(acrossSeam->x) < 100.0,
              "Equirectangular longitude did not wrap at the antimeridian.");
        std::cout << "Stamp projection tests passed.\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
