#include "EditBuffer.hpp"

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

} // namespace

int main() {
    try {
        testWeightedCaptureAndSample();
        testInvalidCapture();
    } catch (const std::exception& error) {
        std::cerr << "Edit buffer test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "Edit buffer tests passed.\n";
}
