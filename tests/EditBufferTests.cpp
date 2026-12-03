#include "EditBuffer.hpp"
#include "StampProjection.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void testWeightedCaptureAndSample() {
    SphericalGrid grid({1000, 0.0, 901});
    const auto snapshot = grid.GetSnapshot();
    const auto count = snapshot->GetVertices().size();
    std::vector<float> values(count, 200.0F);
    std::vector<float> selection(count, 0.0F);
    selection[0] = 0.5F;
    grid.SetSelectionWeights(selection);

    EditBuffer buffer;
    buffer.Capture(*grid.GetSnapshot(), values);
    const auto sample = buffer.GetSample({0.0, 0.0});
    check(sample.has_value() && std::abs(sample->weightedValue - 100.0F) < 1e-4F &&
              std::abs(sample->weight - 0.5F) < 1e-5F,
          "Clipboard did not preserve the selection-weighted value.");
    check(buffer.GetWidth() > 0.0 && buffer.GetHeight() > 0.0,
          "A one-vertex selection did not have a usable paste footprint.");
    check(!buffer.GetSample({buffer.GetMinimumX() - 1.0, 0.0}),
          "Clipboard sampling escaped its captured footprint.");
}

void testInvalidCapture() {
    SphericalGrid grid({1000, 0.0, 902});
    const auto snapshot = grid.GetSnapshot();
    std::vector<float> values(snapshot->GetVertices().size(), 0.0F);
    EditBuffer buffer;
    bool rejected = false;
    try {
        buffer.Capture(*snapshot, values);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected && buffer.IsEmpty(),
          "Clipboard accepted a capture without an active selection.");

    std::vector<float> selection(values.size(), 0.0F);
    selection[0] = 1.0F;
    grid.SetSelectionWeights(selection);
    rejected = false;
    try {
        buffer.Capture(*grid.GetSnapshot(), std::span<const float>(values).first(1));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected && buffer.IsEmpty(),
          "Clipboard accepted value data with the wrong vertex count.");
}

void testSelectionHole() {
    SphericalGrid grid({1000, 0.0, 903});
    const auto snapshot = grid.GetSnapshot();
    const auto centre = glm::dvec3(snapshot->GetVertices()[0].position);
    std::vector<float> selection(snapshot->GetVertices().size(), 0.0F);
    for (const auto index : snapshot->FindWithinRadius(centre, 2500.0)) {
        selection[index] = 0.5F;
    }
    selection[0] = 0.0F;
    grid.SetSelectionWeights(selection);
    EditBuffer buffer;
    buffer.Capture(*grid.GetSnapshot(), std::vector<float>(selection.size(), 200.0F));
    const StampProjectionTransform projection(StampProjection::AzimuthalEquidistant,
        buffer.GetCentre(), snapshot->GetOptions().planetRadius, 0.0);
    const auto point = projection.Project(centre);
    const auto sample = point ? buffer.GetSample(*point) : std::nullopt;
    check(sample && sample->weight == 0.0F && sample->weightedValue == 0.0F,
          "Clipboard capture filled an unselected hole in the selection mask.");
}

} // namespace

int main() {
    try {
        testWeightedCaptureAndSample();
        testInvalidCapture();
        testSelectionHole();
    } catch (const std::exception& error) {
        std::cerr << "Edit buffer test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "Edit buffer tests passed.\n";
}
