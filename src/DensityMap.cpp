#include "SphericalGrid.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <vector>

std::vector<double> SphericalGridSnapshot::GetVoronoiAreas() const {
    const auto& vertices = GetVertices();
    const auto& indices = GetTriangleIndices();
    std::vector<double> areas(vertices.size(), 0.0);
    if (vertices.empty() || indices.empty()) return areas;

    const auto triangleArea = [](glm::dvec3 a, glm::dvec3 b, glm::dvec3 c) {
        a = glm::normalize(a); b = glm::normalize(b); c = glm::normalize(c);
        const double numerator = std::abs(glm::dot(a, glm::cross(b, c)));
        const double denominator = 1.0 + glm::dot(a, b) + glm::dot(b, c) + glm::dot(c, a);
        return 2.0 * std::atan2(numerator, denominator);
    };

    for (std::size_t face = 0; face + 2 < indices.size(); face += 3) {
        const std::array<std::uint32_t, 3> corner{indices[face], indices[face + 1], indices[face + 2]};
        std::array<glm::dvec3, 3> p{};
        for (std::size_t i = 0; i < 3; ++i)
            p[i] = glm::normalize(glm::dvec3(vertices[corner[i]].position));

        glm::dvec3 normal = glm::cross(p[1] - p[0], p[2] - p[0]);
        if (glm::dot(normal, p[0] + p[1] + p[2]) < 0.0) normal = -normal;
        if (glm::length(normal) == 0.0) continue;
        const glm::dvec3 circumcenter = glm::normalize(normal);

        for (std::size_t i = 0; i < 3; ++i) {
            const glm::dvec3& a = p[i];
            const glm::dvec3 m1 = glm::normalize(a + p[(i + 1) % 3]);
            const glm::dvec3 m2 = glm::normalize(a + p[(i + 2) % 3]);
            const double sign = glm::dot(glm::cross(m1 - a, m2 - a), a) >= 0.0 ? 1.0 : -1.0;
            if (sign > 0.0) {
                areas[corner[i]] += triangleArea(a, m1, circumcenter);
                areas[corner[i]] += triangleArea(a, circumcenter, m2);
            } else {
                areas[corner[i]] += triangleArea(a, circumcenter, m1);
                areas[corner[i]] += triangleArea(a, m2, circumcenter);
            }
        }
    }
    return areas;
}

std::vector<float> SphericalGridSnapshot::GetDensityValues() const {
    const auto areas = GetVoronoiAreas();
    std::vector<float> density(areas.size(), 0.0F);
    double minimum = std::numeric_limits<double>::infinity();
    double maximum = 0.0;
    for (double area : areas) {
        if (std::isfinite(area) && area > 0.0) {
            minimum = std::min(minimum, area);
            maximum = std::max(maximum, area);
        }
    }
    if (!std::isfinite(minimum) || maximum <= minimum) return density;

    for (std::size_t i = 0; i < areas.size(); ++i) {
        const double relative = (areas[i] - minimum) / (maximum - minimum);
        density[i] = static_cast<float>(std::clamp((1.0 - relative) * 65536.0, 0.0, 65536.0));
    }
    return density;
}
