#pragma once

#include "Filter.hpp"
#include "SphericalGrid.hpp"
#include "UndoStack.hpp"

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

class GlobeRenderer;
class BrushTool;
struct BrushSettings;

struct OperationResult {
    bool changed = false;
};

// Native application operations shared by UI and automation.
// The service owns validation, preparation, history, and model/renderer commit.
// GPU preparation is optional; default implementations use the CPU native path.
class OperationsService {
public:
    using SelectionPreparation = std::function<std::vector<float>(
        std::shared_ptr<const SphericalGridSnapshot>, std::vector<float>,
        double, double, double)>;

    OperationsService(SphericalGrid& grid, GlobeRenderer& renderer, UndoStack& history);

    OperationResult ClearSelection(const SelectionPreparation& prepare = {},
                                   std::string_view targetId = {});
    OperationResult SelectByValue(double lower, double upper, double featherPercent,
                                  const SelectionPreparation& prepare = {},
                                  std::string_view targetId = {});
    OperationResult FillElevation(const BrushTool& tool, const BrushSettings& settings,
                                  double elapsedSeconds = 1.0,
                                  std::string_view targetId = {});
    OperationResult ApplyFillFilter(const FillFilter& filter,
                                    std::string_view targetId = {});

private:
    SphericalGrid& grid_;
    GlobeRenderer& renderer_;
    UndoStack& history_;
};
