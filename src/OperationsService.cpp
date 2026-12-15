#include "OperationsService.hpp"

#include "BrushTool.hpp"
#include "GlobeRenderer.hpp"
#include "SelectionTool.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace {

void validateActiveTarget(SphericalGrid& grid, std::string_view targetId) {
    if (!grid.HasActiveLayer()) throw std::invalid_argument("No active elevation layer.");
    if (!targetId.empty() &&
        grid.GetActiveLayer().GetIdentity()->value != targetId) {
        if (!grid.IsLayerIdValid(targetId)) {
            throw std::invalid_argument("Stale or unknown document-scoped layer ID.");
        }
        throw std::invalid_argument("Only the active elevation layer may be targeted.");
    }
}

std::vector<float> selectionWeightsOf(const SphericalGridSnapshot& snapshot) {
    std::vector<float> weights;
    weights.reserve(snapshot.GetVertices().size());
    for (const auto& vertex : snapshot.GetVertices()) {
        weights.push_back(vertex.selectionWeight);
    }
    return weights;
}

std::vector<float> elevationValuesOf(const SphericalGridSnapshot& snapshot) {
    std::vector<float> values;
    values.reserve(snapshot.GetVertices().size());
    for (const auto& vertex : snapshot.GetVertices()) {
        values.push_back(vertex.elevation);
    }
    return values;
}

class SelectionOperationCommand final : public UndoableCommand {
public:
    SelectionOperationCommand(SphericalGrid& grid, GlobeRenderer& renderer,
                              std::vector<float> before, bool beforeActive,
                              std::vector<float> after, bool afterActive)
        : grid_(grid), renderer_(renderer), before_(std::move(before)),
          beforeActive_(beforeActive), after_(std::move(after)),
          afterActive_(afterActive) {}

    void redo() override { apply(after_, afterActive_); }
    void undo() override { apply(before_, beforeActive_); }

private:
    void apply(const std::vector<float>& weights, bool active) {
        grid_.SetSelectionWeights(weights, active);
        renderer_.UpdateSelection(grid_.GetSnapshot()->GetVertices(), active);
    }

    SphericalGrid& grid_;
    GlobeRenderer& renderer_;
    std::vector<float> before_;
    bool beforeActive_;
    std::vector<float> after_;
    bool afterActive_;
};

class TerrainOperationCommand final : public UndoableCommand {
public:
    TerrainOperationCommand(SphericalGrid& grid, GlobeRenderer& renderer,
                            std::vector<float> before, std::vector<float> after,
                            std::vector<std::uint8_t> beforeValidity,
                            std::vector<std::uint8_t> afterValidity)
        : grid_(grid), renderer_(renderer), before_(std::move(before)),
          after_(std::move(after)), beforeValidity_(std::move(beforeValidity)),
          afterValidity_(std::move(afterValidity)),
          layerIdentity_(grid.GetElevationLayer().GetIdentity()) {}

    void redo() override { apply(after_, afterValidity_); }
    void undo() override { apply(before_, beforeValidity_); }

private:
    void apply(const std::vector<float>& elevations,
               const std::vector<std::uint8_t>& validity) {
        const auto found = std::find_if(grid_.GetLayers().begin(), grid_.GetLayers().end(),
            [&](const auto& layer) { return layer->GetIdentity() == layerIdentity_; });
        if (found == grid_.GetLayers().end()) {
            throw std::logic_error("The edited layer no longer exists.");
        }
        grid_.SetElevations(**found, elevations);
        if (!validity.empty()) (*found)->SetValidity(validity);
        renderer_.UpdateLayerElevations(**found, elevations);
    }

    SphericalGrid& grid_;
    GlobeRenderer& renderer_;
    std::vector<float> before_;
    std::vector<float> after_;
    std::vector<std::uint8_t> beforeValidity_;
    std::vector<std::uint8_t> afterValidity_;
    std::shared_ptr<const LayerIdentity> layerIdentity_;
};

}

OperationsService::OperationsService(SphericalGrid& grid, GlobeRenderer& renderer,
                                     UndoStack& history)
    : grid_(grid), renderer_(renderer), history_(history) {}

OperationResult OperationsService::ClearSelection(const SelectionPreparation& prepare,
                                                   std::string_view targetId) {
    validateActiveTarget(grid_, targetId);
    const auto snapshot = grid_.GetSnapshot();
    if (!snapshot->HasSelection()) {
        return {};
    }
    auto before = selectionWeightsOf(*snapshot);
    std::vector<float> after;
    if (prepare) {
        after = prepare(snapshot, before, 0.0, 0.0, 0.0);
    } else {
        after.assign(before.size(), 0.0F);
    }
    history_.Execute(std::make_unique<SelectionOperationCommand>(
        grid_, renderer_, std::move(before), true, std::move(after), false));
    return {true};
}

OperationResult OperationsService::SelectByValue(
    double lower, double upper, double featherPercent,
    const SelectionPreparation& prepare, std::string_view targetId) {
    validateActiveTarget(grid_, targetId);
    const auto snapshot = grid_.GetSnapshot();
    auto after = prepare
        ? prepare(snapshot, selectionWeightsOf(*snapshot),
                  lower, upper, featherPercent)
        : ::SelectByValue(*snapshot, lower, upper, featherPercent);
    const auto& validity = grid_.GetElevationLayer().GetValidity();
    if (validity.size() != after.size()) {
        throw std::invalid_argument("Active-layer validity count must match the grid.");
    }
    for (std::size_t i = 0; i < after.size(); ++i) {
        if (!validity[i]) after[i] = 0.0F;
    }
    auto before = selectionWeightsOf(*snapshot);
    history_.Execute(std::make_unique<SelectionOperationCommand>(
        grid_, renderer_, std::move(before), snapshot->HasSelection(),
        std::move(after), true));
    return {true};
}

OperationResult OperationsService::FillElevation(
    const BrushTool& tool, const BrushSettings& settings, double elapsedSeconds,
    std::string_view targetId) {
    validateActiveTarget(grid_, targetId);
    const auto snapshot = grid_.GetSnapshot();
    auto before = elevationValuesOf(*snapshot);
    auto after = before;
    const auto& active = grid_.GetElevationLayer();
    const auto validity = active.GetValidity();
    std::vector<std::uint8_t> beforeValidity(validity.begin(), validity.end());
    auto afterValidity = beforeValidity;
    auto localSettings = settings;
    localSettings.coverage = BrushCoverage::Selection;
    localSettings.validity = beforeValidity;
    localSettings.writeNoData = true;
    const auto changed = tool.Apply(*snapshot, {0.0, 0.0, 1.0},
                                    after, localSettings, elapsedSeconds);
    for (const auto index : changed) {
        if (index < afterValidity.size()) afterValidity[index] = 1;
    }
    if (before != after || beforeValidity != afterValidity) {
        history_.Execute(std::make_unique<TerrainOperationCommand>(
            grid_, renderer_, std::move(before), std::move(after),
            std::move(beforeValidity), std::move(afterValidity)));
        return {true};
    }
    return {};
}

OperationResult OperationsService::ApplyFillFilter(const FillFilter& filter,
                                                    std::string_view targetId) {
    validateActiveTarget(grid_, targetId);
    const auto snapshot = grid_.GetSnapshot();
    auto before = elevationValuesOf(*snapshot);
    const auto validity = grid_.GetElevationLayer().GetValidity();
    std::vector<std::uint8_t> beforeValidity(validity.begin(), validity.end());
    auto afterValidity = beforeValidity;
    auto input = before;
    for (std::size_t i = 0; i < input.size(); ++i) {
        if (!beforeValidity[i]) input[i] = 0.0F;
    }
    auto after = filter.Apply(*snapshot, input, {});
    for (std::size_t i = 0; i < after.size(); ++i) {
        if (!beforeValidity[i]) {
            if (!snapshot->HasSelection() ||
                snapshot->GetVertices()[i].selectionWeight > 0.0F) {
                afterValidity[i] = 1;
            } else {
                after[i] = before[i];
            }
        }
    }
    if (before != after || beforeValidity != afterValidity) {
        history_.Execute(std::make_unique<TerrainOperationCommand>(
            grid_, renderer_, std::move(before), std::move(after),
            std::move(beforeValidity), std::move(afterValidity)));
        return {true};
    }
    return {};
}
