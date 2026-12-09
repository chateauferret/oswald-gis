#include "EditBuffer.hpp"

#include "StampProjection.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>

EditBuffer::EditBuffer() : adaptor_{indexPoints_} {}

void EditBuffer::Capture(const SphericalGridSnapshot& grid, std::span<const float> values,
                         std::span<const std::uint8_t> validity) {
    const auto& vertices = grid.GetVertices();
    if (!grid.HasSelection() || values.size() != vertices.size() ||
        (!validity.empty() && validity.size() != values.size())) {
        throw std::invalid_argument("Clipboard capture requires a matching active selection.");
    }

    glm::dvec3 weightedCentre(0.0);
    double totalWeight = 0.0;
    for (const auto& vertex : vertices) {
        const double weight = std::clamp(static_cast<double>(vertex.selectionWeight), 0.0, 1.0);
        if (weight > 0.0) {
            weightedCentre += glm::dvec3(vertex.position) * weight;
            totalWeight += weight;
        }
    }
    if (totalWeight == 0.0 || glm::length(weightedCentre) <= 1e-12) {
        throw std::invalid_argument("Clipboard capture requires a non-empty selection.");
    }

    centre_ = glm::normalize(weightedCentre);
    const StampProjectionTransform projection(StampProjection::AzimuthalEquidistant,
        centre_, grid.GetOptions().planetRadius, 0.0);

    std::vector<glm::vec3> points;
    std::vector<float> weightedValues;
    std::vector<float> weights;
    glm::dvec2 minimum(std::numeric_limits<double>::infinity());
    glm::dvec2 maximum(-std::numeric_limits<double>::infinity());
    bool hasSelectedPoint = false;
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        const double weight = std::clamp(static_cast<double>(vertices[i].selectionWeight), 0.0, 1.0);
        if (weight == 0.0) continue;
        const auto position = projection.Project(glm::dvec3(vertices[i].position));
        if (!position || std::hypot(position->x, position->y) >=
                             std::numbers::pi * grid.GetOptions().planetRadius) {
            continue;
        }
        if (!std::isfinite(values[i]) || std::abs(values[i]) > 32767.0F) {
            throw std::invalid_argument("Clipboard values must be finite and in range.");
        }
        points.emplace_back(static_cast<float>(position->x),
                            static_cast<float>(position->y), 0.0F);
        const double validWeight = validity.empty() || validity[i] ? weight : 0.0;
        weightedValues.push_back(static_cast<float>(values[i] * validWeight));
        weights.push_back(static_cast<float>(validWeight));
        minimum = glm::min(minimum, *position);
        maximum = glm::max(maximum, *position);
        hasSelectedPoint = hasSelectedPoint || validWeight > 0.0;
    }
    if (!hasSelectedPoint || points.empty()) {
        throw std::invalid_argument("Clipboard capture has no projectable selected vertices.");
    }

    // Keep holes in the mask instead of interpolating across them as selected data.
    for (const auto& vertex : vertices) {
        if (vertex.selectionWeight > 0.0F) continue;
        const auto position = projection.Project(glm::dvec3(vertex.position));
        if (!position || position->x < minimum.x || position->x > maximum.x ||
            position->y < minimum.y || position->y > maximum.y) {
            continue;
        }
        points.emplace_back(static_cast<float>(position->x),
                            static_cast<float>(position->y), 0.0F);
        weightedValues.push_back(0.0F);
        weights.push_back(0.0F);
    }

    indexPoints_ = std::move(points);
    weightedValues_ = std::move(weightedValues);
    weights_ = std::move(weights);
    minimum_ = minimum;
    maximum_ = maximum;
    const auto width = GetWidth();
    const auto height = GetHeight();
    if (width < 1e-6) {
        minimum_.x -= 0.5;
        maximum_.x += 0.5;
    }
    if (height < 1e-6) {
        minimum_.y -= 0.5;
        maximum_.y += 0.5;
    }
    index_ = std::make_unique<KDTree3D>(3, adaptor_,
        nanoflann::KDTreeSingleIndexAdaptorParams(10));
    index_->buildIndex();
}

std::optional<EditBuffer::Sample> EditBuffer::GetSample(glm::dvec2 positionKm) const {
    if (!index_ || !std::isfinite(positionKm.x) || !std::isfinite(positionKm.y) ||
        positionKm.x < minimum_.x || positionKm.x > maximum_.x ||
        positionKm.y < minimum_.y || positionKm.y > maximum_.y) {
        return std::nullopt;
    }

    constexpr std::size_t count = 4;
    std::array<std::size_t, count> indices{};
    std::array<float, count> distances{};
    nanoflann::KNNResultSet<float> result(count);
    result.init(indices.data(), distances.data());
    const std::array query{static_cast<float>(positionKm.x),
                           static_cast<float>(positionKm.y), 0.0F};
    index_->findNeighbors(result, query.data(), nanoflann::SearchParameters());
    if (result.size() == 0) return std::nullopt;

    double weightedValue = 0.0;
    double weight = 0.0;
    double total = 0.0;
    for (std::size_t i = 0; i < result.size(); ++i) {
        if (distances[i] <= 1e-12F) {
            return Sample{weightedValues_[indices[i]], weights_[indices[i]]};
        }
        const double inverseDistance = 1.0 / std::sqrt(distances[i]);
        weightedValue += weightedValues_[indices[i]] * inverseDistance;
        weight += weights_[indices[i]] * inverseDistance;
        total += inverseDistance;
    }
    return Sample{static_cast<float>(weightedValue / total),
                  static_cast<float>(weight / total)};
}
