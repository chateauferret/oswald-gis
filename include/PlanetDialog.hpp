#pragma once

#include "SphericalGrid.hpp"

#include <filesystem>
#include <functional>
#include <optional>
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
    void OpenNewProject(const GridOptions& options);

    bool Render(SphericalGrid& grid, GlobeRenderer& renderer, UndoStack& history,
                const std::filesystem::path& colorMapDirectory,
                std::function<bool(const PlanetApplyRequest&)> apply);
    std::optional<PlanetApplyRequest> RenderNewProject(
        const std::filesystem::path& colorMapDirectory, bool& cancelled);

    bool IsOpen() const { return open_; }
    const std::string& GetDensityColorMapName() const { return densityColorMapName_; }

private:
    bool RenderDialog(SphericalGrid* grid, UndoStack* history,
                      const std::filesystem::path& colorMapDirectory,
                      std::function<bool(const PlanetApplyRequest&)> apply,
                      bool& cancelled);
    bool open_ = false;
    GridOptions initialOptions_;
    std::optional<PlanetApplyRequest> newProjectResult_;
    ProjectMetadata pendingMetadata_;
    double pendingPlanetRadius_ = 6371.0;
    int pendingPointCount_ = 100'000;
    int pendingRelaxationIterations_ = 0;
    std::string densityColorMapName_ = "density.map";
    std::string error_;
    double pendingSemiMajorAxisKm_ = 149597870.7;
    double pendingSemiMajorAxisValue_ = 1.0;
    int pendingSemiMajorAxisUnit_ = 0;
    double pendingEccentricityRatio_ = 1.016710;
    double pendingObliquityDegrees_ = 23.4392811;
};
