#include "Filter.hpp"
#include "SelectionTool.hpp"
#include "SphericalGrid.hpp"
#include "ScriptedBrushTool.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
}

int main() {
    try {
        SphericalGrid grid({1000, 0.0, 42});
        const auto count = grid.GetSnapshot()->GetVertices().size();
        auto& target = grid.AddElevationLayer("Target", "default.map", "grayscale.map");
        std::vector<float> before(count, 10.0F);
        grid.SetElevations(before);
        target.SetValidity(std::vector<std::uint8_t>(count, 1));

        std::vector<float> weights(count, 0.0F);
        weights[1] = 0.25F;
        weights[2] = 1.0F;
        grid.SetSelectionWeights(weights, true);

        FillFilter filter;
        filter.SetSettings({FillOperation::Replace, 100.0F});
        auto filtered = filter.Apply(*grid.GetSnapshot(), before, target.GetValidity());
        check(filtered[0] == 10.0F && filtered[1] == 32.5F && filtered[2] == 100.0F,
              "Fill selection weighting changed.");

        grid.SetSelectionWeights(std::vector<float>(count, 0.0F), true);
        const auto empty = filter.Apply(*grid.GetSnapshot(), before, target.GetValidity());
        check(empty == before, "Empty active selection was treated as global fill.");

        grid.SetSelectionWeights(weights, true);
        ScriptedBrushTool script("Automation baseline");
        script.GetSettings().application = BrushApplication::Elevation;
        script.SetScript("100");
        BrushSettings settings;
        settings.coverage = BrushCoverage::Selection;
        settings.validity = target.GetValidity();
        settings.writeNoData = true;
        auto scripted = before;
        const auto changed = script.Apply(*grid.GetSnapshot(), {0.0, 0.0, 1.0}, scripted, settings, 1.0);
        check(scripted[1] == 32.5F && scripted[2] == 100.0F && changed.size() == 2,
              "Scripted fill selection weighting changed.");

        script.SetScript("sqrt(-1)");
        auto failed = before;
        bool failedAsExpected = false;
        try {
            script.Apply(*grid.GetSnapshot(), {0.0, 0.0, 1.0}, failed, settings, 1.0);
        } catch (const std::exception&) {
            failedAsExpected = true;
        }
        check(failedAsExpected && failed == before,
              "Script failure was not atomic.");

        const auto cpu = SelectByValue(*grid.GetSnapshot(), -100.0, 60.0, 50.0);
        check(cpu.size() == count && cpu[1] >= 0.0F && cpu[1] <= 1.0F,
              "By-value selection baseline changed.");

        std::cout << "Automation baseline test passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Automation baseline test failed: " << error.what() << '\n';
        return 1;
    }
}
