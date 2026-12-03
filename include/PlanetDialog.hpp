#pragma once

#include "SphericalGrid.hpp"

#include <filesystem>
#include <functional>
#include <string>

class GlobeRenderer;
class UndoStack;

struct PlanetApplyRequest {
    GridOptions options;
    ProjectMetadata metadata;
    std::string densityColorMap;
};

class PlanetDialog {
public:
    void Open(const SphericalGrid& grid);

    bool Render(SphericalGrid& grid, GlobeRenderer& renderer, UndoStack& history,
                const std::filesystem::path& colorMapDirectory,
                std::function<bool(const PlanetApplyRequest&)> apply);

    bool IsOpen() const { return open_; }
    const std::string& GetDensityColorMapName() const { return densityColorMapName_; }

private:
    bool open_ = false;
    ProjectMetadata pendingMetadata_;
    double pendingPlanetRadius_ = 6371.0;
    int pendingPointCount_ = 100'000;
    int pendingRelaxationIterations_ = 0;
    std::string densityColorMapName_ = "density.map";
    std::string error_;
};
