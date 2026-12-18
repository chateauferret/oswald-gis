#include "OperationsService.hpp"

#include "BrushTool.hpp"
#include "AutomationBudget.hpp"
#include "GlobeRenderer.hpp"
#include "SelectionTool.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <numbers>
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

void validateSelectionArguments(double lower, double upper, double feather) {
    if (!std::isfinite(lower) || !std::isfinite(upper) ||
        lower < -32767.0 || upper > 32767.0 || lower > upper ||
        !std::isfinite(feather) || feather < 0.0 || feather > 100.0) {
        throw std::invalid_argument("Invalid selection bounds or feather percentage.");
    }
}

void validateSelectionResult(std::span<const float> weights, std::size_t count) {
    if (weights.size() != count ||
        std::any_of(weights.begin(), weights.end(), [](float weight) {
            return !std::isfinite(weight) || weight < 0.0F || weight > 1.0F;
        })) {
        throw std::invalid_argument("Prepared selection must contain one finite weight in [0, 1] per site.");
    }
}

void validatePreparedRevision(const SphericalGrid& grid, std::string_view documentId,
                              std::uint64_t revision,
                              std::uint64_t meshRevision) {
    if (grid.GetDocumentId() != documentId || grid.GetDocumentRevision() != revision ||
        grid.GetMeshRevision() != meshRevision) {
        throw std::runtime_error("Document changed while preparing the operation.");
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
          afterActive_(afterActive), documentId_(grid.GetDocumentId()),
          geometryIdentity_(grid.GetSnapshot()->GetGeometryIdentity()) {}

    void redo() override { apply(after_, afterActive_); }
    void undo() override { apply(before_, beforeActive_); }

private:
    void apply(const std::vector<float>& weights, bool active) {
        if (grid_.GetDocumentId() != documentId_ ||
            grid_.GetSnapshot()->GetGeometryIdentity() != geometryIdentity_) {
            throw std::logic_error("The selection command belongs to a different document or mesh.");
        }
        const auto snapshot = grid_.GetSnapshot();
        auto vertices = snapshot->GetVertices();
        validateSelectionResult(weights, vertices.size());
        for (std::size_t i = 0; i < vertices.size(); ++i) {
            vertices[i].selectionWeight = weights[i];
        }
        renderer_.UpdateSelection(vertices, active);
        try {
            grid_.SetSelectionWeights(weights, active);
        } catch (...) {
            const auto failure = std::current_exception();
            try {
                renderer_.UpdateSelection(snapshot->GetVertices(), snapshot->HasSelection());
            } catch (...) {
                std::throw_with_nested(std::runtime_error(
                    "Selection commit failed and the renderer could not be restored."));
            }
            std::rethrow_exception(failure);
        }
    }

    SphericalGrid& grid_;
    GlobeRenderer& renderer_;
    std::vector<float> before_;
    bool beforeActive_;
    std::vector<float> after_;
    bool afterActive_;
    std::string documentId_;
    std::shared_ptr<const void> geometryIdentity_;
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
          layerIdentity_(grid.GetElevationLayer().GetIdentity()),
          documentId_(grid.GetDocumentId()),
          geometryIdentity_(grid.GetSnapshot()->GetGeometryIdentity()) {}

    void redo() override { apply(after_, afterValidity_); }
    void undo() override { apply(before_, beforeValidity_); }

private:
    void apply(const std::vector<float>& elevations,
               const std::vector<std::uint8_t>& validity) {
        if (grid_.GetDocumentId() != documentId_ ||
            grid_.GetSnapshot()->GetGeometryIdentity() != geometryIdentity_) {
            throw std::logic_error("The terrain command belongs to a different document or mesh.");
        }
        const auto found = std::find_if(grid_.GetLayers().begin(), grid_.GetLayers().end(),
            [&](const auto& layer) { return layer->GetIdentity() == layerIdentity_; });
        if (found == grid_.GetLayers().end()) {
            throw std::logic_error("The edited layer no longer exists.");
        }
        auto& layer = **found;
        renderer_.UpdateLayerElevations(layer, elevations);
        try {
            grid_.SetLayerData(layer, elevations, validity);
        } catch (...) {
            const auto failure = std::current_exception();
            try {
                renderer_.UpdateLayerElevations(layer, layer.GetValues());
            } catch (...) {
                std::throw_with_nested(std::runtime_error(
                    "Terrain commit failed and the renderer could not be restored."));
            }
            std::rethrow_exception(failure);
        }
    }

    SphericalGrid& grid_;
    GlobeRenderer& renderer_;
    std::vector<float> before_;
    std::vector<float> after_;
    std::vector<std::uint8_t> beforeValidity_;
    std::vector<std::uint8_t> afterValidity_;
    std::shared_ptr<const LayerIdentity> layerIdentity_;
    std::string documentId_;
    std::shared_ptr<const void> geometryIdentity_;
};

}

OperationsService::OperationsService(SphericalGrid& grid, GlobeRenderer& renderer,
                                     UndoStack& history)
    : grid_(grid), renderer_(renderer), history_(history) {}

std::string OperationsService::DocumentId() const {
    return grid_.GetDocumentId();
}

ProjectDescription OperationsService::DescribeProject() const {
    return {grid_.GetDocumentId(), grid_.GetDocumentRevision(), grid_.GetMeshRevision(),
            grid_.GetSnapshot()->GetOptions().planetRadius, grid_.GetMetadata(),
            grid_.HasActiveLayer()
                ? std::optional<std::string>(grid_.GetActiveLayer().GetIdentity()->value)
                : std::nullopt};
}

std::vector<SphericalGrid::LayerDescription> OperationsService::DescribeLayers() const {
    return grid_.GetLayerDescriptions();
}

std::vector<SphericalGrid::LayerDescription> OperationsService::DescribeLayers(
    std::size_t maxLayers, std::size_t maxTextBytes) const {
    const auto& layers = grid_.GetLayers();
    if (layers.size() > maxLayers) throw std::length_error("Layer description count limit exceeded.");
    std::size_t textBytes = 0;
    for (const auto& layer : layers) {
        for (const auto text : {std::string_view(layer->GetIdentity()->value), layer->GetName(),
                                layer->GetDescription(), layer->GetColorMap(),
                                layer->GetSelectionColorMap()}) {
            if (text.size() > maxTextBytes - textBytes) {
                throw std::length_error("Layer description text limit exceeded.");
            }
            textBytes += text.size();
        }
    }
    return grid_.GetLayerDescriptions();
}

std::size_t OperationsService::SelectionPreparationBytes(std::string_view targetId) const {
    const auto snapshot = grid_.GetSnapshot();
    const auto count = snapshot->GetVertices().size();
    automation::MemoryEstimate estimate;
    estimate.Add(1, history_.InsertionAllocationBytes());
    // Include the retained source and a conservative allowance for the
    // replacement snapshot and transient renderer/model copies at commit.
    estimate.Add(2, snapshot->RetainedBytesUpperBound());
    estimate.Add(count, 4 * sizeof(GridVertex));
    estimate.Add(count, 16 * sizeof(float));
    estimate.Add(count, 4 * sizeof(std::uint8_t));
    estimate.Add(targetId.size(), 2);
    estimate.Add(grid_.GetDocumentId().size(), 2);
    estimate.Add(1, 64 * 1024);
    return estimate.Bytes();
}

AutomationOperationCapture OperationsService::CaptureAutomation(std::string_view targetId) const {
    if (!targetId.empty()) validateActiveTarget(grid_, targetId);
    return {grid_.GetSnapshot(), grid_.HasActiveLayer() ? &grid_.GetElevationLayer() : nullptr,
            grid_.GetDocumentId(), std::string(targetId), grid_.GetDocumentRevision(),
            grid_.GetMeshRevision()};
}

SelectionOperationInput OperationsService::CaptureSelection(automation::MemoryBudget& budget,
                                                             std::string_view targetId) const {
    return CaptureSelection(budget, CaptureAutomation(targetId));
}

SelectionOperationInput OperationsService::CaptureSelection(
    automation::MemoryBudget& budget, AutomationOperationCapture capture) const {
    auto reservation = budget.Reserve(SelectionPreparationBytes(capture.targetId));
    if (!capture.snapshot) throw std::invalid_argument("Selection input has no snapshot.");
    std::vector<std::uint8_t> validity;
    if (capture.activeLayer) {
        const auto mask = capture.activeLayer->GetValidity();
        validity.assign(mask.begin(), mask.end());
        if (validity.size() != capture.snapshot->GetVertices().size()) {
            throw std::invalid_argument("Active-layer validity count must match the grid.");
        }
    }
    return {std::move(reservation), std::move(capture.snapshot), std::move(validity),
            std::move(capture.documentId), std::move(capture.targetId),
            capture.revision, capture.meshRevision};
}

PreparedSelectionOperation OperationsService::PrepareClearSelection(SelectionOperationInput input) {
    if (!input.snapshot) throw std::invalid_argument("Selection input has no snapshot.");
    if (!input.snapshot->HasSelection()) {
        return {std::move(input), {}, {}, false, false, false};
    }
    auto before = selectionWeightsOf(*input.snapshot);
    std::vector<float> after(before.size(), 0.0F);
    return {std::move(input), std::move(before), std::move(after), false, true, true};
}

PreparedSelectionOperation OperationsService::PrepareSelectionByValue(
    SelectionOperationInput input, double lower, double upper, double featherPercent) {
    if (!input.snapshot) throw std::invalid_argument("Selection input has no snapshot.");
    validateSelectionArguments(lower, upper, featherPercent);
    auto after = ::SelectByValue(*input.snapshot, lower, upper, featherPercent);
    if (!input.validity.empty()) {
        if (input.validity.size() != after.size()) {
            throw std::invalid_argument("Active-layer validity count must match the grid.");
        }
        for (std::size_t i = 0; i < after.size(); ++i) {
            if (!input.validity[i]) after[i] = 0.0F;
        }
    }
    auto before = selectionWeightsOf(*input.snapshot);
    const bool changed = !input.snapshot->HasSelection() || before != after;
    return {std::move(input), std::move(before), std::move(after), true, changed, true};
}

PreparedSelectionOperation OperationsService::PrepareSelectionByRadius(
    SelectionOperationInput input, double longitudeDeg, double latitudeDeg,
    double radiusKm, double falloffPercent) {
    if (!input.snapshot) throw std::invalid_argument("Selection input has no snapshot.");
    if (!std::isfinite(longitudeDeg) || longitudeDeg < -180 || longitudeDeg > 180 ||
        !std::isfinite(latitudeDeg) || latitudeDeg < -90 || latitudeDeg > 90) {
        throw std::invalid_argument("Selection longitude or latitude is invalid.");
    }
    const double longitude = longitudeDeg * std::numbers::pi / 180.0;
    const double latitude = latitudeDeg * std::numbers::pi / 180.0;
    const double radial = std::cos(latitude);
    const glm::dvec3 center(radial * std::cos(longitude), radial * std::sin(longitude),
                            std::sin(latitude));
    auto before = selectionWeightsOf(*input.snapshot);
    std::vector<float> after(before.size(), 0.0F);
    RadiusSelectionTool tool;
    tool.Apply(*input.snapshot, center, after,
               {BrushDistanceUnit::Kilometres, radiusKm, falloffPercent});
    const bool changed = !input.snapshot->HasSelection() || before != after;
    return {std::move(input), std::move(before), std::move(after), true, changed, true};
}

std::size_t OperationsService::SelectionHistoryBytes(const PreparedSelectionOperation& prepared) {
    if (!prepared.input.snapshot) throw std::invalid_argument("Selection input has no snapshot.");
    automation::MemoryEstimate estimate;
    estimate.Add(1, sizeof(SelectionOperationCommand));
    estimate.Add(1, UndoStack::EntryBytes());
    estimate.Add(prepared.before.capacity(), sizeof(float));
    estimate.Add(prepared.after.capacity(), sizeof(float));
    estimate.Add(1, prepared.input.snapshot->GeometryRetainedBytesUpperBound());
    estimate.Add(prepared.input.documentId.size(), 1);
    estimate.Add(1, 1024);
    return estimate.Bytes();
}

OperationResult OperationsService::CommitSelection(PreparedSelectionOperation prepared,
                                                    std::size_t historyLimit) {
    const auto& input = prepared.input;
    if (!input.snapshot) throw std::invalid_argument("Selection input has no snapshot.");
    validatePreparedRevision(grid_, input.documentId, input.revision, input.meshRevision);
    if (!input.targetId.empty()) validateActiveTarget(grid_, input.targetId);
    if (!prepared.recordHistory) return {prepared.changed};
    const auto count = input.snapshot->GetVertices().size();
    validateSelectionResult(prepared.before, count);
    validateSelectionResult(prepared.after, count);
    const auto retainedBytes = SelectionHistoryBytes(prepared);
    history_.ExecuteAutomation(std::make_unique<SelectionOperationCommand>(
        grid_, renderer_, std::move(prepared.before), input.snapshot->HasSelection(),
        std::move(prepared.after), prepared.afterActive), retainedBytes, historyLimit);
    return {prepared.changed};
}

void OperationsService::CheckHistoryBudget(std::size_t bytes, std::size_t limit) const {
    history_.CheckAutomationBudget(bytes, limit);
}

std::size_t OperationsService::HistoryBytesUpperBound(bool terrain) const {
    const auto snapshot = grid_.GetSnapshot();
    automation::MemoryEstimate estimate;
    estimate.Add(1, terrain ? sizeof(TerrainOperationCommand) : sizeof(SelectionOperationCommand));
    estimate.Add(1, UndoStack::EntryBytes());
    estimate.Add(snapshot->GetVertices().size(), 2 * sizeof(float) + (terrain ? 2 : 0));
    estimate.Add(1, snapshot->GeometryRetainedBytesUpperBound());
    estimate.Add(grid_.GetDocumentId().size(), 1);
    estimate.Add(1, 1024);
    return estimate.Bytes();
}

std::size_t OperationsService::TerrainPreparationBytes(std::string_view targetId) const {
    const auto snapshot = grid_.GetSnapshot();
    const auto count = snapshot->GetVertices().size();
    automation::MemoryEstimate estimate;
    estimate.Add(1, history_.InsertionAllocationBytes());
    estimate.Add(2, snapshot->RetainedBytesUpperBound());
    estimate.Add(count, 4 * sizeof(GridVertex));
    estimate.Add(count, 16 * sizeof(float));
    estimate.Add(count, 4 * sizeof(std::uint8_t));
    estimate.Add(count, sizeof(std::pair<std::size_t, double>));
    estimate.Add(count, sizeof(NoiseSample));
    estimate.Add(count, sizeof(std::optional<double>));
    estimate.Add(count, sizeof(std::pair<std::size_t, float>));
    estimate.Add(count, sizeof(std::size_t));
    estimate.Add(targetId.size(), 2);
    estimate.Add(grid_.GetDocumentId().size(), 2);
    estimate.Add(1, 64 * 1024);
    return estimate.Bytes();
}

TerrainOperationInput OperationsService::CaptureTerrain(automation::MemoryBudget& budget,
                                                         std::string_view targetId) const {
    return CaptureTerrain(budget, CaptureAutomation(targetId));
}

TerrainOperationInput OperationsService::CaptureTerrain(
    automation::MemoryBudget& budget, AutomationOperationCapture capture) const {
    if (capture.targetId.empty()) throw std::invalid_argument("Terrain target must be explicit.");
    auto reservation = budget.Reserve(TerrainPreparationBytes(capture.targetId));
    if (!capture.snapshot) throw std::invalid_argument("Terrain input has no snapshot.");
    if (!capture.activeLayer) throw std::invalid_argument("Terrain target requires an active layer.");
    const auto mask = capture.activeLayer->GetValidity();
    if (mask.size() != capture.snapshot->GetVertices().size()) {
        throw std::invalid_argument("Active-layer validity count must match the grid.");
    }
    return {std::move(reservation), std::move(capture.snapshot),
            std::vector<std::uint8_t>(mask.begin(), mask.end()),
            std::move(capture.documentId), std::move(capture.targetId),
            capture.revision, capture.meshRevision};
}

PreparedTerrainOperation OperationsService::PrepareTerrainBrush(
    TerrainOperationInput input, const BrushTool& tool, const BrushSettings& settings) {
    if (!input.snapshot || input.validity.size() != input.snapshot->GetVertices().size()) {
        throw std::invalid_argument("Invalid terrain input.");
    }
    auto before = elevationValuesOf(*input.snapshot);
    auto after = before;
    auto afterValidity = input.validity;
    auto localSettings = settings;
    localSettings.coverage = BrushCoverage::Selection;
    localSettings.validity = input.validity;
    localSettings.writeNoData = true;
    const auto changedIndices = tool.Apply(*input.snapshot, {0.0, 0.0, 1.0}, after,
                                           localSettings, 1.0);
    for (const auto index : changedIndices) {
        if (index >= afterValidity.size()) {
            throw std::invalid_argument("Brush returned an invalid changed site index.");
        }
        afterValidity[index] = 1;
    }
    const bool changed = before != after || input.validity != afterValidity;
    return {std::move(input), std::move(before), std::move(after),
            std::move(afterValidity), changed};
}

PreparedTerrainOperation OperationsService::PrepareTerrainFill(
    TerrainOperationInput input, const FillFilter& filter) {
    if (!input.snapshot || input.validity.size() != input.snapshot->GetVertices().size()) {
        throw std::invalid_argument("Invalid terrain input.");
    }
    auto before = elevationValuesOf(*input.snapshot);
    auto filterInput = before;
    auto afterValidity = input.validity;
    for (std::size_t i = 0; i < filterInput.size(); ++i) {
        if (!input.validity[i]) filterInput[i] = 0.0F;
    }
    auto after = filter.Apply(*input.snapshot, filterInput, {});
    if (after.size() != before.size()) {
        throw std::invalid_argument("Prepared fill count must match the grid.");
    }
    for (std::size_t i = 0; i < after.size(); ++i) {
        if (!input.validity[i]) {
            if (!input.snapshot->HasSelection() ||
                input.snapshot->GetVertices()[i].selectionWeight > 0.0F) {
                afterValidity[i] = 1;
            } else {
                after[i] = before[i];
            }
        }
    }
    const bool changed = before != after || input.validity != afterValidity;
    return {std::move(input), std::move(before), std::move(after),
            std::move(afterValidity), changed};
}

std::size_t OperationsService::TerrainHistoryBytes(const PreparedTerrainOperation& prepared) {
    if (!prepared.input.snapshot) throw std::invalid_argument("Terrain input has no snapshot.");
    automation::MemoryEstimate estimate;
    estimate.Add(1, sizeof(TerrainOperationCommand));
    estimate.Add(1, UndoStack::EntryBytes());
    estimate.Add(prepared.before.capacity(), sizeof(float));
    estimate.Add(prepared.after.capacity(), sizeof(float));
    estimate.Add(prepared.input.validity.capacity(), sizeof(std::uint8_t));
    estimate.Add(prepared.afterValidity.capacity(), sizeof(std::uint8_t));
    estimate.Add(1, prepared.input.snapshot->GeometryRetainedBytesUpperBound());
    estimate.Add(prepared.input.documentId.size(), 1);
    estimate.Add(1, 1024);
    return estimate.Bytes();
}

OperationResult OperationsService::CommitTerrain(PreparedTerrainOperation prepared,
                                                  std::size_t historyLimit) {
    const auto& input = prepared.input;
    if (!input.snapshot || input.targetId.empty()) throw std::invalid_argument("Invalid terrain input.");
    validatePreparedRevision(grid_, input.documentId, input.revision, input.meshRevision);
    validateActiveTarget(grid_, input.targetId);
    const auto count = input.snapshot->GetVertices().size();
    if (prepared.before.size() != count || prepared.after.size() != count ||
        input.validity.size() != count || prepared.afterValidity.size() != count ||
        std::any_of(prepared.after.begin(), prepared.after.end(), [](float value) {
            return !std::isfinite(value) || value < -32767.0F || value > 32767.0F;
        }) ||
        std::any_of(prepared.afterValidity.begin(), prepared.afterValidity.end(),
                    [](std::uint8_t value) { return value > 1; })) {
        throw std::invalid_argument("Invalid prepared terrain result.");
    }
    const bool changed = prepared.before != prepared.after || input.validity != prepared.afterValidity;
    if (changed != prepared.changed) throw std::invalid_argument("Inconsistent terrain result.");
    if (!changed) return {};
    const auto retainedBytes = TerrainHistoryBytes(prepared);
    history_.ExecuteAutomation(std::make_unique<TerrainOperationCommand>(
        grid_, renderer_, std::move(prepared.before), std::move(prepared.after),
        std::move(prepared.input.validity), std::move(prepared.afterValidity)),
        retainedBytes, historyLimit);
    return {true};
}

OperationResult OperationsService::ClearSelection(const SelectionPreparation& prepare,
                                                   std::string_view targetId) {
    if (!targetId.empty()) validateActiveTarget(grid_, targetId);
    const auto snapshot = grid_.GetSnapshot();
    if (!snapshot->HasSelection()) {
        return {};
    }
    auto before = selectionWeightsOf(*snapshot);
    const auto documentId = grid_.GetDocumentId();
    const auto revision = grid_.GetDocumentRevision();
    const auto meshRevision = grid_.GetMeshRevision();
    std::vector<float> after;
    if (prepare) {
        after = prepare(snapshot, before, 0.0, 0.0, 0.0);
    } else {
        after.assign(before.size(), 0.0F);
    }
    validateSelectionResult(after, before.size());
    if (std::any_of(after.begin(), after.end(), [](float weight) { return weight != 0.0F; })) {
        throw std::invalid_argument("Prepared clear selection must contain only zero weights.");
    }
    validatePreparedRevision(grid_, documentId, revision, meshRevision);
    history_.Execute(std::make_unique<SelectionOperationCommand>(
        grid_, renderer_, std::move(before), true, std::move(after), false));
    return {true};
}

OperationResult OperationsService::SelectByValue(
    double lower, double upper, double featherPercent,
    const SelectionPreparation& prepare, std::string_view targetId) {
    if (!targetId.empty()) validateActiveTarget(grid_, targetId);
    validateSelectionArguments(lower, upper, featherPercent);
    const auto snapshot = grid_.GetSnapshot();
    const auto documentId = grid_.GetDocumentId();
    const auto revision = grid_.GetDocumentRevision();
    const auto meshRevision = grid_.GetMeshRevision();
    auto after = prepare
        ? prepare(snapshot, selectionWeightsOf(*snapshot),
                  lower, upper, featherPercent)
        : ::SelectByValue(*snapshot, lower, upper, featherPercent);
    validateSelectionResult(after, snapshot->GetVertices().size());
    validatePreparedRevision(grid_, documentId, revision, meshRevision);
    if (grid_.HasActiveLayer()) {
        const auto validity = grid_.GetElevationLayer().GetValidity();
        if (validity.size() != after.size()) {
            throw std::invalid_argument("Active-layer validity count must match the grid.");
        }
        for (std::size_t i = 0; i < after.size(); ++i) {
            if (!validity[i]) after[i] = 0.0F;
        }
    }
    auto before = selectionWeightsOf(*snapshot);
    const bool changed = !snapshot->HasSelection() || before != after;
    history_.Execute(std::make_unique<SelectionOperationCommand>(
        grid_, renderer_, std::move(before), snapshot->HasSelection(),
        std::move(after), true));
    return {changed};
}

OperationResult OperationsService::FillElevation(
    const BrushTool& tool, const BrushSettings& settings, double elapsedSeconds,
    std::string_view targetId) {
    validateActiveTarget(grid_, targetId);
    const auto snapshot = grid_.GetSnapshot();
    const auto documentId = grid_.GetDocumentId();
    const auto revision = grid_.GetDocumentRevision();
    const auto meshRevision = grid_.GetMeshRevision();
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
    validatePreparedRevision(grid_, documentId, revision, meshRevision);
    for (const auto index : changed) {
        if (index >= afterValidity.size()) {
            throw std::invalid_argument("Brush returned an invalid changed site index.");
        }
        afterValidity[index] = 1;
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
                                                    std::string_view targetId,
                                                    const FillPreparation& prepare) {
    validateActiveTarget(grid_, targetId);
    const auto snapshot = grid_.GetSnapshot();
    const auto documentId = grid_.GetDocumentId();
    const auto revision = grid_.GetDocumentRevision();
    const auto meshRevision = grid_.GetMeshRevision();
    auto before = elevationValuesOf(*snapshot);
    const auto validity = grid_.GetElevationLayer().GetValidity();
    std::vector<std::uint8_t> beforeValidity(validity.begin(), validity.end());
    auto afterValidity = beforeValidity;
    auto input = before;
    for (std::size_t i = 0; i < input.size(); ++i) {
        if (!beforeValidity[i]) input[i] = 0.0F;
    }
    auto after = prepare ? prepare(filter, snapshot, input)
                         : filter.Apply(*snapshot, input, {});
    validatePreparedRevision(grid_, documentId, revision, meshRevision);
    if (after.size() != before.size() ||
        std::any_of(after.begin(), after.end(), [](float value) {
            return !std::isfinite(value) || value < -32767.0F || value > 32767.0F;
        })) {
        throw std::invalid_argument("Prepared fill must contain one finite in-range value per site.");
    }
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

std::pair<bool, float> OperationsService::DescribeSelection() const {
    const auto snapshot = grid_.GetSnapshot();
    if (!snapshot->HasSelection()) return {false, 0.0F};
    double sum = 0.0;
    std::size_t count = 0;
    for (const auto& vertex : snapshot->GetVertices()) {
        if (!std::isfinite(vertex.selectionWeight)) {
            throw std::runtime_error("Invalid selection weight.");
        }
        sum += std::clamp(static_cast<double>(vertex.selectionWeight), 0.0, 1.0);
        ++count;
    }
    const float coverage = count == 0 ? 0.0F
                                      : static_cast<float>(sum / static_cast<double>(count));
    return {true, coverage};
}
