#pragma once

#include "AutomationBudget.hpp"
#include "Filter.hpp"
#include "SphericalGrid.hpp"
#include "UndoStack.hpp"

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

class GlobeRenderer;
class BrushTool;
struct BrushSettings;

struct OperationResult {
    bool changed = false;
};

struct ProjectDescription {
    std::string documentId;
    std::uint64_t revision;
    std::uint64_t meshRevision;
    double radiusKilometres;
    ProjectMetadata metadata;
    std::optional<std::string> activeLayerId;
};

struct SelectionOperationInput {
    // Declared first so the reservation outlives all captured buffers.
    automation::MemoryBudget::Reservation reservation;
    std::shared_ptr<const SphericalGridSnapshot> snapshot;
    std::vector<std::uint8_t> validity;
    std::string documentId;
    std::string targetId;
    std::uint64_t revision;
    std::uint64_t meshRevision;
};

struct PreparedSelectionOperation {
    SelectionOperationInput input;
    std::vector<float> before;
    std::vector<float> after;
    bool afterActive;
    bool changed;
    bool recordHistory;
};

struct AutomationOperationCapture {
    std::shared_ptr<const SphericalGridSnapshot> snapshot;
    const ElevationLayer* activeLayer = nullptr;
    std::string documentId;
    std::string targetId;
    std::uint64_t revision = 0;
    std::uint64_t meshRevision = 0;
};

struct TerrainOperationInput {
    automation::MemoryBudget::Reservation reservation;
    std::shared_ptr<const SphericalGridSnapshot> snapshot;
    std::vector<std::uint8_t> validity;
    std::string documentId;
    std::string targetId;
    std::uint64_t revision;
    std::uint64_t meshRevision;
};

struct PreparedTerrainOperation {
    TerrainOperationInput input;
    std::vector<float> before;
    std::vector<float> after;
    std::vector<std::uint8_t> afterValidity;
    bool changed;
};

// Native application operations shared by UI and automation.
// The service owns validation, preparation, history, and model/renderer commit.
// GPU preparation is optional; default implementations use the CPU native path.
class OperationsService {
public:
    using SelectionPreparation = std::function<std::vector<float>(
        std::shared_ptr<const SphericalGridSnapshot>, std::vector<float>,
        double, double, double)>;
    using FillPreparation = std::function<std::vector<float>(
        const FillFilter&, std::shared_ptr<const SphericalGridSnapshot>,
        std::span<const float>)>;

    OperationsService(SphericalGrid& grid, GlobeRenderer& renderer, UndoStack& history);

    std::string DocumentId() const;
    ProjectDescription DescribeProject() const;
    std::vector<SphericalGrid::LayerDescription> DescribeLayers() const;
    std::vector<SphericalGrid::LayerDescription> DescribeLayers(
        std::size_t maxLayers, std::size_t maxTextBytes) const;
    std::pair<bool, float> DescribeSelection() const;
    // Capture and commit on the model thread; preparation uses only the captured input.
    std::size_t SelectionPreparationBytes(std::string_view targetId = {}) const;
    AutomationOperationCapture CaptureAutomation(std::string_view targetId = {}) const;
    SelectionOperationInput CaptureSelection(automation::MemoryBudget& budget,
                                              std::string_view targetId = {}) const;
    SelectionOperationInput CaptureSelection(automation::MemoryBudget& budget,
                                              AutomationOperationCapture capture) const;
    static PreparedSelectionOperation PrepareClearSelection(SelectionOperationInput input);
    static PreparedSelectionOperation PrepareSelectionByValue(
        SelectionOperationInput input, double lower, double upper, double featherPercent);
    static PreparedSelectionOperation PrepareSelectionByRadius(
        SelectionOperationInput input, double longitudeDeg, double latitudeDeg,
        double radiusKm, double falloffPercent);
    static std::size_t SelectionHistoryBytes(const PreparedSelectionOperation& prepared);
    OperationResult CommitSelection(PreparedSelectionOperation prepared, std::size_t historyLimit);
    std::size_t TerrainPreparationBytes(std::string_view targetId) const;
    TerrainOperationInput CaptureTerrain(automation::MemoryBudget& budget,
                                         std::string_view targetId) const;
    TerrainOperationInput CaptureTerrain(automation::MemoryBudget& budget,
                                         AutomationOperationCapture capture) const;
    // The caller must exclusively own the brush for preparation and account for
    // any tool-specific allocations beyond the standard brush buffers.
    static PreparedTerrainOperation PrepareTerrainBrush(
        TerrainOperationInput input, const BrushTool& tool, const BrushSettings& settings);
    static PreparedTerrainOperation PrepareTerrainFill(
        TerrainOperationInput input, const FillFilter& filter);
    static std::size_t TerrainHistoryBytes(const PreparedTerrainOperation& prepared);
    OperationResult CommitTerrain(PreparedTerrainOperation prepared, std::size_t historyLimit);
    void CheckHistoryBudget(std::size_t bytes, std::size_t limit) const;
    std::size_t HistoryBytesUpperBound(bool terrain) const;
    OperationResult ClearSelection(const SelectionPreparation& prepare = {},
                                   std::string_view targetId = {});
    OperationResult SelectByValue(double lower, double upper, double featherPercent,
                                  const SelectionPreparation& prepare = {},
                                  std::string_view targetId = {});
    OperationResult FillElevation(const BrushTool& tool, const BrushSettings& settings,
                                  double elapsedSeconds = 1.0,
                                  std::string_view targetId = {});
    OperationResult ApplyFillFilter(const FillFilter& filter,
                                    std::string_view targetId = {},
                                    const FillPreparation& prepare = {});

private:
    SphericalGrid& grid_;
    GlobeRenderer& renderer_;
    UndoStack& history_;
};
