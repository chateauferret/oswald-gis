#pragma once

#include "SphericalGrid.hpp"

#include <memory>
#include <optional>
#include <span>
#include <vector>

class EditBuffer {
public:
    struct Sample {
        float weightedValue = 0.0F;
        float weight = 0.0F;
    };

    EditBuffer();
    EditBuffer(const EditBuffer&) = delete;
    EditBuffer& operator=(const EditBuffer&) = delete;

    void Capture(const SphericalGridSnapshot& grid, std::span<const float> values,
                 std::span<const std::uint8_t> validity = {});
    bool IsEmpty() const { return index_ == nullptr; }
    glm::dvec3 GetCentre() const { return centre_; }
    double GetMinimumX() const { return minimum_.x; }
    double GetMinimumY() const { return minimum_.y; }
    double GetWidth() const { return maximum_.x - minimum_.x; }
    double GetHeight() const { return maximum_.y - minimum_.y; }
    std::optional<Sample> GetSample(glm::dvec2 positionKm) const;

private:
    std::vector<glm::vec3> indexPoints_;
    PointCloudAdaptor adaptor_;
    std::unique_ptr<KDTree3D> index_;
    std::vector<float> weightedValues_;
    std::vector<float> weights_;
    glm::dvec3 centre_{0.0};
    glm::dvec2 minimum_{0.0};
    glm::dvec2 maximum_{0.0};
};
