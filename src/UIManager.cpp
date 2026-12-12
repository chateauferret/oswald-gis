#include "UIManager.hpp"
#include "PlanetDialog.hpp"
#include "LatencyProfile.hpp"
#include "ProjectFile.hpp"

#include <imgui.h>
#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <cmath>
#include <exception>
#include <filesystem>
#include <memory>
#include <limits>
#include <numbers>
#include <numeric>
#include <random>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <vector>

namespace {

void warnBeforeClearingHistory(bool regenerating, const UndoStack& history) {
    if (regenerating && history.Size() != 0) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0F, 0.72F, 0.32F, 1.0F));
        ImGui::TextWrapped("Warning: Regenerating the grid will clear all undo and redo history.");
        ImGui::PopStyleColor();
    }
}

float clipUiValue(float value, float minimum, float maximum, float fallback) {
    if (!std::isfinite(value)) {
        value = fallback;
    }
    return std::clamp(value, minimum, maximum);
}

void showRangeTooltip(float minimum, float maximum) {
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Valid range: %.2f to %.2f", minimum, maximum);
    }
}

void showRangeTooltip(int minimum, int maximum) {
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Valid range: %d to %d", minimum, maximum);
    }
}

double adjustedBrushNumber(double value, double minimum, double maximum, double delta,
                           bool logarithmic) {
    if (delta == 0.0) return value;
    if (logarithmic) {
        const double lower = std::log(minimum);
        const double upper = std::log(maximum);
        const double position = std::clamp(std::log(value) + delta * (upper - lower) * 0.01,
                                           lower, upper);
        if (position <= lower) return minimum;
        if (position >= upper) return maximum;
        return std::exp(position);
    }
    return std::clamp(value + delta * (maximum * 0.01 - minimum * 0.01), minimum, maximum);
}

glm::mat4 brushMvp(const ImVec2& displaySize, const glm::mat4& modelMatrix, float zoom,
                   ViewProjection viewProjection) {
    const float aspect = displaySize.x > 0.0F && displaySize.y > 0.0F
                             ? displaySize.x / displaySize.y : 1.0F;
    const float horizontal = viewProjection == ViewProjection::Equirectangular
        ? std::max(glm::pi<float>(), glm::pi<float>() * aspect / 2.0F) / zoom
        : 1.15F * std::max(aspect, 1.0F) / zoom;
    const float vertical = viewProjection == ViewProjection::Equirectangular
        ? horizontal / aspect
        : 1.15F * std::max(1.0F / aspect, 1.0F) / zoom;
    const auto projection = glm::ortho(-horizontal, horizontal, -vertical, vertical, 0.1F, 10.0F);
    if (viewProjection == ViewProjection::Equirectangular) {
        return projection * modelMatrix;
    }
    const auto view = glm::lookAt(glm::vec3(0.0F, -3.0F, 0.0F), glm::vec3(0.0F),
                                  glm::vec3(0.0F, 0.0F, 1.0F));
    return projection * view * modelMatrix;
}

bool isInsideViewport(const ImVec2& mouse, const ImVec2& displaySize) {
    return displaySize.x > 0.0F && displaySize.y > 0.0F &&
           mouse.x >= 0.0F && mouse.y >= 0.0F &&
           mouse.x < displaySize.x && mouse.y < displaySize.y;
}

std::optional<glm::dvec3> pickSphere(const ImVec2& mouse, const ImVec2& displaySize,
                                    const glm::mat4& mvp) {
    if (!isInsideViewport(mouse, displaySize)) {
        return std::nullopt;
    }
    const float ndcX = 2.0F * mouse.x / displaySize.x - 1.0F;
    const float ndcY = 1.0F - 2.0F * mouse.y / displaySize.y;
    const auto inverse = glm::inverse(mvp);
    glm::vec4 nearPoint = inverse * glm::vec4(ndcX, ndcY, -1.0F, 1.0F);
    glm::vec4 farPoint = inverse * glm::vec4(ndcX, ndcY, 1.0F, 1.0F);
    if (nearPoint.w == 0.0F || farPoint.w == 0.0F) {
        return std::nullopt;
    }
    nearPoint /= nearPoint.w;
    farPoint /= farPoint.w;
    const glm::dvec3 origin(nearPoint);
    const glm::dvec3 direction = glm::dvec3(farPoint) - origin;
    const double a = glm::dot(direction, direction);
    const double b = glm::dot(origin, direction);
    const double c = glm::dot(origin, origin) - 1.0;
    const double discriminant = b * b - a * c;
    if (a <= 0.0 || discriminant < 0.0) {
        return std::nullopt;
    }
    const double root = std::sqrt(discriminant);
    double t = (-b - root) / a;
    if (t < 0.0 || t > 1.0) {
        t = (-b + root) / a;
    }
    if (t < 0.0 || t > 1.0) {
        return std::nullopt;
    }
    return glm::normalize(origin + t * direction);
}

std::optional<glm::dvec3> pickView(const ImVec2& mouse, const ImVec2& displaySize,
                                  const glm::mat4& mvp, ViewProjection projection) {
    if (projection == ViewProjection::Orthographic) {
        return pickSphere(mouse, displaySize, mvp);
    }
    if (!isInsideViewport(mouse, displaySize)) {
        return std::nullopt;
    }
    const float ndcX = 2.0F * mouse.x / displaySize.x - 1.0F;
    const float ndcY = 1.0F - 2.0F * mouse.y / displaySize.y;
    glm::vec4 point = glm::inverse(mvp) * glm::vec4(ndcX, ndcY, 0.0F, 1.0F);
    if (std::abs(point.w) <= std::numeric_limits<float>::epsilon()) {
        return std::nullopt;
    }
    point /= point.w;
    const double longitude = std::remainder(static_cast<double>(point.x), 2.0 * std::numbers::pi);
    const double latitude = static_cast<double>(point.y);
    if (latitude < -std::numbers::pi / 2.0 || latitude > std::numbers::pi / 2.0) {
        return std::nullopt;
    }
    const double radius = std::cos(latitude);
    return glm::dvec3(radius * std::sin(longitude), -radius * std::cos(longitude),
                      std::sin(latitude));
}

bool projectPoint(glm::dvec3 point, const glm::mat4& modelMatrix, const glm::mat4& mvp,
                  const ImVec2& displaySize, ImVec2& screenPoint, bool& visible,
                  ViewProjection projection, double mapCenterLongitude) {
    glm::vec3 position(point);
    if (projection == ViewProjection::Equirectangular) {
        double longitude = std::atan2(point.x, -point.y);
        longitude += 2.0 * std::numbers::pi *
                     std::round((mapCenterLongitude - longitude) / (2.0 * std::numbers::pi));
        position = glm::vec3(static_cast<float>(longitude),
                             static_cast<float>(std::asin(std::clamp(point.z, -1.0, 1.0))), 0.0F);
    }
    const glm::vec4 clip = mvp * glm::vec4(position, 1.0F);
    if (clip.w <= 0.0F) {
        return false;
    }
    if (projection == ViewProjection::Equirectangular) {
        visible = true;
    } else {
        const glm::vec3 worldNormal = glm::normalize(glm::vec3(modelMatrix *
                                                    glm::vec4(glm::vec3(point), 0.0F)));
        const glm::vec3 worldPoint = glm::vec3(modelMatrix * glm::vec4(glm::vec3(point), 1.0F));
        visible = glm::dot(worldNormal, glm::vec3(0.0F, -3.0F, 0.0F) - worldPoint) > 0.0F;
    }
    const glm::vec3 ndc = glm::vec3(clip) / clip.w;
    screenPoint = ImVec2((ndc.x + 1.0F) * 0.5F * displaySize.x,
                         (1.0F - ndc.y) * 0.5F * displaySize.y);
    return true;
}

void drawBrushRing(glm::dvec3 center, double radius, double planetRadius,
                   const glm::mat4& modelMatrix, const glm::mat4& mvp,
                   const ImVec2& displaySize, ImU32 color, ViewProjection projection,
                   double mapCenterLongitude) {
    const double angle = std::min(radius / planetRadius, std::numbers::pi);
    const glm::dvec3 reference = std::abs(center.z) < 0.8 ? glm::dvec3(0.0, 0.0, 1.0)
                                                            : glm::dvec3(0.0, 1.0, 0.0);
    const glm::dvec3 tangent = glm::normalize(glm::cross(reference, center));
    const glm::dvec3 bitangent = glm::normalize(glm::cross(center, tangent));
    constexpr int segments = 128;
    std::array<ImVec2, segments + 1> points{};
    std::array<bool, segments + 1> onVisibleHemisphere{};
    std::array<bool, segments + 1> projected{};
    for (int i = 0; i <= segments; ++i) {
        const double theta = 2.0 * std::numbers::pi * i / segments;
        const auto direction = std::cos(theta) * tangent + std::sin(theta) * bitangent;
        const glm::dvec3 point = std::cos(angle) * center + std::sin(angle) * direction;
        projected[static_cast<std::size_t>(i)] = projectPoint(
            point, modelMatrix, mvp, displaySize, points[static_cast<std::size_t>(i)],
            onVisibleHemisphere[static_cast<std::size_t>(i)], projection, mapCenterLongitude);
    }
    auto* drawList = ImGui::GetForegroundDrawList();
    for (int i = 0; i < segments; ++i) {
        const auto index = static_cast<std::size_t>(i);
        if (projected[index] && projected[index + 1] && onVisibleHemisphere[index] &&
            onVisibleHemisphere[index + 1]) {
            drawList->AddLine(points[index], points[index + 1], color, 1.5F);
        }
    }
}

std::optional<glm::dvec3> inspectHoverPoint(const ImVec2& mouse,
                                          const ImVec2& displaySize,
                                          const glm::mat4& modelMatrix,
                                          float zoom, ViewProjection projection) {
    const auto mvp = brushMvp(displaySize, modelMatrix, zoom, projection);
    return pickView(mouse, displaySize, mvp, projection);
}

} // namespace

class RasterImportCommand final : public UndoableCommand {
public:
    RasterImportCommand(UIManager& ui, SphericalGrid& grid, GlobeRenderer& renderer,
                        std::vector<float> previousElevations,
                        std::vector<float> importedElevations,
                        std::vector<std::uint8_t> previousValidity,
                        std::vector<std::uint8_t> importedValidity,
                        std::shared_ptr<const ElevationRaster> previousRaster,
                        std::filesystem::path previousPath,
                        std::shared_ptr<const ElevationRaster> importedRaster,
                        std::filesystem::path importedPath)
        : ui_(ui), grid_(grid), renderer_(renderer),
          previousElevations_(std::move(previousElevations)),
          importedElevations_(std::move(importedElevations)),
          previousValidity_(std::move(previousValidity)),
          importedValidity_(std::move(importedValidity)),
          previousRaster_(std::move(previousRaster)), previousPath_(std::move(previousPath)),
          importedRaster_(std::move(importedRaster)), importedPath_(std::move(importedPath)) {}

    void redo() override { Apply(importedElevations_, importedValidity_, importedRaster_, importedPath_); }
    void undo() override { Apply(previousElevations_, previousValidity_, previousRaster_, previousPath_); }

private:
    void Apply(const std::vector<float>& elevations,
               const std::vector<std::uint8_t>& validity,
               const std::shared_ptr<const ElevationRaster>& raster,
               const std::filesystem::path& path) {
        grid_.SetElevations(elevations);
        grid_.GetElevationLayer().SetValidity(validity);
        renderer_.UpdateLayerElevations(grid_.GetElevationLayer(), elevations);
        ui_.raster_ = raster;
        ui_.loadedRasterPath_ = path;
    }

    UIManager& ui_;
    SphericalGrid& grid_;
    GlobeRenderer& renderer_;
    std::vector<float> previousElevations_;
    std::vector<float> importedElevations_;
    std::vector<std::uint8_t> previousValidity_;
    std::vector<std::uint8_t> importedValidity_;
    std::shared_ptr<const ElevationRaster> previousRaster_;
    std::filesystem::path previousPath_;
    std::shared_ptr<const ElevationRaster> importedRaster_;
    std::filesystem::path importedPath_;
};

class BrushStrokeCommand final : public UndoableCommand {
public:
    BrushStrokeCommand(SphericalGrid& grid, GlobeRenderer& renderer,
                       std::vector<float> before, std::vector<float> after,
                       std::vector<std::uint8_t> beforeValidity = {},
                       std::vector<std::uint8_t> afterValidity = {})
        : grid_(grid), renderer_(renderer), before_(std::move(before)), after_(std::move(after)),
          beforeValidity_(std::move(beforeValidity)), afterValidity_(std::move(afterValidity)),
          layerIdentity_(grid.GetElevationLayer().GetIdentity()) {}

    void redo() override { Apply(after_, afterValidity_); }
    void undo() override { Apply(before_, beforeValidity_); }

private:
    void Apply(const std::vector<float>& elevations, const std::vector<std::uint8_t>& validity) {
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

class TerrainFilterCommand final : public UndoableCommand {
public:
    TerrainFilterCommand(SphericalGrid& grid, GlobeRenderer& renderer,
                         std::vector<float> before, std::vector<float> after)
        : grid_(grid), renderer_(renderer), before_(std::move(before)),
          after_(std::move(after)) {}

    void redo() override { Apply(after_); }
    void undo() override { Apply(before_); }

private:
    void Apply(const std::vector<float>& elevations) {
        grid_.SetElevations(elevations);
        renderer_.UpdateLayerElevations(grid_.GetElevationLayer(), elevations);
    }

    SphericalGrid& grid_;
    GlobeRenderer& renderer_;
    std::vector<float> before_;
    std::vector<float> after_;
};

class SelectionCommand final : public UndoableCommand {
public:
    SelectionCommand(SphericalGrid& grid, GlobeRenderer& renderer,
                     std::vector<float> before, bool beforeActive,
                     std::vector<float> after, bool afterActive)
        : grid_(grid), renderer_(renderer), before_(std::move(before)),
          beforeActive_(beforeActive), after_(std::move(after)),
          afterActive_(afterActive) {}

    void redo() override { Apply(after_, afterActive_); }
    void undo() override { Apply(before_, beforeActive_); }

private:
    void Apply(const std::vector<float>& weights, bool active) {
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

class TransformCommand final : public UndoableCommand {
public:
    TransformCommand(SphericalGrid& grid, GlobeRenderer& renderer,
                     std::vector<float> before, std::vector<float> after,
                     std::vector<float> beforeSelection, std::vector<float> afterSelection,
                     std::vector<std::uint8_t> beforeValidity,
                     std::vector<std::uint8_t> afterValidity)
        : grid_(grid), renderer_(renderer), before_(std::move(before)),
          after_(std::move(after)), beforeSelection_(std::move(beforeSelection)),
          afterSelection_(std::move(afterSelection)), beforeValidity_(std::move(beforeValidity)),
          afterValidity_(std::move(afterValidity)),
          layerIdentity_(grid.GetElevationLayer().GetIdentity()) {}

    void redo() override { Apply(after_, afterSelection_, afterValidity_); }
    void undo() override { Apply(before_, beforeSelection_, beforeValidity_); }

private:
    void Apply(const std::vector<float>& elevations, const std::vector<float>& selection,
               const std::vector<std::uint8_t>& validity) {
        const auto found = std::find_if(grid_.GetLayers().begin(), grid_.GetLayers().end(),
            [&](const auto& layer) { return layer->GetIdentity() == layerIdentity_; });
        if (found == grid_.GetLayers().end()) {
            throw std::logic_error("The transformed layer no longer exists.");
        }
        grid_.SetElevations(**found, elevations);
        (*found)->SetValidity(validity);
        grid_.SetSelectionWeights(selection, true);
        renderer_.UpdateLayerElevations(**found, elevations);
        renderer_.UpdateSelection(grid_.GetSnapshot()->GetVertices(), true);
    }

    SphericalGrid& grid_;
    GlobeRenderer& renderer_;
    std::vector<float> before_;
    std::vector<float> after_;
    std::vector<float> beforeSelection_;
    std::vector<float> afterSelection_;
    std::vector<std::uint8_t> beforeValidity_;
    std::vector<std::uint8_t> afterValidity_;
    std::shared_ptr<const LayerIdentity> layerIdentity_;
};

class AdaptiveMeshCommand final : public UndoableCommand {
public:
    AdaptiveMeshCommand(SphericalGrid& grid, GlobeRenderer& renderer,
                        std::shared_ptr<const SphericalGridSnapshot> before,
                        std::shared_ptr<const SphericalGridSnapshot> after)
        : grid_(grid), renderer_(renderer), before_(std::move(before)), after_(std::move(after)) {
        beforeLayers_ = grid_.GetLayerStates();
    }

    void redo() override {
        if (afterLayers_.empty()) {
            const double radius = grid_.GetSnapshot()->GetOptions().planetRadius;
            grid_.InstallResampledGrid(grid_.PrepareResampledGrid(after_));
            grid_.SetPlanetRadius(radius);
            after_ = grid_.GetSnapshot();
            afterLayers_ = grid_.GetLayerStates();
            renderer_.UploadGrid(*after_);
        } else {
            Apply(after_, afterLayers_);
        }
    }
    void undo() override { Apply(before_, beforeLayers_); }

private:
    void Apply(const std::shared_ptr<const SphericalGridSnapshot>& snapshot,
               const std::vector<SphericalGrid::ElevationLayerState>& states) {
        const double radius = grid_.GetSnapshot()->GetOptions().planetRadius;
        if (states.size() != grid_.GetLayers().size()) {
            throw std::logic_error("Layer count changed during mesh history.");
        }
        grid_.InstallSnapshot(snapshot);
        for (std::size_t i = 0; i < states.size(); ++i) {
            auto& layer = *grid_.GetLayers()[i];
            grid_.SetElevations(layer, states[i].values);
            layer.SetValidity(states[i].validity);
        }
        grid_.SetPlanetRadius(radius);
        renderer_.UploadGrid(*grid_.GetSnapshot());
    }

    SphericalGrid& grid_;
    GlobeRenderer& renderer_;
    std::shared_ptr<const SphericalGridSnapshot> before_;
    std::shared_ptr<const SphericalGridSnapshot> after_;
    std::vector<SphericalGrid::ElevationLayerState> beforeLayers_;
    std::vector<SphericalGrid::ElevationLayerState> afterLayers_;
};

class MergeDownCommand final : public UndoableCommand {
public:
    MergeDownCommand(SphericalGrid& grid, GlobeRenderer& renderer)
        : grid_(grid), renderer_(renderer),
          before_(grid.GetLayerStates()),
          activeName_(grid.GetActiveLayer().GetName()) {}

    void redo() override {
        grid_.MergeDown(activeName_);
        Sync();
    }

    void undo() override {
        grid_.RestoreLayerStates(before_, activeName_);
        Sync();
    }

private:
    void Sync() {
        renderer_.UploadGrid(*grid_.GetSnapshot());
    }

    SphericalGrid& grid_;
    GlobeRenderer& renderer_;
    std::vector<SphericalGrid::ElevationLayerState> before_;
    std::string activeName_;
};

std::vector<float> selectionWeightsOf(const SphericalGridSnapshot& snapshot) {
    std::vector<float> weights;
    weights.reserve(snapshot.GetVertices().size());
    for (const auto& vertex : snapshot.GetVertices()) {
        weights.push_back(vertex.selectionWeight);
    }
    return weights;
}

UIManager::UIManager(const GridOptions& options, std::filesystem::path colorMapDirectory)
    : options_(options), previousOptions_(options),
      colorMapDirectory_(std::move(colorMapDirectory)) {
    auto scripted = std::make_unique<ScriptedBrushTool>();
    scriptedTool_ = scripted.get();
    brushTools_.RegisterTool(std::move(scripted));
    brushTools_.SetActive(false);
}

void UIManager::SetBrushScriptDirectory(std::filesystem::path directory) {
    if (stroke_) {
        throw std::logic_error("Finish the current stroke before changing the brush library.");
    }
    brushScriptDirectory_ = std::move(directory);
    RescanScriptLibrary();
}

UIManager::~UIManager() {
    if (gridControl_) {
        gridControl_->Cancel();
    }
    if (gridFuture_.valid()) {
        gridFuture_.wait();
    }
    if (stampTexture_) {
        glDeleteTextures(1, &stampTexture_);
    }
    if (editBufferTexture_) {
        glDeleteTextures(1, &editBufferTexture_);
    }
}

namespace {

std::shared_ptr<const SphericalGridSnapshot> buildGridSnapshot(
    const GridOptions& options, const std::shared_ptr<const ElevationRaster>& raster,
    GridGenerationControl* control) {
    auto generated = std::make_shared<const SphericalGridSnapshot>(options, control);
    if (!raster) {
        return generated;
    }
    if (control != nullptr && control->IsCancelled()) {
        throw GridGenerationCancelled();
    }
    const auto elevations = raster->SampleElevations(*generated);
    return std::make_shared<const SphericalGridSnapshot>(*generated, elevations);
}

} // namespace

void UIManager::InstallGeneratedGrid(SphericalGrid& grid, GlobeRenderer& renderer,
                                     GeneratedGrid generated) {
    if (auto* resampled = std::get_if<SphericalGrid::ResampledGrid>(&generated)) {
        grid.InstallResampledGrid(std::move(*resampled));
    } else {
        grid.InstallSnapshot(std::get<std::shared_ptr<const SphericalGridSnapshot>>(
            std::move(generated)));
        if (gridReloadRaster_ && grid.HasActiveLayer()) {
            const auto snapshot = grid.GetSnapshot();
            grid.GetElevationLayer().SetValidity(raster_
                ? raster_->SampleValidity(*snapshot)
                : std::vector<std::uint8_t>(snapshot->GetVertices().size(), 1));
        }
    }
    gridReloadRaster_ = false;
    undoStack_.Clear();
    stroke_.reset();
    selectionStroke_.reset();
    polygonPoints_.clear();
    renderer.UploadGrid(*grid.GetSnapshot());
    SyncLayerStack(grid, renderer);
    previousOptions_ = options_;
}

void UIManager::StartGridGeneration(SphericalGrid& grid, GlobeRenderer& renderer,
                                    GridTransfer transfer) {
    const GridOptions requested = options_;
    gridReloadRaster_ = transfer == GridTransfer::ReloadRaster;
    previousOptions_ = grid.GetSnapshot()->GetOptions();
    const auto generate = [&grid = std::as_const(grid), requested, transfer, raster = raster_]
        (GridGenerationControl* control) -> GeneratedGrid {
        if (transfer == GridTransfer::PreserveLayers) {
            return grid.PrepareResampledGrid(requested, control);
        }
        return buildGridSnapshot(requested, raster, control);
    };
    if (requested.pointCount <= backgroundGenerationThreshold) {
        try {
            InstallGeneratedGrid(grid, renderer, generate(nullptr));
        } catch (...) {
            options_ = previousOptions_;
            throw;
        }
        return;
    }
    gridControl_ = std::make_unique<GridGenerationControl>();
    gridCancelRequested_ = false;
    gridProgressOpen_ = true;
    gridFuture_ = std::async(std::launch::async, generate, gridControl_.get());
}

void UIManager::StartGridOptimisation(std::shared_ptr<const SphericalGridSnapshot> snapshot,
                                      float spacingRatio, std::vector<std::uint8_t> validity) {
    gridReloadRaster_ = false;
    optimiseBefore_ = snapshot;
    gridControl_ = std::make_unique<GridGenerationControl>();
    gridCancelRequested_ = false;
    gridProgressOpen_ = true;
    gridFuture_ = std::async(std::launch::async,
        [snapshot = std::move(snapshot), spacingRatio, validity = std::move(validity)](GridGenerationControl* control)
            -> GeneratedGrid {
            return snapshot->OptimiseDensity(spacingRatio, control, validity);
        }, gridControl_.get());
}

void UIManager::PollGridGeneration(SphericalGrid& grid, GlobeRenderer& renderer) {
    if (!gridFuture_.valid() ||
        gridFuture_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        return;
    }
    const auto optimiseBefore = std::move(optimiseBefore_);
    optimiseBefore_.reset();
    try {
        auto generated = gridFuture_.get();
        if (gridControl_->IsCancelled()) {
            throw GridGenerationCancelled();
        }
        if (optimiseBefore) {
            auto optimised = std::get<std::shared_ptr<const SphericalGridSnapshot>>(
                std::move(generated));
            if (optimised) {
                undoStack_.Execute(std::make_unique<AdaptiveMeshCommand>(
                    grid, renderer, optimiseBefore, std::move(optimised)));
                SyncLayerStack(grid, renderer);
            } else {
                meshError_ = "There is no variation in terrain height to optimise for.";
                meshErrorOpen_ = true;
            }
        } else {
            InstallGeneratedGrid(grid, renderer, std::move(generated));
        }
    } catch (const GridGenerationCancelled&) {
        if (!optimiseBefore) {
            options_ = previousOptions_;
        }
    } catch (const std::exception& error) {
        if (optimiseBefore) {
            meshError_ = std::string("Optimisation failed: ") + error.what();
            meshErrorOpen_ = true;
        } else {
            options_ = previousOptions_;
            legendError_ = std::string("Grid generation failed: ") + error.what();
            legendErrorOpen_ = true;
        }
    }
    gridFuture_ = {};
    gridControl_.reset();
}

void UIManager::RenderGridProgressDialog() {
    if (gridProgressOpen_) {
        ImGui::OpenPopup("Generating Grid");
        gridProgressOpen_ = false;
    }
    if (!ImGui::BeginPopupModal("Generating Grid", nullptr,
                                ImGuiWindowFlags_AlwaysAutoResize |
                                    ImGuiWindowFlags_NoMove)) {
        return;
    }
    if (!gridFuture_.valid()) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    const float progress = gridControl_ ? gridControl_->GetProgress() : 0.0F;
    if (optimiseBefore_) {
        ImGui::Text("Optimising %zu points...", optimiseBefore_->GetVertices().size());
    } else {
        ImGui::Text("Generating %zu points...", options_.pointCount);
    }
    ImGui::ProgressBar(progress, ImVec2(320.0F, 0.0F));
    ImGui::BeginDisabled(gridCancelRequested_);
    if (ImGui::Button("Cancel") && gridControl_) {
        gridControl_->Cancel();
        gridCancelRequested_ = true;
    }
    ImGui::EndDisabled();
    if (gridCancelRequested_) {
        ImGui::SameLine();
        ImGui::TextUnformatted("Cancelling after the current stage; the previous grid is kept.");
    }
    ImGui::EndPopup();
}

void UIManager::NavigateRasterDirectory(const std::filesystem::path& directory) {
    try {
        rasterBrowser_.Navigate(directory.empty() ? std::filesystem::current_path() : directory);
        selectedRasterPath_.clear();
        selectedRasterIsDirectory_ = false;
        errorMessage_.clear();
    } catch (const std::exception& error) {
        errorMessage_ = error.what();
    }
}

namespace {

std::vector<std::string> scriptDiagnostics(const ScriptError& error) {
    std::vector<std::string> messages;
    for (const auto& diagnostic : error.Diagnostics()) {
        messages.push_back(
            diagnostic.line == 0 ? diagnostic.message
                : "Line " + std::to_string(diagnostic.line) + ", column " +
                      std::to_string(diagnostic.column) + ": " + diagnostic.message);
    }
    if (messages.empty()) {
        messages.emplace_back(error.what());
    }
    return messages;
}

} // namespace

void UIManager::RescanScriptLibrary() {
    // Registry replacement invalidates tool references; never replace it during a stroke.
    if (stroke_) {
        scriptLibraryMessage_ = "Finish the current stroke before refreshing brushes.";
        scriptLibraryMessageIsError_ = true;
        return;
    }
    const auto selectedPath = selectedLibraryScript_ >= 0 &&
            selectedLibraryScript_ < static_cast<int>(scriptLibrary_.entries.size()) ?
        scriptLibrary_.entries[static_cast<std::size_t>(selectedLibraryScript_)].path :
        std::filesystem::path{};
    scriptLibrary_ = brushScriptDirectory_.empty() ? BrushScriptLibrary{} :
        BrushScriptLibrary::Scan(brushScriptDirectory_);
    brushLibraryErrors_ = scriptLibrary_.errors;
    std::vector<std::unique_ptr<BrushTool>> tools;
    for (const auto& entry : scriptLibrary_.entries) {
        try {
            if (entry.file.name == "Custom" || entry.file.name == "Raster Stamp" ||
                std::any_of(tools.begin(), tools.end(), [&](const auto& tool) {
                    return tool->GetName() == entry.file.name;
                })) {
                throw std::invalid_argument("Duplicate or reserved brush name '" + entry.file.name + "'.");
            }
            auto tool = std::make_unique<ScriptedBrushTool>(entry.file.name);
            tool->SetScript(entry.file.script, entry.file.parameters);
            tool->GetSettings().output = entry.file.output.value_or(ScriptedBrushSettings::Output::Normalized);
            tool->GetSettings().application = entry.file.application;
            tool->GetSettings().continuous = entry.file.continuous;
            tools.push_back(std::move(tool));
        } catch (const std::exception& error) {
            brushLibraryErrors_.push_back(entry.path.string() + ": " + error.what());
        }
    }
    // Preserve the Custom editor/tool and its compiled state across rescans.
    brushTools_.ReplaceTools(std::move(tools), "Custom");
    selectedBrushControl_ = 0;
    brushControlScroll_ = brushControlRemainder_ = 0.0;
    selectedLibraryScript_ = -1;
    for (std::size_t index = 0; index < scriptLibrary_.entries.size(); ++index) {
        if (scriptLibrary_.entries[index].path == selectedPath) {
            selectedLibraryScript_ = static_cast<int>(index);
        }
    }
}

void UIManager::LoadScriptIntoEditor(const BrushScriptFile& file) {
    selectedBrushControl_ = 0;
    brushControlScroll_ = brushControlRemainder_ = 0.0;
    scriptName_ = file.name;
    scriptDescription_ = file.description;
    scriptDraft_ = file.script;
    scriptApplication_ = file.application;
    scriptContinuous_ = file.continuous;
    scriptParameters_ = file.parameters;
    scriptParameterValues_.clear();
    for (const auto& parameter : scriptParameters_) {
        scriptParameterValues_.push_back(parameter.defaultValue);
    }
    scriptParameterError_.clear();
    scriptParametersInstalled_ = false;
    scriptErrors_.clear();
    if (scriptedTool_ == nullptr) {
        return;
    }
    if (file.output) {
        scriptedTool_->GetSettings().output = *file.output;
    }
    // A script that fails to compile stays in the editor with its diagnostics; strokes keep
    // using the last compiled script.
    try {
        scriptedTool_->SetScript(file.script, scriptParameters_, scriptParameterValues_);
        scriptedTool_->GetSettings().application = scriptApplication_;
        scriptedTool_->GetSettings().continuous = scriptContinuous_;
        scriptParametersInstalled_ = true;
        brushError_.clear();
    } catch (const ScriptError& error) {
        scriptErrors_ = scriptDiagnostics(error);
    }
}

BrushScriptFile UIManager::CurrentScriptFile() const {
    std::string script = scriptDraft_ ? *scriptDraft_ :
        scriptedTool_ != nullptr ? scriptedTool_->GetScript() : std::string{};
    std::optional<ScriptedBrushSettings::Output> output;
    if (scriptedTool_ != nullptr) {
        output = scriptedTool_->GetSettings().output;
    }
    return {scriptName_, scriptDescription_, std::move(script), output, scriptParameters_,
            scriptApplication_, scriptContinuous_};
}

void UIManager::SaveScriptToLibrary(const std::filesystem::path& path) {
    try {
        std::filesystem::create_directories(path.parent_path());
        CurrentScriptFile().Save(path);
        RescanScriptLibrary();
        for (std::size_t index = 0; index < scriptLibrary_.entries.size(); ++index) {
            if (scriptLibrary_.entries[index].path == path) {
                selectedLibraryScript_ = static_cast<int>(index);
            }
        }
        scriptLibraryMessage_ = "Saved " + path.filename().string() + ".";
        scriptLibraryMessageIsError_ = false;
    } catch (const std::exception& error) {
        scriptLibraryMessage_ = error.what();
        scriptLibraryMessageIsError_ = true;
    }
}

void UIManager::RenderScriptLibrary() {
    ImGui::SeparatorText("Script library");
    const bool hasLibrary = !brushScriptDirectory_.empty();
    const auto& entries = scriptLibrary_.entries;
    const bool validSelection = selectedLibraryScript_ >= 0 &&
        selectedLibraryScript_ < static_cast<int>(entries.size());
    const char* preview = validSelection ?
        entries[static_cast<std::size_t>(selectedLibraryScript_)].file.name.c_str() :
        entries.empty() ? "(no scripts)" : "(choose a script)";
    ImGui::BeginDisabled(!hasLibrary || entries.empty());
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.5F);
    if (ImGui::BeginCombo("##ScriptLibrary", preview)) {
        for (std::size_t index = 0; index < entries.size(); ++index) {
            const auto& entry = entries[index];
            ImGui::PushID(static_cast<int>(index));
            const bool selected = static_cast<int>(index) == selectedLibraryScript_;
            if (ImGui::Selectable(entry.file.name.c_str(), selected,
                                  ImGuiSelectableFlags_AllowDoubleClick)) {
                selectedLibraryScript_ = static_cast<int>(index);
                try {
                    const auto file = BrushScriptFile::Load(entry.path);
                    LoadScriptIntoEditor(file);
                    scriptLibraryMessage_ = "Loaded " + file.name + ".";
                    scriptLibraryMessageIsError_ = false;
                } catch (const std::exception& error) {
                    scriptLibraryMessage_ = error.what();
                    scriptLibraryMessageIsError_ = true;
                }
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
                ImGui::SetTooltip("%s", entry.path.filename().string().c_str());
            }
            if (!entry.file.description.empty()) {
                ImGui::SameLine();
                ImGui::TextDisabled("%s", entry.file.description.c_str());
            }
            if (selected) {
                ImGui::SetItemDefaultFocus();
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();
    if (validSelection && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        const auto& entry = entries[static_cast<std::size_t>(selectedLibraryScript_)];
        ImGui::SetTooltip("%s\n%s", entry.file.description.c_str(),
                          entry.path.string().c_str());
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!validSelection);
    if (ImGui::Button("Load")) {
        const auto& entry = entries[static_cast<std::size_t>(selectedLibraryScript_)];
        // Reload from disk so edits made outside the application are picked up.
        try {
            const auto file = BrushScriptFile::Load(entry.path);
            LoadScriptIntoEditor(file);
            scriptLibraryMessage_ = "Loaded " + file.name + ".";
            scriptLibraryMessageIsError_ = false;
        } catch (const std::exception& error) {
            scriptLibraryMessage_ = error.what();
            scriptLibraryMessageIsError_ = true;
        }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!hasLibrary);
    if (ImGui::Button("Refresh")) {
        RescanScriptLibrary();
        scriptLibraryMessage_.clear();
    }
    ImGui::EndDisabled();
    if (hasLibrary && ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Rescan %s", brushScriptDirectory_.string().c_str());
    }

    ImGui::InputText("Name", &scriptName_);
    ImGui::InputTextMultiline("Description", &scriptDescription_,
                              ImVec2(0.0F, ImGui::GetTextLineHeight() * 2.5F));
    const bool named = !scriptName_.empty();
    ImGui::BeginDisabled(!named || !hasLibrary);
    if (ImGui::Button("Save to library")) {
        const auto path = brushScriptDirectory_ / BrushScriptFileName(scriptName_);
        std::error_code ignored;
        if (std::filesystem::exists(path, ignored)) {
            scriptOverwritePath_ = path;
            ImGui::OpenPopup("Replace Brush Script?");
        } else {
            SaveScriptToLibrary(path);
        }
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        if (!hasLibrary) {
            ImGui::SetTooltip("No script library folder is configured.");
        } else if (!named) {
            ImGui::SetTooltip("Enter a name to save the script.");
        } else {
            ImGui::SetTooltip("Saves the editor's script as %s in %s.",
                              BrushScriptFileName(scriptName_).string().c_str(),
                              brushScriptDirectory_.string().c_str());
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Import...")) {
        BeginProjectDialog(ProjectAction::ImportScript);
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!named);
    if (ImGui::Button("Export...")) {
        BeginProjectDialog(ProjectAction::ExportScript);
    }
    ImGui::EndDisabled();
    if (!named && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("Enter a name to export the script.");
    }

    if (ImGui::BeginPopupModal("Replace Brush Script?", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextWrapped("Replace %s?", scriptOverwritePath_.string().c_str());
        if (ImGui::Button("Replace")) {
            SaveScriptToLibrary(scriptOverwritePath_);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (!scriptLibraryMessage_.empty()) {
        const auto colour = scriptLibraryMessageIsError_ ? ImVec4(1.0F, 0.4F, 0.4F, 1.0F) :
                                                           ImVec4(0.6F, 0.9F, 0.6F, 1.0F);
        ImGui::PushStyleColor(ImGuiCol_Text, colour);
        ImGui::TextWrapped("%s", scriptLibraryMessage_.c_str());
        ImGui::PopStyleColor();
    }
    for (const auto& message : brushLibraryErrors_) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0F, 0.72F, 0.32F, 1.0F));
        ImGui::TextWrapped("Skipped: %s", message.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::Separator();
}

double UIManager::BrushControlDelta(unsigned int id, bool discrete, bool spin) {
    const auto& item = ImGui::GetCurrentContext()->LastItemData;
    if (!(item.InFlags & ImGuiItemFlags_Disabled) && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
        (ImGui::GetHoveredID() == id || ImGui::IsItemHovered())) {
        if (selectedBrushControl_ != id) {
            selectedBrushControl_ = id;
            selectedBrushControlIsSpin_ = spin;
            brushControlScroll_ = brushControlRemainder_ = 0.0;
        }
    }
    if (selectedBrushControl_ != id || (item.InFlags & ImGuiItemFlags_Disabled)) return 0.0;
    selectedBrushControlSeen_ = true;
    double delta = brushControlScroll_;
    brushControlScroll_ = 0.0;
    const bool spinEditing = spin && ImGui::GetCurrentContext()->ActiveId == id;
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
        (!ImGui::GetIO().WantTextInput || ImGui::GetCurrentContext()->ActiveId == 0 || spinEditing) &&
        !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
        if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, true)) delta += 1.0;
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, true)) delta -= 1.0;
    }
    if (discrete) {
        delta += brushControlRemainder_;
        const double whole = std::trunc(delta);
        brushControlRemainder_ = delta - whole;
        delta = whole;
    }
    if (delta != 0.0 && spinEditing) ImGui::ClearActiveID();
    return delta;
}

bool UIManager::BrushCombo(const char* label, int& value, const char* const* names, int count) {
    const auto id = ImGui::GetID(label);
    bool changed = ImGui::Combo(label, &value, names, count);
    const double delta = BrushControlDelta(id, true);
    if (delta != 0.0) {
        value = static_cast<int>(std::clamp(static_cast<double>(value) + delta,
                                            0.0, static_cast<double>(count - 1)));
        changed = true;
    }
    return changed;
}

void UIManager::RenderScriptParameters(ScriptedBrushTool& tool, bool custom) {
    const auto definitions = custom ? scriptParameters_ : tool.GetParameters();
    auto values = custom ? scriptParameterValues_ : tool.GetParameterValues();
    if (!definitions.empty()) {
        ImGui::SeparatorText("Script parameters");
        for (std::size_t i = 0; i < definitions.size(); ++i) {
            auto parameter = definitions[i];
            auto value = values[i];
            double displayScale = 1.0;
            if (!parameter.units.empty()) {
                const auto unit = std::find_if(definitions.begin(), definitions.end(),
                    [&](const auto& candidate) { return candidate.name == parameter.units; });
                const auto index = static_cast<std::size_t>(unit - definitions.begin());
                if (std::get<std::string>(values[index]) == "Miles") {
                    displayScale = 0.621371192;
                    parameter.minimum *= displayScale;
                    parameter.maximum *= displayScale;
                    value = std::get<double>(value) * displayScale;
                }
            }
            bool changed = false;
            ImGui::PushID(static_cast<int>(i));
            const auto label = (parameter.label.empty() ? parameter.name : parameter.label) +
                               "###ScriptParameter";
            const auto id = ImGui::GetID(label.c_str());
            if (parameter.type == ScriptParameter::Type::Choice) {
                auto& text = std::get<std::string>(value);
                const bool open = ImGui::BeginCombo(label.c_str(), text.c_str());
                const double delta = BrushControlDelta(id, true);
                if (delta != 0.0) {
                    const auto current = std::find(parameter.choices.begin(), parameter.choices.end(), text);
                    const auto index = static_cast<std::size_t>(current - parameter.choices.begin());
                    const double target = std::clamp(static_cast<double>(index) + delta, 0.0,
                                                     static_cast<double>(parameter.choices.size() - 1));
                    text = parameter.choices[static_cast<std::size_t>(target)];
                    changed = true;
                }
                if (open) {
                    for (const auto& choice : parameter.choices) {
                        if (ImGui::Selectable(choice.c_str(), choice == text)) {
                            text = choice;
                            changed = true;
                        }
                    }
                    ImGui::EndCombo();
                }
            } else if (parameter.type == ScriptParameter::Type::Integer) {
                std::int64_t number = static_cast<std::int64_t>(std::get<double>(value));
                if (parameter.control == ScriptParameter::Control::Slider) {
                    const auto minimum = static_cast<std::int64_t>(parameter.minimum);
                    const auto maximum = static_cast<std::int64_t>(parameter.maximum);
                    changed = ImGui::SliderScalar(label.c_str(), ImGuiDataType_S64, &number,
                        &minimum, &maximum, "%lld", ImGuiSliderFlags_AlwaysClamp);
                } else {
                    const std::int64_t step = 1;
                    const std::int64_t fastStep = 10;
                    const bool spin = parameter.control == ScriptParameter::Control::Spin;
                    changed = ImGui::InputScalar(label.c_str(), ImGuiDataType_S64, &number,
                                                 spin ? &step : nullptr, spin ? &fastStep : nullptr);
                }
                if (parameter.control != ScriptParameter::Control::Text) {
                    const double delta = BrushControlDelta(id, true,
                        parameter.control == ScriptParameter::Control::Spin);
                    if (delta != 0.0) {
                        number = static_cast<std::int64_t>(std::clamp(
                            static_cast<double>(number) + delta, parameter.minimum, parameter.maximum));
                        changed = true;
                    }
                }
                value = static_cast<double>(number);
            } else {
                auto& number = std::get<double>(value);
                if (parameter.control == ScriptParameter::Control::Slider) {
                    changed = ImGui::SliderScalar(label.c_str(), ImGuiDataType_Double, &number,
                        &parameter.minimum, &parameter.maximum, "%.6g",
                        ImGuiSliderFlags_AlwaysClamp |
                        (parameter.scale == ScriptParameter::Scale::Log ?
                            ImGuiSliderFlags_Logarithmic : ImGuiSliderFlags_None));
                } else {
                    const double step = parameter.control == ScriptParameter::Control::Spin ?
                        (parameter.scale == ScriptParameter::Scale::Log ?
                            number * 0.01 : parameter.maximum * 0.01 - parameter.minimum * 0.01) : 0.0;
                    changed = ImGui::InputDouble(label.c_str(), &number, step, step * 10.0, "%.6g");
                }
                if (parameter.control != ScriptParameter::Control::Text) {
                    const double delta = BrushControlDelta(id, false,
                        parameter.control == ScriptParameter::Control::Spin);
                    if (delta != 0.0) {
                        if (parameter.control == ScriptParameter::Control::Spin &&
                            parameter.scale == ScriptParameter::Scale::Log) {
                            number = std::clamp(number + delta * number * 0.01,
                                                parameter.minimum, parameter.maximum);
                        } else {
                            number = adjustedBrushNumber(number, parameter.minimum, parameter.maximum,
                                                         delta, parameter.scale == ScriptParameter::Scale::Log);
                        }
                        changed = true;
                    }
                }
            }
            ImGui::PopID();
            if (changed) {
                try {
                    if (displayScale != 1.0) {
                        value = std::get<double>(value) / displayScale;
                    }
                    definitions[i].ValidateValue(value);
                    if (!custom || scriptParametersInstalled_) {
                        tool.SetParameterValue(i, value);
                    }
                    if (custom) {
                        scriptParameterValues_[i] = std::move(value);
                    }
                    scriptParameterError_.clear();
                } catch (const std::invalid_argument& error) {
                    scriptParameterError_ = error.what();
                }
            }
        }
        ImGui::TextDisabled("Edit parameter definitions and defaults in the TOML file, then reload.");
    }
    if (!scriptParameterError_.empty()) {
        ImGui::TextWrapped("%s", scriptParameterError_.c_str());
    }
}

void UIManager::RenderScriptEditor(ScriptedBrushTool& tool) {
    RenderScriptLibrary();
    RenderScriptParameters(tool, true);
    const bool matchingParameters = scriptParametersInstalled_;
    auto& parameters = tool.GetSettings();
    constexpr std::array outputNames{"Normalised (-1 to 1 mapped to range)",
                                     "Elevation (clamped to range)"};
    int output = static_cast<int>(parameters.output);
    if (BrushCombo("Script output", output, outputNames.data(),
                     static_cast<int>(outputNames.size()))) {
        parameters.output = static_cast<ScriptedBrushSettings::Output>(output);
    }

    const std::string compiled = tool.GetScript();
    if (!scriptDraft_) {
        scriptDraft_ = compiled;
    }
    ImGui::TextUnformatted("Script");
    ImGui::InputTextMultiline("##BrushScript", &*scriptDraft_,
                              ImVec2(-1.0F, ImGui::GetTextLineHeight() * 10.0F),
                              ImGuiInputTextFlags_AllowTabInput);
    const bool modified = *scriptDraft_ != compiled || !matchingParameters;
    ImGui::BeginDisabled(!modified);
    if (ImGui::Button("Compile")) {
        try {
            tool.SetScript(*scriptDraft_, scriptParameters_, scriptParameterValues_);
            tool.GetSettings().application = scriptApplication_;
            tool.GetSettings().continuous = scriptContinuous_;
            scriptParametersInstalled_ = true;
            scriptErrors_.clear();
            brushError_.clear();
        } catch (const ScriptError& error) {
            scriptErrors_ = scriptDiagnostics(error);
        } catch (const std::exception& error) {
            brushError_ = error.what();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Revert")) {
        selectedBrushControl_ = 0;
        brushControlScroll_ = brushControlRemainder_ = 0.0;
        scriptDraft_ = compiled;
        scriptParameters_ = tool.GetParameters();
        scriptParameterValues_ = tool.GetParameterValues();
        scriptApplication_ = tool.GetSettings().application;
        scriptContinuous_ = tool.GetSettings().continuous;
        scriptParametersInstalled_ = true;
        scriptParameterError_.clear();
        scriptErrors_.clear();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Default")) {
        scriptDraft_ = std::string(ScriptedBrushTool::DefaultScript);
    }
    if (modified) {
        ImGui::TextColored(ImVec4(1.0F, 0.72F, 0.32F, 1.0F),
                           "Uncompiled changes. Strokes use the last compiled script.");
    }
    for (const auto& message : scriptErrors_) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0F, 0.4F, 0.4F, 1.0F));
        ImGui::TextWrapped("%s", message.c_str());
        ImGui::PopStyleColor();
    }
    if (ImGui::CollapsingHeader("Script reference")) {
        ImGui::TextWrapped(
            "The value of the final statement is the brush output. Inputs: x, y, z "
            "(unit position, domain-warped when enabled), lat, lon (degrees), elevation "
            "(current value), weight (falloff x selection), distance and radius (brush "
            "units), lower and upper (ordered range), elapsed (seconds per dab), "
            "rate (configured elevation units per second).");
        ImGui::TextWrapped(
            "Noise (uses the seed, returns -1 to 1): simplex(x,y,z), valuenoise(x,y,z), "
            "fbm(x,y,z,freq,lacunarity,persistence,octaves), billow(...same...), "
            "valuefbm(...same...), ridged(...same...). Uses FastNoise2; value noise "
            "has cubic interpolation. Fractals use 1-16 octaves and nonnegative "
            "frequency, lacunarity and persistence. Coordinates at each octave "
            "must stay within +/-1e8.");
        ImGui::TextWrapped(
            "spectral(x,y,z,frequency,exponent,resolution): periodic power-law noise, "
            "exponent -4 to 8, resolution 8/16/32/64/128. "
            "gaussian(range,sigma,unit): pre-dab neighbourhood average; unit 0 is kilometres, "
            "1 is miles. TOML application='elevation' blends direct heights; application='delta' "
            "adds weight-scaled changes. continuous=true evaluates while held.");
        ImGui::TextWrapped(
            "Also available: + - * / %% ^, comparisons, if/else, for/while loops, "
            "var locals, abs, min, max, clamp(lo,x,hi), sqrt, exp, log, pow, sin, cos, "
            "floor, round, pi. Names are case-sensitive; return is not allowed. "
            "Script parameters are available by name; compare choice values with quoted "
            "strings, e.g. mode == 'one'. Parameter changes affect new strokes. "
            "Save/export preserves the TOML defaults, not the current control values.");
    }
}

void UIManager::FillSelection(SphericalGrid& grid, GlobeRenderer& renderer) {
    try {
        const auto snapshot = grid.GetSnapshot();
        std::vector<float> before;
        before.reserve(snapshot->GetVertices().size());
        for (const auto& vertex : snapshot->GetVertices()) {
            before.push_back(vertex.elevation);
        }
        auto after = before;
        auto settings = brushTools_.GetSettings();
        settings.coverage = BrushCoverage::Selection;
        const auto& tool = brushTools_.GetSelectedTool();
        const auto validity = grid.GetElevationLayer().GetValidity();
        std::vector<std::uint8_t> beforeValidity(validity.begin(), validity.end());
        auto afterValidity = beforeValidity;
        settings.validity = beforeValidity;
        settings.writeNoData = true;
        const auto changed = tool.Apply(*snapshot, {0.0, 0.0, 1.0}, after, settings, 1.0);
        for (const auto index : changed) afterValidity[index] = 1;
        if (before != after || beforeValidity != afterValidity) {
            undoStack_.Execute(std::make_unique<BrushStrokeCommand>(
                grid, renderer, std::move(before), std::move(after),
                std::move(beforeValidity), std::move(afterValidity)));
        }
        brushError_.clear();
    } catch (const std::exception& error) {
        brushError_ = std::string("Fill selection failed: ") + error.what();
    }
}

void UIManager::LoadStampImage(bool mask, const std::filesystem::path& path) {
    try {
        auto loaded = StampRaster::Load(path);
        if (mask) {
            stampMask_ = std::move(loaded);
            stampMaskPath_ = path.string();
        } else {
            stampImage_ = std::move(loaded);
            stampPath_ = path.string();
        }
        stampError_.clear();
    } catch (const std::exception& error) {
        if (mask) stampMask_.reset();
        else stampImage_.reset();
        stampError_ = error.what();
    }
    stampTextureDirty_ = true;
}

void UIManager::UpdateStampTexture() {
    if (!stampTextureDirty_) return;
    stampTextureDirty_ = false;
    if (stampTexture_) {
        glDeleteTextures(1, &stampTexture_);
        stampTexture_ = 0;
    }
    if (!stampImage_) return;
    try {
        const RasterStamp stamp(*stampImage_, stampMask_ ? &*stampMask_ : nullptr,
                                stampSettings_, {0.0, -1.0, 0.0}, 6371.0);
        const double factor = std::min(1.0, 512.0 /
            std::max(stampImage_->Width(), stampImage_->Height()));
        const int width = std::max(1, static_cast<int>(stampImage_->Width() * factor));
        const int height = std::max(1, static_cast<int>(stampImage_->Height() * factor));
        std::vector<unsigned char> pixels(static_cast<std::size_t>(width) * height * 4);
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const double u = (x + 0.5) / width;
                const double v = (y + 0.5) / height;
                const auto offset = (static_cast<std::size_t>(y) * width + x) * 4;
                const auto value = static_cast<unsigned char>(
                    std::lround(255.0 * std::clamp(stamp.Value(u, v), 0.0F, 1.0F)));
                pixels[offset] = pixels[offset + 1] = pixels[offset + 2] = value;
                pixels[offset + 3] = static_cast<unsigned char>(
                    std::lround(200.0 * std::clamp(stamp.Weight(u, v), 0.0F, 1.0F)));
            }
        }
        glCreateTextures(GL_TEXTURE_2D, 1, &stampTexture_);
        if (!stampTexture_) throw std::runtime_error("Cannot create stamp preview texture.");
        glTextureStorage2D(stampTexture_, 1, GL_RGBA8, width, height);
        glTextureSubImage2D(stampTexture_, 0, 0, 0, width, height, GL_RGBA,
                            GL_UNSIGNED_BYTE, pixels.data());
        glTextureParameteri(stampTexture_, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTextureParameteri(stampTexture_, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTextureParameteri(stampTexture_, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTextureParameteri(stampTexture_, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        if (glGetError() != GL_NO_ERROR) {
            throw std::runtime_error("Cannot upload stamp preview texture.");
        }
        stampError_.clear();
    } catch (const std::exception& error) {
        if (stampTexture_) glDeleteTextures(1, &stampTexture_);
        stampTexture_ = 0;
        stampError_ = error.what();
    }
}

void UIManager::UpdateEditBufferTexture() {
    if (!editBufferTextureDirty_) return;
    editBufferTextureDirty_ = false;
    if (editBufferTexture_) {
        glDeleteTextures(1, &editBufferTexture_);
        editBufferTexture_ = 0;
    }
    if (!editBuffer_ || editBuffer_->IsEmpty()) return;

    constexpr int size = 256;
    std::vector<unsigned char> pixels(static_cast<std::size_t>(size) * size * 4, 0);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const double u = (x + 0.5) / size;
            const double v = (y + 0.5) / size;
            const glm::dvec2 point(
                std::lerp(editBuffer_->GetMinimumX(),
                          editBuffer_->GetMinimumX() + editBuffer_->GetWidth(), u),
                std::lerp(editBuffer_->GetMinimumY() + editBuffer_->GetHeight(),
                          editBuffer_->GetMinimumY(), v));
            const auto sample = editBuffer_->GetSample(point);
            if (!sample || sample->weight <= 0.0F) continue;
            const double value = std::clamp(
                static_cast<double>(sample->weightedValue / sample->weight), -32767.0, 32767.0);
            const auto gray = static_cast<unsigned char>(
                std::lround((value + 32767.0) / 65534.0 * 255.0));
            const auto offset = (static_cast<std::size_t>(y) * size + x) * 4;
            pixels[offset] = pixels[offset + 1] = pixels[offset + 2] = gray;
            pixels[offset + 3] = static_cast<unsigned char>(
                std::lround(220.0 * std::clamp(sample->weight, 0.0F, 1.0F)));
        }
    }
    glCreateTextures(GL_TEXTURE_2D, 1, &editBufferTexture_);
    if (!editBufferTexture_) {
        editBufferError_ = "Cannot create edit-buffer preview texture.";
        return;
    }
    glTextureStorage2D(editBufferTexture_, 1, GL_RGBA8, size, size);
    glTextureSubImage2D(editBufferTexture_, 0, 0, 0, size, size, GL_RGBA,
                        GL_UNSIGNED_BYTE, pixels.data());
    glTextureParameteri(editBufferTexture_, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTextureParameteri(editBufferTexture_, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTextureParameteri(editBufferTexture_, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTextureParameteri(editBufferTexture_, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    if (glGetError() != GL_NO_ERROR) {
        glDeleteTextures(1, &editBufferTexture_);
        editBufferTexture_ = 0;
        editBufferError_ = "Cannot upload edit-buffer preview texture.";
    }
}

void UIManager::BeginPaste() {
    if (!editBuffer_ || editBuffer_->IsEmpty()) return;
    pastePreviousStampActive_ = stampActive_;
    pastePreviousBrushActive_ = brushTools_.IsActive();
    pastePreviousSelectionMode_ = selectionMode_;
    pasteActive_ = true;
    pasteScale_ = 1.0;
    pasteRotation_ = 0.0;
    pasteFlipTouched_ = false;
    pasteFlipLongitude_ = false;
    pasteFlipLatitude_ = false;
    stampActive_ = false;
    brushTools_.SetActive(false);
    selectionMode_ = SelectionMode::None;
    polygonPoints_.clear();
}

void UIManager::EndPaste(bool restorePreviousTools, bool keepCapturedBuffer) {
    if (!pasteActive_) return;
    pasteActive_ = false;
    pasteDragActive_ = false;
    pastePointerDown_ = false;
    pasteClearsSource_ = false;
    pasteAdvanced_ = false;
    pasteFlipTouched_ = false;
    pasteFlipLongitude_ = false;
    pasteFlipLatitude_ = false;
    transformMode_ = TransformMode::None;
    pasteSourceSnapshot_.reset();
    pasteSourceLayer_ = nullptr;
    pasteSourceWeights_.clear();
    if (keepCapturedBuffer) {
        pastePreviousBuffer_.reset();
    } else if (pasteBufferReplaced_) {
        editBuffer_ = std::move(pastePreviousBuffer_);
        editBufferTextureDirty_ = true;
    }
    pasteBufferReplaced_ = false;
    if (restorePreviousTools) {
        stampActive_ = pastePreviousStampActive_;
        brushTools_.SetActive(pastePreviousBrushActive_);
        selectionMode_ = pastePreviousSelectionMode_;
    }
}

void UIManager::BeginSelectionTransform(SphericalGrid& grid, bool copy) {
    const auto snapshot = grid.GetSnapshot();
    auto buffer = std::make_unique<EditBuffer>();
    buffer->Capture(*snapshot, grid.GetElevationLayer().GetValues(),
                    grid.GetElevationLayer().GetValidity());
    auto sourceWeights = selectionWeightsOf(*snapshot);

    pastePreviousBuffer_ = std::move(editBuffer_);
    editBuffer_ = std::move(buffer);
    pasteBufferReplaced_ = true;
    editBufferTextureDirty_ = true;
    pasteSourceWeights_ = std::move(sourceWeights);
    pasteClearsSource_ = !copy;
    pasteDragActive_ = true;
    BeginPaste();
    pasteAdvanced_ = transformMode_ != TransformMode::None;
    pasteCentre_ = editBuffer_->GetCentre();
    pasteSourceSnapshot_ = snapshot;
    pasteSourceLayer_ = &grid.GetElevationLayer();
    editBufferError_.clear();
}

bool UIManager::BeginSelectionDrag(SphericalGrid& grid, const glm::mat4& modelMatrix,
                                   float zoom) {
    const auto& io = ImGui::GetIO();
    if (!grid.HasActiveLayer() ||
        (selectionMode_ != SelectionMode::None && transformMode_ == TransformMode::None) ||
        io.WantCaptureMouse) {
        return false;
    }

    const auto snapshot = grid.GetSnapshot();
    if (!snapshot->HasSelection()) return false;
    const auto projection = camera_ ? camera_->GetProjection() : ViewProjection::Orthographic;
    const auto mvp = brushMvp(io.DisplaySize, modelMatrix, zoom, projection);
    const auto centre = pickView(io.MousePos, io.DisplaySize, mvp, projection);
    if (!centre) return false;
    const auto sourceIndex = snapshot->FindNearest(*centre);
    if (snapshot->GetVertices()[sourceIndex].selectionWeight <= 0.0F) return false;
    if (transformMode_ != TransformMode::None) SetTransformCursor();
    if (!ImGui::IsMouseClicked(ImGuiMouseButton_Left)) return false;

    try {
        BeginSelectionTransform(grid, io.KeyCtrl);
        pastePointerDown_ = true;
        pasteDragAnchor_ = *centre;
        pasteLastPointer_ = {io.MousePos.x, io.MousePos.y};
        return true;
    } catch (const std::exception& error) {
        editBufferError_ = std::string("Drag selection failed: ") + error.what();
        return false;
    }
}

void UIManager::SetTransformCursor() const {
    if (transformMode_ == TransformMode::Move) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
    } else if (transformMode_ == TransformMode::Scale) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNESW);
    } else if (transformMode_ == TransformMode::Rotate) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_None);
        auto* draw = ImGui::GetForegroundDrawList();
        const auto mouse = ImGui::GetIO().MousePos;
        const ImVec2 centre(mouse.x + 10.0F, mouse.y + 10.0F);
        draw->PathArcTo(centre, 9.0F, 0.0F, 5.2F, 24);
        draw->PathStroke(IM_COL32(0, 0, 0, 255), 0, 4.0F);
        draw->PathArcTo(centre, 9.0F, 0.0F, 5.2F, 24);
        draw->PathStroke(IM_COL32(255, 255, 255, 255), 0, 2.0F);
        draw->AddTriangleFilled(ImVec2(centre.x + 8.0F, centre.y - 11.0F),
                                ImVec2(centre.x - 1.0F, centre.y - 9.0F),
                                ImVec2(centre.x + 6.0F, centre.y - 3.0F),
                                IM_COL32(255, 255, 255, 255));
    }
}

bool UIManager::HandleBrushParameterScroll(double offset, bool captureMouse) {
    if (!brushTools_.IsActive()) return false;
    if (captureMouse && ImGui::GetCurrentContext() != nullptr) {
        const auto* hovered = ImGui::GetCurrentContext()->HoveredWindow;
        const auto* panel = ImGui::FindWindowByName("###BrushParameters");
        if (hovered == nullptr || hovered != panel) return false;
    }
    const auto* context = ImGui::GetCurrentContext();
    const bool spinEditing = context != nullptr && selectedBrushControlIsSpin_ &&
                             context->ActiveId == selectedBrushControl_;
    const bool textEditing = context != nullptr && ImGui::GetIO().WantTextInput &&
                             context->ActiveId != 0 && !spinEditing;
    const bool popupOpen = context != nullptr &&
        ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
    if (selectedBrushControl_ == 0 || textEditing || popupOpen) return !captureMouse;
    if (std::isfinite(offset)) {
        constexpr double limit = 1.0e15;
        brushControlScroll_ = std::clamp(brushControlScroll_ + std::clamp(offset, -limit, limit),
                                         -limit, limit);
    }
    return true;
}

bool UIManager::HandleBrushScroll(double yOffset, bool shiftDown, bool ctrlDown,
                                  bool captureMouse, bool altDown) {
    const bool sizeModifier = brushTools_.IsActive() ? altDown : shiftDown;
    if (captureMouse || (!sizeModifier && !ctrlDown) ||
        (!pasteActive_ && !stampActive_ && !brushTools_.IsActive() &&
         selectionMode_ != SelectionMode::Radius)) {
        return false;
    }
    if (pasteActive_) return true;
    if (!std::isfinite(yOffset)) return true;

    if (sizeModifier) {
        double* size = nullptr;
        double minimum = 0.1;
        double maximum = 0.0;
        if (stampActive_) {
            size = &stampScale_;
            minimum = std::numeric_limits<double>::min();
            maximum = std::numeric_limits<double>::max();
        } else if (brushTools_.IsActive()) {
            auto& settings = brushTools_.GetSettings();
            size = &settings.radius;
            maximum = static_cast<float>(MaximumBrushRadius(settings.distanceUnit));
        } else {
            size = &selectionSettings_.radius;
            maximum = static_cast<float>(MaximumBrushRadius(selectionSettings_.distanceUnit));
        }
        if (std::isfinite(*size) && *size > 0.0 && yOffset != 0.0) {
            const double logarithm = std::log(*size) + yOffset * std::log(1.1);
            if (logarithm <= std::log(minimum)) *size = minimum;
            else if (logarithm >= std::log(maximum)) *size = maximum;
            else *size = std::exp(logarithm);
            if (stampActive_) stampTextureDirty_ = true;
        }
    } else {
        double& falloff = stampActive_ ? stampSettings_.falloffPercent :
            brushTools_.IsActive() ? brushTools_.GetSettings().falloffPercent :
                                     selectionSettings_.falloffPercent;
        falloff = std::clamp(falloff + yOffset * 5.0, 0.0, 100.0);
        if (stampActive_) stampTextureDirty_ = true;
    }
    return true;
}

bool UIManager::HandleStampScroll(double yOffset, bool altDown, bool captureMouse) {
    if ((!stampActive_ && !pasteActive_) || !altDown || captureMouse) return false;
    if (pasteActive_) return true;
    if (std::isfinite(yOffset) && stampSettings_.projection != StampProjection::Equirectangular) {
        constexpr double degreesPerStep = 5.0;
        const double delta = std::remainder(yOffset, 360.0 / degreesPerStep) * degreesPerStep;
        stampSettings_.clockwiseDegrees = std::remainder(stampSettings_.clockwiseDegrees + delta, 360.0);
    }
    return true;
}

void UIManager::RenderStampPanel(const SphericalGrid& grid) {
    if (!stampActive_) return;
    const double radius = grid.GetSnapshot()->GetOptions().planetRadius;
    const auto kilometresPerUnit = [radius](StampScaleUnit unit) {
        switch (unit) {
        case StampScaleUnit::Kilometres: return 1.0;
        case StampScaleUnit::Miles: return 1.609344;
        case StampScaleUnit::Degrees: return radius * std::numbers::pi / 180.0;
        }
        throw std::logic_error("Invalid stamp scale unit.");
    };
    const auto updateScale = [&] {
        const double kilometres = stampScale_ * kilometresPerUnit(stampUnit_);
        if (stampSettings_.kilometresPerPixel != kilometres) {
            stampSettings_.kilometresPerPixel = kilometres;
            stampTextureDirty_ = true;
        }
    };
    updateScale();
    bool open = true;
    ImGui::SetNextWindowSize(ImVec2(500.0F, 480.0F), ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Raster Stamp###BrushParameters", &open)) {
        ImGui::SetNextItemWidth(std::max(80.0F, ImGui::GetContentRegionAvail().x - 190.0F));
        ImGui::InputText("Stamp file", &stampPath_);
        if (ImGui::IsItemDeactivatedAfterEdit()) LoadStampImage(false, stampPath_);
        ImGui::SameLine();
        if (ImGui::Button("Browse##stamp")) {
            rasterDialogTarget_ = RasterDialogTarget::Stamp;
            rasterOpen_ = true;
        }
        int projection = static_cast<int>(stampSettings_.projection);
        constexpr std::array projectionNames{"Orthographic", "Azimuthal equidistant",
                                              "Equirectangular"};
        if (ImGui::Combo("Projection", &projection, projectionNames.data(), projectionNames.size())) {
            stampSettings_.projection = static_cast<StampProjection>(projection);
            stampTextureDirty_ = true;
        }
        int operation = static_cast<int>(stampSettings_.operation);
        constexpr std::array operationNames{"Replace", "Add", "Subtract", "Minimum", "Maximum"};
        if (ImGui::Combo("Operation", &operation, operationNames.data(), operationNames.size())) {
            stampSettings_.operation = static_cast<NoiseSettings::Operation>(operation);
        }
        int mask = static_cast<int>(stampSettings_.mask);
        constexpr std::array maskNames{"None", "Image alpha", "Separate image", "Brush falloff"};
        if (ImGui::Combo("Feather mask", &mask, maskNames.data(), maskNames.size())) {
            stampSettings_.mask = static_cast<StampMask>(mask);
            stampTextureDirty_ = true;
        }
        if (stampSettings_.mask == StampMask::Image) {
            ImGui::SetNextItemWidth(std::max(80.0F, ImGui::GetContentRegionAvail().x - 190.0F));
            ImGui::InputText("Mask file", &stampMaskPath_);
            if (ImGui::IsItemDeactivatedAfterEdit()) LoadStampImage(true, stampMaskPath_);
            ImGui::SameLine();
            if (ImGui::Button("Browse##mask")) {
                rasterDialogTarget_ = RasterDialogTarget::StampMask;
                rasterOpen_ = true;
            }
        }
        ImGui::BeginDisabled(stampSettings_.mask != StampMask::Falloff);
        float falloff = static_cast<float>(stampSettings_.falloffPercent);
        if (ImGui::SliderFloat("Falloff (%)", &falloff, 0.0F, 100.0F, "%.0f%%")) {
            stampSettings_.falloffPercent = falloff;
            stampTextureDirty_ = true;
        }
        ImGui::EndDisabled();
        int unit = static_cast<int>(stampUnit_);
        constexpr std::array units{"Kilometres", "Miles", "Degrees"};
        if (ImGui::Combo("Distance unit", &unit, units.data(), units.size())) {
            stampUnit_ = static_cast<StampScaleUnit>(unit);
            stampScale_ = stampSettings_.kilometresPerPixel / kilometresPerUnit(stampUnit_);
        }
        ImGui::InputDouble("Distance per pixel", &stampScale_, 0.0, 0.0, "%.6g");
        updateScale();
        if (stampSettings_.projection != StampProjection::Equirectangular) {
            float rotation = static_cast<float>(stampSettings_.clockwiseDegrees);
            if (ImGui::SliderFloat("Clockwise rotation", &rotation, -180.0F, 180.0F, "%.1f deg")) {
                stampSettings_.clockwiseDegrees = rotation;
            }
        }
        ImGui::SliderFloat("Between", &stampSettings_.rangeBetween, -32767.0F, 32767.0F,
                           "%.0f", ImGuiSliderFlags_AlwaysClamp);
        ImGui::SliderFloat("And", &stampSettings_.rangeAnd, -32767.0F, 32767.0F,
                           "%.0f", ImGuiSliderFlags_AlwaysClamp);
        if (stampSettings_.projection == StampProjection::Equirectangular) {
            ImGui::TextWrapped("Click once to stamp. Middle-drag pans; equirectangular stamps do not rotate.");
        } else {
            ImGui::TextWrapped("Click once to stamp. Middle-drag pans; Alt+wheel rotates.");
        }
        ImGui::TextWrapped("Shift+wheel changes scale; Ctrl+wheel changes falloff.");
        UpdateStampTexture();
        if (!stampError_.empty()) {
            ImGui::TextColored(ImVec4(1, 0.4F, 0.4F, 1), "%s", stampError_.c_str());
        }
    }
    ImGui::End();
    if (!open) stampActive_ = false;
}

void UIManager::ProcessPasteInput(SphericalGrid& grid, GlobeRenderer& renderer,
                                  const glm::mat4& modelMatrix, float zoom) {
    if (!pasteActive_) return;
    const auto& io = ImGui::GetIO();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        EndPaste(true, false);
        return;
    }
    if (pasteSourceSnapshot_ &&
        (grid.GetSnapshot() != pasteSourceSnapshot_ || !grid.HasActiveLayer() ||
         &grid.GetElevationLayer() != pasteSourceLayer_)) {
        editBufferError_ = "Transform cancelled because the source layer or grid changed.";
        EndPaste(true, false);
        return;
    }
    if (!editBuffer_ || editBuffer_->IsEmpty() || !grid.HasActiveLayer()) return;

    const auto projection = camera_ ? camera_->GetProjection() : ViewProjection::Orthographic;
    const auto mvp = brushMvp(io.DisplaySize, modelMatrix, zoom, projection);
    const auto centre = pickView(io.MousePos, io.DisplaySize, mvp, projection);
    const auto radius = grid.GetSnapshot()->GetOptions().planetRadius;
    const glm::dvec2 flip(pasteFlipLongitude_ ? -1.0 : 1.0,
                          pasteFlipLatitude_ ? -1.0 : 1.0);
    const auto previewHit = [&] {
        if (!centre) return false;
        const StampProjectionTransform transform(
            StampProjection::AzimuthalEquidistant, pasteCentre_, radius, pasteRotation_);
        const auto position = transform.Project(*centre);
        if (!position) return false;
        const auto sample = editBuffer_->GetSample(*position / pasteScale_ * flip);
        return sample && sample->weight > 0.0F;
    };
    const bool hit = pasteAdvanced_ && !io.WantCaptureMouse && previewHit();
    if (pasteAdvanced_ && !io.WantCaptureMouse && (hit || pastePointerDown_)) {
        SetTransformCursor();
    }
    const bool finishAdvanced = pasteAdvanced_ && !io.WantCaptureMouse && centre &&
                                ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
    if (!io.WantCaptureMouse && centre &&
        ImGui::IsMouseClicked(ImGuiMouseButton_Left) && (!pasteAdvanced_ || hit)) {
        pastePointerDown_ = true;
        pasteDragAnchor_ = *centre;
        pasteLastPointer_ = {io.MousePos.x, io.MousePos.y};
    }

    if (pasteAdvanced_ && pastePointerDown_ && !io.WantCaptureMouse &&
        ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        const glm::vec2 pointer(io.MousePos.x, io.MousePos.y);
        const auto delta = pointer - pasteLastPointer_;
        const double amount = static_cast<double>(delta.x) - delta.y;
        if (transformMode_ == TransformMode::Rotate) {
            pasteRotation_ = std::remainder(pasteRotation_ + amount * 0.5, 360.0);
        } else if (transformMode_ == TransformMode::Scale) {
            pasteScale_ = std::exp(std::clamp(std::log(pasteScale_) + amount * 0.01,
                                             std::log(0.01), std::log(100.0)));
        } else if (transformMode_ == TransformMode::Move && centre) {
            const auto axis = glm::cross(pasteDragAnchor_, *centre);
            const double sine = glm::length(axis);
            const double cosine = std::clamp(glm::dot(pasteDragAnchor_, *centre), -1.0, 1.0);
            if (sine > 1e-12) {
                const auto normal = axis / sine;
                pasteCentre_ = glm::normalize(pasteCentre_ * cosine +
                    glm::cross(normal, pasteCentre_) * sine +
                    normal * glm::dot(normal, pasteCentre_) * (1.0 - cosine));
            }
        }
        if (centre) pasteDragAnchor_ = *centre;
        pasteLastPointer_ = pointer;
    }

    const bool released = pastePointerDown_ &&
                          ImGui::IsMouseReleased(ImGuiMouseButton_Left);
    if (released && pasteAdvanced_) pastePointerDown_ = false;
    if (finishAdvanced || (released && !pasteAdvanced_)) {
        pastePointerDown_ = false;
        if (io.WantCaptureMouse || !centre) {
            if (pasteDragActive_) EndPaste(true, false);
            return;
        }

        if (pasteAdvanced_ && pasteClearsSource_ && pasteFlipTouched_ && !pasteFlipLongitude_ &&
            !pasteFlipLatitude_ && pasteRotation_ == 0.0 && pasteScale_ == 1.0 &&
            glm::length(pasteCentre_ - editBuffer_->GetCentre()) < 1e-12) {
            EndPaste(true, true);
            return;
        }

        try {
            const auto snapshot = grid.GetSnapshot();
            const StampProjectionTransform transform(
                StampProjection::AzimuthalEquidistant,
                pasteAdvanced_ ? pasteCentre_ : *centre, radius, pasteRotation_);
            std::vector<float> before;
            const auto activeValues = grid.GetElevationLayer().GetValues();
            before.assign(activeValues.begin(), activeValues.end());
            const auto activeValidity = grid.GetElevationLayer().GetValidity();
            std::vector<std::uint8_t> beforeValidity(activeValidity.begin(), activeValidity.end());
            auto afterValidity = beforeValidity;
            auto after = before;
            if (pasteClearsSource_) {
                if (pasteSourceWeights_.size() != after.size()) {
                    throw std::logic_error("The source selection no longer matches the grid.");
                }
                for (std::size_t i = 0; i < after.size(); ++i) {
                    if (!afterValidity[i]) continue;
                    const float weight = std::clamp(pasteSourceWeights_[i], 0.0F, 1.0F);
                    after[i] *= 1.0F - weight;
                }
            }
            const double sourceCentreX =
                editBuffer_->GetMinimumX() + editBuffer_->GetWidth() / 2.0;
            const double sourceCentreY =
                editBuffer_->GetMinimumY() + editBuffer_->GetHeight() / 2.0;
            std::vector<float> afterSelection(before.size(), 0.0F);
            bool placedAny = false;
            for (std::size_t i = 0; i < snapshot->GetVertices().size(); ++i) {
                const auto position = transform.Project(
                    glm::dvec3(snapshot->GetVertices()[i].position));
                if (!position) continue;
                const auto source = editBuffer_->GetSample({
                    (pasteAdvanced_ ? 0.0 : sourceCentreX) + position->x / pasteScale_ * flip.x,
                    (pasteAdvanced_ ? 0.0 : sourceCentreY) + position->y / pasteScale_ * flip.y});
                if (!source || source->weight <= 0.0F) continue;
                const double value = source->weightedValue / source->weight;
                const double weight = std::clamp(source->weight, 0.0F, 1.0F);
                if (weight <= 0.0) continue;
                placedAny = true;
                afterSelection[i] = static_cast<float>(weight);
                if (!afterValidity[i]) {
                    after[i] = static_cast<float>(value);
                    afterValidity[i] = 1;
                    continue;
                }
                after[i] = static_cast<float>(std::clamp(
                    after[i] + weight * (value - after[i]),
                    -32767.0, 32767.0));
            }
            if (!placedAny) {
                throw std::runtime_error("The paste footprint does not cover any mesh vertices.");
            }
            if (pasteAdvanced_) {
                undoStack_.Execute(std::make_unique<TransformCommand>(
                    grid, renderer, std::move(before), std::move(after),
                    pasteSourceWeights_, std::move(afterSelection),
                    std::move(beforeValidity), std::move(afterValidity)));
            } else if (before != after || beforeValidity != afterValidity) {
                undoStack_.Execute(std::make_unique<BrushStrokeCommand>(
                    grid, renderer, std::move(before), std::move(after),
                    std::move(beforeValidity), std::move(afterValidity)));
            }
            editBufferError_.clear();
            EndPaste(true, true);
            return;
        } catch (const std::exception& error) {
            editBufferError_ = std::string("Paste failed: ") + error.what();
            EndPaste(true, false);
            return;
        }
    }

    if ((!centre || io.WantCaptureMouse) && !pasteAdvanced_) return;

    try {
        const auto snapshot = grid.GetSnapshot();
        const StampProjectionTransform transform(
            StampProjection::AzimuthalEquidistant,
            pasteAdvanced_ ? pasteCentre_ : *centre, radius, pasteRotation_);
        const double width = editBuffer_->GetWidth() * pasteScale_;
        const double height = editBuffer_->GetHeight() * pasteScale_;
        UpdateEditBufferTexture();
        if (!editBufferTexture_) return;
        constexpr int subdivisions = 32;
        const double mapLongitude = camera_ ? camera_->GetMapCenterLongitude() : 0.0;
        auto* draw = ImGui::GetBackgroundDrawList();
        const auto texture = reinterpret_cast<ImTextureID>(
            static_cast<std::uintptr_t>(editBufferTexture_));
        for (int y = 0; y < subdivisions; ++y) {
            for (int x = 0; x < subdivisions; ++x) {
                const float u0 = static_cast<float>(x) / subdivisions;
                const float u1 = static_cast<float>(x + 1) / subdivisions;
                const float v0 = static_cast<float>(y) / subdivisions;
                const float v1 = static_cast<float>(y + 1) / subdivisions;
                const std::array<ImVec2, 4> uv{
                    ImVec2(pasteFlipLongitude_ ? 1.0F - u0 : u0,
                           pasteFlipLatitude_ ? 1.0F - v0 : v0),
                    ImVec2(pasteFlipLongitude_ ? 1.0F - u1 : u1,
                           pasteFlipLatitude_ ? 1.0F - v0 : v0),
                    ImVec2(pasteFlipLongitude_ ? 1.0F - u1 : u1,
                           pasteFlipLatitude_ ? 1.0F - v1 : v1),
                    ImVec2(pasteFlipLongitude_ ? 1.0F - u0 : u0,
                           pasteFlipLatitude_ ? 1.0F - v1 : v1)};
                std::array<ImVec2, 4> screen;
                bool valid = true;
                for (std::size_t i = 0; i < uv.size(); ++i) {
                    const glm::dvec2 position = flip * glm::dvec2(
                        (uv[i].x - 0.5) * width +
                            (pasteAdvanced_ ? (editBuffer_->GetMinimumX() +
                                editBuffer_->GetWidth() / 2.0) * pasteScale_ : 0.0),
                        (0.5 - uv[i].y) * height +
                            (pasteAdvanced_ ? (editBuffer_->GetMinimumY() +
                                editBuffer_->GetHeight() / 2.0) * pasteScale_ : 0.0));
                    const auto point = transform.Unproject(position);
                    bool visible = false;
                    if (!point || !projectPoint(*point, modelMatrix, mvp, io.DisplaySize,
                                                 screen[i], visible, projection, mapLongitude) ||
                        !visible) {
                        valid = false;
                        break;
                    }
                }
                if (!valid) continue;
                for (std::size_t i = 0; i < screen.size(); ++i) {
                    if (std::abs(screen[i].x - screen[(i + 1) % screen.size()].x) >
                        io.DisplaySize.x * 0.5F) valid = false;
                }
                if (valid) {
                    draw->AddImageQuad(texture, screen[0], screen[1], screen[2], screen[3],
                                       uv[0], uv[1], uv[2], uv[3]);
                }
            }
        }
    } catch (const std::exception& error) {
        editBufferError_ = error.what();
    }
}

void UIManager::RenderBrushPanel(SphericalGrid& grid, GlobeRenderer& renderer) {
    if (!brushTools_.IsActive()) {
        return;
    }
    bool open = true;
    auto& tool = brushTools_.GetSelectedTool();
    auto* scripted = dynamic_cast<ScriptedBrushTool*>(&tool);
    selectedBrushControlSeen_ = false;
    NoiseSettings* noiseCommon = scripted != nullptr &&
        scripted->GetSettings().application == BrushApplication::Noise ?
            &scripted->GetSettings() : nullptr;
    const std::string title = std::string(tool.GetName()) + "###BrushParameters";
    if (ImGui::Begin(title.c_str(), &open)) {
        const auto sliderFloat = [&](const char* label, float* value, float minimum, float maximum,
                                     const char* format, ImGuiSliderFlags flags) {
            const auto id = ImGui::GetID(label);
            const bool changed = ImGui::SliderFloat(label, value, minimum, maximum, format, flags);
            const double delta = BrushControlDelta(id);
            if (delta != 0.0) {
                *value = static_cast<float>(adjustedBrushNumber(*value, minimum, maximum, delta,
                    (flags & ImGuiSliderFlags_Logarithmic) != 0));
            }
            return changed || delta != 0.0;
        };
        const auto sliderInt = [&](const char* label, int* value, int minimum, int maximum,
                                   const char* format, ImGuiSliderFlags flags) {
            const auto id = ImGui::GetID(label);
            const bool changed = ImGui::SliderInt(label, value, minimum, maximum, format, flags);
            const double delta = BrushControlDelta(id, true);
            if (delta != 0.0) {
                *value = static_cast<int>(std::clamp(static_cast<double>(*value) + delta,
                                                     static_cast<double>(minimum), static_cast<double>(maximum)));
            }
            return changed || delta != 0.0;
        };
        if (!brushError_.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0F, 0.4F, 0.4F, 1.0F));
            ImGui::TextWrapped("Brush failed: %s", brushError_.c_str());
            ImGui::PopStyleColor();
        }
        auto& settings = brushTools_.GetSettings();
        if (noiseCommon != nullptr) {
            constexpr std::array operationNames{"Replace", "Add", "Subtract",
                                                "Minimum", "Maximum"};
            auto& operation = noiseCommon->operation;
            int selectedOperation = static_cast<int>(operation);
            if (BrushCombo("Operation", selectedOperation, operationNames.data(),
                             static_cast<int>(operationNames.size()))) {
                operation = static_cast<NoiseSettings::Operation>(selectedOperation);
            }
        }

        int unit = static_cast<int>(settings.distanceUnit);
        constexpr std::array unitNames{"Kilometres", "Miles"};
        if (BrushCombo("Distance unit", unit, unitNames.data(),
                         static_cast<int>(unitNames.size()))) {
            if (unit != static_cast<int>(settings.distanceUnit)) {
                settings.radius *= unit == static_cast<int>(BrushDistanceUnit::Miles)
                                       ? 0.621371192 : 1.609344;
                settings.distanceUnit = static_cast<BrushDistanceUnit>(unit);
            }
        }
        float radius = static_cast<float>(settings.radius);
        const auto maximumRadius =
            static_cast<float>(MaximumBrushRadius(settings.distanceUnit));
        ImGui::DragFloat("Outer radius", &radius, 1.0F, 0.1F,
                         maximumRadius, "%.1f", ImGuiSliderFlags_AlwaysClamp);
        radius = clipUiValue(radius, 0.1F, maximumRadius, 500.0F);
        settings.radius = radius;
        showRangeTooltip(0.1F, maximumRadius);
        if (noiseCommon != nullptr) {
            const double planetRadius = PlanetRadiusInUnit(*grid.GetSnapshot(), settings.distanceUnit);
            const double angularRadius = std::min(settings.radius / planetRadius,
                                                  std::numbers::pi);
            const double expectedVertices = static_cast<double>(options_.pointCount) *
                (1.0 - std::cos(angularRadius)) * 0.5;
            if (expectedVertices < 32.0) {
                ImGui::TextColored(ImVec4(1.0F, 0.72F, 0.32F, 1.0F),
                    "Only about %.0f mesh points fall inside this brush. Increase the radius "
                    "or grid density to see a noise pattern.", expectedVertices);
            } else {
                ImGui::TextDisabled("About %.0f mesh points are affected at this radius.",
                                    expectedVertices);
            }
            ImGui::TextDisabled("Noise settings affect new strokes.");
        }
        float falloff = static_cast<float>(settings.falloffPercent);
        sliderFloat("Falloff (%)", &falloff, 0.0F, 100.0F, "%.0f%%",
                           ImGuiSliderFlags_AlwaysClamp);
        falloff = clipUiValue(falloff, 0.0F, 100.0F, 25.0F);
        settings.falloffPercent = falloff;
        showRangeTooltip(0.0F, 100.0F);
        if (noiseCommon != nullptr) {
            NoiseSettings& common = *noiseCommon;
            ImGui::InputScalar("Seed", ImGuiDataType_U64, &common.seed);
            ImGui::SameLine();
            if (ImGui::Button("Randomise Seed")) {
                try {
                    std::random_device device;
                    std::seed_seq seedSequence{device(), device(), device(), device(),
                                               device(), device(), device(), device()};
                    std::mt19937_64 generator(seedSequence);
                    common.seed = generator();
                    simplexSeedError_.clear();
                } catch (const std::exception& error) {
                    simplexSeedError_ = error.what();
                }
            }
            if (!simplexSeedError_.empty()) {
                ImGui::TextWrapped("Could not randomise seed: %s", simplexSeedError_.c_str());
            }
            sliderFloat("Between", &common.rangeBetween, -32767.0F, 32767.0F,
                               "%.0f", ImGuiSliderFlags_AlwaysClamp);
            common.rangeBetween = clipUiValue(common.rangeBetween, -32767.0F, 32767.0F,
                                              -32767.0F);
            showRangeTooltip(-32767.0F, 32767.0F);
            sliderFloat("And", &common.rangeAnd, -32767.0F, 32767.0F,
                               "%.0f", ImGuiSliderFlags_AlwaysClamp);
            common.rangeAnd = clipUiValue(common.rangeAnd, -32767.0F, 32767.0F, 32767.0F);
            showRangeTooltip(-32767.0F, 32767.0F);

            ImGui::Checkbox("Domain warp", &common.domainWarpEnabled);
            if (common.domainWarpEnabled) {
                sliderFloat("Warp frequency", &common.warpFrequency, 0.01F, 64.0F,
                                   "%.2f", ImGuiSliderFlags_Logarithmic |
                                               ImGuiSliderFlags_AlwaysClamp);
                common.warpFrequency = clipUiValue(common.warpFrequency, 0.01F, 64.0F, 4.0F);
                showRangeTooltip(0.01F, 64.0F);
                sliderFloat("Warp strength", &common.warpStrength, 0.0F, 5.0F,
                                   "%.2f", ImGuiSliderFlags_AlwaysClamp);
                common.warpStrength = clipUiValue(common.warpStrength, 0.0F, 5.0F, 1.25F);
                showRangeTooltip(0.0F, 5.0F);
                sliderInt("Warp octaves", &common.warpOctaves, 1, 16,
                                 "%d", ImGuiSliderFlags_AlwaysClamp);
                common.warpOctaves = std::clamp(common.warpOctaves, 1, 16);
                showRangeTooltip(1, 16);
                sliderFloat("Warp lacunarity", &common.warpLacunarity, 1.0F, 4.0F,
                                   "%.2f", ImGuiSliderFlags_AlwaysClamp);
                common.warpLacunarity = clipUiValue(common.warpLacunarity, 1.0F, 4.0F, 2.0F);
                showRangeTooltip(1.0F, 4.0F);
                sliderFloat("Warp persistence", &common.warpPersistence, 0.0F, 1.0F,
                                   "%.2f", ImGuiSliderFlags_AlwaysClamp);
                common.warpPersistence = clipUiValue(common.warpPersistence, 0.0F, 1.0F, 0.5F);
                showRangeTooltip(0.0F, 1.0F);
                ImGui::TextDisabled("Higher strength folds the noise field more dramatically.");
            }
        }
        if (scripted == scriptedTool_) {
            RenderScriptEditor(*scripted);
        } else if (scripted != nullptr) {
            RenderScriptParameters(*scripted, false);
        }
        ImGui::BeginDisabled(!grid.HasActiveLayer() || stroke_.has_value());
        if (ImGui::Button("Fill selection")) {
            FillSelection(grid, renderer);
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip(
                "Apply once using selection feathering, ignoring radius and radial falloff.\n"
                "Without a selection, fill the active layer. Continuous brushes apply one second.\n"
                "Scripts receive distance=0 and the configured radius.");
        }
        ImGui::TextWrapped("Left-drag over the globe to apply this tool. Alt+wheel changes radius; Ctrl+wheel changes falloff. Select a slider, spin box or choice, then use Shift+wheel, the horizontal wheel or Up/Down to adjust it. Falloff sets the tapered portion of the outer radius: 0%% is a cylinder, 100%% is a cone.");
        if (tool.IsContinuous()) {
            ImGui::TextWrapped("The script runs continuously while held. The rate input is %.0f units per second, configured in File > Settings.",
                              settings.raiseLowerRate);
        } else {
            ImGui::TextWrapped("Each click or drag applies the operation once; holding the button or retracing the stroke does not build it up further.");
        }
    }
    ImGui::End();
    if (!selectedBrushControlSeen_) {
        selectedBrushControl_ = 0;
        brushControlRemainder_ = 0.0;
    }
    brushControlScroll_ = 0.0;
    if (!open) {
        brushTools_.SetActive(false);
    }
}

void UIManager::RenderSelectionPanel() {
    if (selectionMode_ == SelectionMode::None) {
        return;
    }
    bool open = true;
    const char* title = selectionMode_ == SelectionMode::Radius
                            ? "Radius Selection###SelectionOptions"
                            : "Polygon Selection###SelectionOptions";
    if (ImGui::Begin(title, &open)) {
        if (selectionMode_ == SelectionMode::Radius) {
            int unit = static_cast<int>(selectionSettings_.distanceUnit);
            constexpr std::array unitNames{"Kilometres", "Miles"};
            if (ImGui::Combo("Distance unit", &unit, unitNames.data(),
                             static_cast<int>(unitNames.size()))) {
                if (unit != static_cast<int>(selectionSettings_.distanceUnit)) {
                    selectionSettings_.radius *= unit == static_cast<int>(BrushDistanceUnit::Miles)
                                                     ? 0.621371192 : 1.609344;
                    selectionSettings_.distanceUnit = static_cast<BrushDistanceUnit>(unit);
                }
            }
            float radius = static_cast<float>(selectionSettings_.radius);
            const auto maximumRadius =
                static_cast<float>(MaximumBrushRadius(selectionSettings_.distanceUnit));
            ImGui::DragFloat("Outer radius", &radius, 1.0F, 0.1F,
                             maximumRadius, "%.1f", ImGuiSliderFlags_AlwaysClamp);
            radius = clipUiValue(radius, 0.1F, maximumRadius, 500.0F);
            selectionSettings_.radius = radius;
            showRangeTooltip(0.1F, maximumRadius);
            float falloff = static_cast<float>(selectionSettings_.falloffPercent);
            if (ImGui::SliderFloat("Falloff (%)", &falloff, 0.0F, 100.0F, "%.0f%%")) {
                selectionSettings_.falloffPercent = falloff;
            }
            ImGui::TextWrapped("Left-drag to select. Hold Shift when starting to add to the existing selection. The inner radius is fully selected; the outer edge feathers to zero.");
            ImGui::TextWrapped("Shift+wheel changes radius; Ctrl+wheel changes falloff.");
        } else {
            ImGui::TextWrapped("Click the globe to add polygon points. Hold Shift on the first point to add to the existing selection. Double-click or press Enter to finish; press Escape to cancel.");
            ImGui::Text("Points: %zu", polygonPoints_.size());
        }
    }
    ImGui::End();
    if (!open) {
        SetSelectionMode(SelectionMode::None);
    }
}

void UIManager::SetSelectionMode(SelectionMode mode) {
    selectedBrushControl_ = 0;
    brushControlScroll_ = brushControlRemainder_ = 0.0;
    EndPaste(false);
    transformMode_ = TransformMode::None;
    brushTools_.SetActive(false);
    stampActive_ = false;
    selectionMode_ = mode;
    polygonPoints_.clear();
    polygonAdditive_ = false;
}

void UIManager::RenderValueSelectionDialog(SphericalGrid& grid,
                                           GlobeRenderer& renderer) {
    if (valueSelectionOpen_) {
        valueSelectionError_.clear();
        ImGui::OpenPopup("Select By Value");
        valueSelectionOpen_ = false;
    }
    if (ImGui::BeginPopupModal("Select By Value", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        const float inputOffset = ImGui::GetCursorPosX() + ImGui::CalcTextSize("Between").x +
                                  ImGui::GetStyle().ItemSpacing.x;
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Between");
        ImGui::SameLine(inputOffset);
        ImGui::InputDouble("##LowerBound", &selectionLowerBound_, 0.0, 0.0, "%.3f");
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("and");
        ImGui::SameLine(inputOffset);
        ImGui::InputDouble("##UpperBound", &selectionUpperBound_, 0.0, 0.0, "%.3f");
        ImGui::SliderFloat("Feather (%)", &selectionFeatherPercent_, 0.0F, 100.0F, "%.0f%%");
        ImGui::TextWrapped("0%% selects the entire range with hard edges. 100%% tapers linearly from full selection at the range midpoint to zero at both bounds.");
        if (!valueSelectionError_.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0F, 0.35F, 0.3F, 1.0F));
            ImGui::TextWrapped("%s", valueSelectionError_.c_str());
            ImGui::PopStyleColor();
        }
        if (ImGui::Button("OK")) {
            try {
                if (selectionLowerBound_ > selectionUpperBound_) {
                    std::swap(selectionLowerBound_, selectionUpperBound_);
                }
                const auto snapshot = grid.GetSnapshot();
                std::vector<float> after;
                if (computeBackendPreference_ == ComputeBackendPreference::Gpu) {
                    if (!computeContext_) {
                        computeContext_ = std::make_unique<ComputeContext>();
                    }
                    const auto shaderDirectory = colorMapDirectory_.parent_path().parent_path() /
                        "shaders/compute";
                    after = computeContext_->ApplySelection(
                        SelectionComputeOperation::ByValue, snapshot,
                        selectionWeightsOf(*snapshot), selectionLowerBound_,
                        selectionUpperBound_, selectionFeatherPercent_, shaderDirectory);
                } else {
                    after = SelectByValue(*snapshot, selectionLowerBound_,
                                          selectionUpperBound_, selectionFeatherPercent_);
                }
                if (grid.HasActiveLayer()) {
                    const auto validity = grid.GetElevationLayer().GetValidity();
                    for (std::size_t i = 0; i < after.size(); ++i) {
                        if (!validity[i]) after[i] = 0.0F;
                    }
                }
                undoStack_.Execute(std::make_unique<SelectionCommand>(
                    grid, renderer, selectionWeightsOf(*snapshot), snapshot->HasSelection(),
                    std::move(after), true));
                polygonPoints_.clear();
                ImGui::CloseCurrentPopup();
            } catch (const std::exception& error) {
                valueSelectionError_ = error.what();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void UIManager::ApplyTerrainFilter(const Filter& filter, SphericalGrid& grid,
                                   GlobeRenderer& renderer) {
    const auto snapshot = grid.GetSnapshot();
    std::vector<float> before;
    before.reserve(snapshot->GetVertices().size());
    for (const auto& vertex : snapshot->GetVertices()) {
        before.push_back(vertex.elevation);
    }
    const auto validity = grid.GetElevationLayer().GetValidity();
    const auto* noise = dynamic_cast<const AbsoluteMagnitudeNoiseFilter*>(&filter);
    const bool createsData = dynamic_cast<const FillFilter*>(&filter) != nullptr ||
                             (noise != nullptr && noise->GetAmplitudeFeet() > 0.0F);
    std::vector<std::uint8_t> beforeValidity(validity.begin(), validity.end());
    auto afterValidity = beforeValidity;
    auto input = before;
    if (createsData) {
        for (std::size_t i = 0; i < input.size(); ++i) {
            if (!beforeValidity[i]) input[i] = 0.0F;
        }
    }
    const auto filterValidity = createsData ? std::span<const std::uint8_t>{} : validity;
    auto after = computeBackendPreference_ == ComputeBackendPreference::Gpu
        ? [&] {
              if (!computeContext_) {
                  computeContext_ = std::make_unique<ComputeContext>();
              }
              const auto shaderDirectory = colorMapDirectory_.parent_path().parent_path() /
                  "shaders/compute";
              return computeContext_->ApplyFilter(
                  filter, snapshot, input, shaderDirectory, filterValidity);
          }()
        : filter.Apply(*snapshot, input, filterValidity);
    for (std::size_t i = 0; i < after.size(); ++i) {
        if (!beforeValidity[i]) {
            if (createsData && (!snapshot->HasSelection() ||
                                snapshot->GetVertices()[i].selectionWeight > 0.0F)) {
                afterValidity[i] = 1;
            } else {
                after[i] = before[i];
            }
        }
    }
    if (before != after || beforeValidity != afterValidity) {
        undoStack_.Execute(std::make_unique<BrushStrokeCommand>(
            grid, renderer, std::move(before), std::move(after),
            std::move(beforeValidity), std::move(afterValidity)));
    }
}

void UIManager::RenderFillFilterDialog(SphericalGrid& grid,
                                       GlobeRenderer& renderer) {
    if (fillFilterOpen_) {
        ImGui::OpenPopup("Fill Filter");
        fillFilterOpen_ = false;
    }
    if (!ImGui::BeginPopupModal("Fill Filter", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }

    constexpr std::array operationNames{"Replace", "Raise", "Lower", "Minimum", "Maximum"};
    int operation = static_cast<int>(pendingFillSettings_.operation);
    if (ImGui::Combo("Operation", &operation, operationNames.data(),
                     static_cast<int>(operationNames.size()))) {
        pendingFillSettings_.operation = static_cast<FillOperation>(operation);
    }
    ImGui::SliderFloat("Fill value", &pendingFillSettings_.value,
                       -32767.0F, 32767.0F, "%.0f", ImGuiSliderFlags_AlwaysClamp);
    pendingFillSettings_.value = clipUiValue(
        pendingFillSettings_.value, -32767.0F, 32767.0F, 0.0F);
    showRangeTooltip(-32767.0F, 32767.0F);
    ImGui::TextWrapped("Raise adds the fill value; Lower subtracts it. Selection weights blend each operation, and no active selection affects the entire terrain.");
    if (!fillFilterError_.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0F, 0.35F, 0.3F, 1.0F));
        ImGui::TextWrapped("%s", fillFilterError_.c_str());
        ImGui::PopStyleColor();
    }
    if (ImGui::Button("Apply")) {
        try {
            auto& filter = dynamic_cast<FillFilter&>(filters_.GetFilter("Fill"));
            filter.SetSettings(pendingFillSettings_);
            ApplyTerrainFilter(filter, grid, renderer);
            fillFilterError_.clear();
            ImGui::CloseCurrentPopup();
        } catch (const std::exception& error) {
            fillFilterError_ = error.what();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        fillFilterError_.clear();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void UIManager::RenderAbsoluteMagnitudeNoiseDialog(SphericalGrid& grid, GlobeRenderer& renderer) {
    if (absoluteMagnitudeNoiseOpen_) {
        ImGui::OpenPopup("Absolute Magnitude Noise");
        absoluteMagnitudeNoiseOpen_ = false;
    }
    if (!ImGui::BeginPopupModal("Absolute Magnitude Noise", nullptr,
                                ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    ImGui::SliderFloat("Amplitude (feet)", &pendingNoiseAmplitudeFeet_, 0.0F, 500.0F,
                       "%.1f", ImGuiSliderFlags_AlwaysClamp);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 480.0F);
    ImGui::TextWrapped("Adds independent uniform random offsets from -amplitude to +amplitude, multiplied by selection feathering. No active selection affects the whole globe, including underwater terrain. Elevations are clamped to [-32767, 32767] metres.");
    if (!absoluteMagnitudeNoiseError_.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0F, 0.35F, 0.3F, 1.0F));
        ImGui::TextWrapped("%s", absoluteMagnitudeNoiseError_.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::PopTextWrapPos();
    if (ImGui::Button("Apply")) {
        try {
            auto& filter = dynamic_cast<AbsoluteMagnitudeNoiseFilter&>(
                filters_.GetFilter("Absolute Magnitude Noise"));
            filter.SetAmplitudeFeet(pendingNoiseAmplitudeFeet_);
            ApplyTerrainFilter(filter, grid, renderer);
            absoluteMagnitudeNoiseError_.clear();
            ImGui::CloseCurrentPopup();
        } catch (const std::exception& error) {
            absoluteMagnitudeNoiseError_ = error.what();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        absoluteMagnitudeNoiseError_.clear();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void UIManager::RenderOptimiseGridDialog(SphericalGrid& grid, GlobeRenderer& renderer) {
    if (optimiseGridOpen_) {
        ImGui::OpenPopup("Optimise Grid");
        optimiseGridOpen_ = false;
    }
    if (!ImGui::BeginPopupModal("Optimise Grid", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    const auto snapshot = grid.GetSnapshot();
    ImGui::SliderFloat("Spacing ratio", &pendingOptimiseRatio_, 1.0F, 16.0F, "%.1f",
                       ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 480.0F);
    ImGui::TextWrapped("Moves points from flat terrain and abyssal plains to steep terrain, keeping about the same number of points. The ratio is the average spacing between points in the flattest areas divided by that in the steepest; 1 gives uniform spacing. %s",
                       snapshot->HasSelection() ? "Only the selected region is optimised."
                                                : "With no selection, the whole grid is optimised.");
    if (!optimiseGridError_.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0F, 0.35F, 0.3F, 1.0F));
        ImGui::TextWrapped("%s", optimiseGridError_.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::PopTextWrapPos();
    if (ImGui::Button("Optimise")) {
        try {
            const auto validity = grid.HasActiveLayer() ? grid.GetElevationLayer().GetValidity()
                                                        : std::span<const std::uint8_t>{};
            StartGridOptimisation(snapshot, pendingOptimiseRatio_,
                                  std::vector<std::uint8_t>(validity.begin(), validity.end()));
            optimiseGridError_.clear();
            ImGui::CloseCurrentPopup();
        } catch (const std::exception& error) {
            optimiseGridError_ = error.what();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        optimiseGridError_.clear();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void UIManager::RenderInciseFlowDialog(SphericalGrid& grid, GlobeRenderer& renderer) {
    if (inciseFlowOpen_) {
        ImGui::OpenPopup("Incise Flow");
        inciseFlowOpen_ = false;
    }
    if (!ImGui::BeginPopupModal("Incise Flow", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    ImGui::InputDouble("Incision rate (m/pass)", &pendingInciseFlowSettings_.incisionRate, 0.0, 0.0, "%.6g");
    ImGui::InputDouble("Reference area (runoff)", &pendingInciseFlowSettings_.referenceArea, 0.0, 0.0, "%.6g");
    ImGui::InputDouble("Flow exponent (m)", &pendingInciseFlowSettings_.flowExponent, 0.0, 0.0, "%.6g");
    ImGui::InputDouble("Slope exponent (n)", &pendingInciseFlowSettings_.slopeExponent, 0.0, 0.0, "%.6g");
    ImGui::InputDouble("Precipitation (per vertex)", &pendingInciseFlowSettings_.precipitation, 0.0, 0.0, "%.6g");
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 560.0F);
    ImGui::TextWrapped("One pass: C * (A / Aref)^m * S^n. Runoff starts at the precipitation value per vertex; Aref uses the same units (vertex count when precipitation is 1). Slopes use m/km.");
    ImGui::TextWrapped("Typical m: 0.3 to 0.8; default n: 1. Reference area must be positive; other parameters must be non-negative. All parameters must be finite. Planet radius is set in File -> Planet -> Geometry.");
    ImGui::TextWrapped("Sea-level/ocean sinks and unselected outlets remain fixed. Selection weights blend incision; no selection processes the globe. Pits and flats without downhill receivers remain unchanged: run Fill basins first if needed. Results are limited to [-32767, 32767] m.");
    if (!inciseFlowError_.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0F, 0.35F, 0.3F, 1.0F));
        ImGui::TextWrapped("%s", inciseFlowError_.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::PopTextWrapPos();
    if (ImGui::Button("Apply")) {
        try {
            auto& filter = dynamic_cast<InciseFlowFilter&>(filters_.GetFilter("Incise flow"));
            filter.SetSettings(pendingInciseFlowSettings_);
            ApplyTerrainFilter(filter, grid, renderer);
            inciseFlowError_.clear();
            ImGui::CloseCurrentPopup();
        } catch (const std::exception& error) {
            inciseFlowError_ = error.what();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        inciseFlowError_.clear();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void UIManager::RenderPrecipitonDialog(SphericalGrid& grid, GlobeRenderer& renderer) {
    if (precipitonOpen_) {
        ImGui::OpenPopup("Precipiton Diffusion");
        precipitonOpen_ = false;
    }
    if (!ImGui::BeginPopupModal("Precipiton Diffusion", nullptr,
                                ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    ImGui::InputDouble("Diffusion coefficient (km/pass)",
                       &pendingPrecipitonSettings_.diffusionCoefficient, 0.0, 0.0, "%.6g");
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 560.0F);
    ImGui::TextWrapped("One simultaneous pass applies k * sum((neighbor elevation - current elevation) / great-circle distance) over each vertex's Delaunay 1-ring. Distances use the planet radius in kilometres.");
    ImGui::TextWrapped("The coefficient must be finite and non-negative. Sea-level/ocean sinks and unselected outlets remain fixed; when there are no outlets, global-minimum vertices are fixed. Selection weights blend the final diffusion, and elevations are limited to [-32767, 32767] m.");
    if (!precipitonError_.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0F, 0.35F, 0.3F, 1.0F));
        ImGui::TextWrapped("%s", precipitonError_.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::PopTextWrapPos();
    if (ImGui::Button("Apply")) {
        try {
            auto& filter = dynamic_cast<PrecipitonFilter&>(
                filters_.GetFilter("Precipiton diffusion"));
            filter.SetSettings(pendingPrecipitonSettings_);
            ApplyTerrainFilter(filter, grid, renderer);
            precipitonError_.clear();
            ImGui::CloseCurrentPopup();
        } catch (const std::exception& error) {
            precipitonError_ = error.what();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        precipitonError_.clear();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void UIManager::RenderThermalWeatheringDialog(SphericalGrid& grid, GlobeRenderer& renderer) {
    if (thermalWeatheringOpen_) {
        ImGui::OpenPopup("Thermal Weathering");
        thermalWeatheringOpen_ = false;
    }
    if (!ImGui::BeginPopupModal("Thermal Weathering", nullptr,
                                ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    ImGui::InputDouble("Angle of repose (degrees)",
                       &pendingThermalWeatheringSettings_.angleOfReposeDegrees,
                       0.0, 0.0, "%.6g");
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 560.0F);
    ImGui::TextWrapped("One simultaneous pass transfers half the excess height across each Delaunay edge whose slope exceeds tan(theta): 0.5 * (high - low - distance * tan(theta)). Distances are great-circle kilometres and elevations are metres.");
    ImGui::TextWrapped("The angle must be finite and in [0, 90) degrees; typical values are 30 to 40 degrees. Sea-level/ocean sinks and unselected outlets remain fixed. Selection weights blend the final displacement, and elevations are limited to [-32767, 32767] m.");
    if (!thermalWeatheringError_.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0F, 0.35F, 0.3F, 1.0F));
        ImGui::TextWrapped("%s", thermalWeatheringError_.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::PopTextWrapPos();
    if (ImGui::Button("Apply")) {
        try {
            auto& filter = dynamic_cast<ThermalWeatheringFilter&>(
                filters_.GetFilter("Thermal weathering"));
            filter.SetSettings(pendingThermalWeatheringSettings_);
            ApplyTerrainFilter(filter, grid, renderer);
            thermalWeatheringError_.clear();
            ImGui::CloseCurrentPopup();
        } catch (const std::exception& error) {
            thermalWeatheringError_ = error.what();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        thermalWeatheringError_.clear();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void UIManager::RenderGlacialErosionDialog(SphericalGrid& grid, GlobeRenderer& renderer) {
    if (glacialErosionOpen_) {
        ImGui::OpenPopup("Glacial Erosion");
        glacialErosionOpen_ = false;
    }
    if (!ImGui::BeginPopupModal("Glacial Erosion", nullptr,
                                ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    const auto restorePreview = [&] {
        if (glacialPreviewBefore_) {
            grid.SetElevations(*glacialPreviewBefore_);
            renderer.UpdateLayerElevations(
                grid.GetElevationLayer(), *glacialPreviewBefore_);
            glacialPreviewBefore_.reset();
            glacialPreviewAfter_.reset();
        }
        glacialPreviewSnapshot_.reset();
    };
    bool settingsChanged = false;
    settingsChanged |= ImGui::InputDouble("Equator ELA (m)",
        &pendingGlacialErosionSettings_.equilibriumLineAltitude, 0.0, 0.0, "%.6g");
    settingsChanged |= ImGui::InputDouble("ELA drop per latitude degree (m)",
        &pendingGlacialErosionSettings_.elaLatitudeGradient, 0.0, 0.0, "%.6g");
    settingsChanged |= ImGui::InputDouble("Accumulation rate", &pendingGlacialErosionSettings_.accumulationRate,
        0.0, 0.0, "%.6g");
    settingsChanged |= ImGui::InputDouble("Ablation rate", &pendingGlacialErosionSettings_.ablationRate,
        0.0, 0.0, "%.6g");
    settingsChanged |= ImGui::InputDouble("Initial ice thickness (m)",
        &pendingGlacialErosionSettings_.initialIceThickness, 0.0, 0.0, "%.6g");
    settingsChanged |= ImGui::InputDouble("Duration (years)", &pendingGlacialErosionSettings_.durationYears,
        0.0, 0.0, "%.6g");
    settingsChanged |= ImGui::InputDouble("Glacial erodibility (Kg)",
        &pendingGlacialErosionSettings_.glacialErodibility, 0.0, 0.0, "%.6g");
    settingsChanged |= ImGui::InputDouble("Ice viscosity factor (Bg)",
        &pendingGlacialErosionSettings_.iceViscosityFactor, 0.0, 0.0, "%.6g");
    settingsChanged |= ImGui::InputDouble("Ice thickness exponent (a)",
        &pendingGlacialErosionSettings_.thicknessExponent, 0.0, 0.0, "%.6g");
    settingsChanged |= ImGui::InputDouble("Velocity exponent (b)",
        &pendingGlacialErosionSettings_.velocityExponent, 0.0, 0.0, "%.6g");
    settingsChanged |= ImGui::InputDouble("Trough half-width (km)",
        &pendingGlacialErosionSettings_.troughHalfWidth, 0.0, 0.0, "%.6g");
    if (settingsChanged) {
        restorePreview();
    }
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 600.0F);
    ImGui::TextWrapped("Preview runs the multi-pass glacial simulation against the current terrain. It computes latitude-dependent ELA and mass balance, routes ice down lower 1-ring neighbors, applies Glen-law erosion, spreads trough erosion with normalized parabolic weights, and includes isostatic depression using ice/mantle densities 917/3300.");
    ImGui::TextWrapped("All rates, thicknesses, exponents, and duration must be finite and non-negative; trough width must be finite and positive. Sea-level/ocean sinks and unselected outlets remain fixed; selection weights blend the final displacement. Updated elevations are limited to [-32767, 32767] m.");
    if (!glacialErosionError_.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0F, 0.35F, 0.3F, 1.0F));
        ImGui::TextWrapped("%s", glacialErosionError_.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::PopTextWrapPos();
    if (ImGui::Button("Preview")) {
        try {
            auto& filter = dynamic_cast<GlacialErosionFilter&>(
                filters_.GetFilter("Glacial erosion"));
            filter.SetSettings(pendingGlacialErosionSettings_);
            std::vector<float> before;
            if (glacialPreviewBefore_) {
                before = *glacialPreviewBefore_;
            } else {
                const auto snapshot = grid.GetSnapshot();
                before.reserve(snapshot->GetVertices().size());
                for (const auto& vertex : snapshot->GetVertices()) {
                    before.push_back(vertex.elevation);
                }
            }
            auto snapshot = glacialPreviewSnapshot_;
            if (!snapshot) {
                snapshot = std::make_shared<SphericalGridSnapshot>(
                    *grid.GetSnapshot(), before);
            }
            std::vector<float> after;
            const auto validity = grid.GetElevationLayer().GetValidity();
            if (computeBackendPreference_ == ComputeBackendPreference::Gpu) {
                if (!computeContext_) {
                    computeContext_ = std::make_unique<ComputeContext>();
                }
                const auto shaderDirectory =
                    colorMapDirectory_.parent_path().parent_path() / "shaders/compute";
                after = computeContext_->ApplyFilter(filter, snapshot, before, shaderDirectory, validity);
            } else {
                after = filter.Apply(*snapshot, before, validity);
            }
            for (std::size_t i = 0; i < after.size(); ++i) {
                if (!validity[i]) after[i] = before[i];
            }
            glacialPreviewBefore_ = std::move(before);
            glacialPreviewAfter_ = std::move(after);
            glacialPreviewSnapshot_ = std::move(snapshot);
            grid.SetElevations(*glacialPreviewAfter_);
            renderer.UpdateLayerElevations(
                grid.GetElevationLayer(), *glacialPreviewAfter_);
            glacialErosionError_.clear();
        } catch (const std::exception& error) {
            glacialErosionError_ = error.what();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Apply")) {
        try {
            auto& filter = dynamic_cast<GlacialErosionFilter&>(
                filters_.GetFilter("Glacial erosion"));
            filter.SetSettings(pendingGlacialErosionSettings_);
            if (glacialPreviewBefore_ && glacialPreviewAfter_) {
                if (*glacialPreviewBefore_ != *glacialPreviewAfter_) {
                    undoStack_.Execute(std::make_unique<TerrainFilterCommand>(
                        grid, renderer, *glacialPreviewBefore_, *glacialPreviewAfter_));
                }
                glacialPreviewBefore_.reset();
                glacialPreviewAfter_.reset();
                glacialPreviewSnapshot_.reset();
            } else {
                ApplyTerrainFilter(filter, grid, renderer);
            }
            glacialErosionError_.clear();
            ImGui::CloseCurrentPopup();
        } catch (const std::exception& error) {
            glacialErosionError_ = error.what();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        restorePreview();
        glacialErosionError_.clear();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void UIManager::RenderCratonicGroovingDialog(SphericalGrid& grid, GlobeRenderer& renderer) {
    if (cratonicGroovingOpen_) {
        ImGui::OpenPopup("Cratonic Directional Grooving");
        cratonicGroovingOpen_ = false;
    }
    if (!ImGui::BeginPopupModal("Cratonic Directional Grooving", nullptr,
                                ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    ImGui::InputDouble("Ice flow X", &pendingCratonicGroovingSettings_.iceFlowDirection.x,
                       0.0, 0.0, "%.6g");
    ImGui::InputDouble("Ice flow Y", &pendingCratonicGroovingSettings_.iceFlowDirection.y,
                       0.0, 0.0, "%.6g");
    ImGui::InputDouble("Ice flow Z", &pendingCratonicGroovingSettings_.iceFlowDirection.z,
                       0.0, 0.0, "%.6g");
    ImGui::InputDouble("Erodibility weight",
                       &pendingCratonicGroovingSettings_.erodibility, 0.0, 0.0, "%.6g");
    ImGui::InputDouble("Groove coefficient (m)",
                       &pendingCratonicGroovingSettings_.grooveCoefficient,
                       0.0, 0.0, "%.6g");
    ImGui::InputDouble("Anisotropy multiplier",
                       &pendingCratonicGroovingSettings_.anisotropy, 0.0, 0.0, "%.6g");
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 560.0F);
    ImGui::TextWrapped("One pass applies the spec's directional incision using the mean absolute flow-parallel distance over each vertex's 1-ring. The flow vector is projected onto the local tangent plane; erodibility is the configured W(v) weight.");
    if (!cratonicGroovingError_.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0F, 0.35F, 0.3F, 1.0F));
        ImGui::TextWrapped("%s", cratonicGroovingError_.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::PopTextWrapPos();
    if (ImGui::Button("Apply")) {
        try {
            auto& filter = dynamic_cast<CratonicGroovingFilter&>(
                filters_.GetFilter("Cratonic directional grooving"));
            filter.SetSettings(pendingCratonicGroovingSettings_);
            ApplyTerrainFilter(filter, grid, renderer);
            cratonicGroovingError_.clear();
            ImGui::CloseCurrentPopup();
        } catch (const std::exception& error) {
            cratonicGroovingError_ = error.what();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        cratonicGroovingError_.clear();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void UIManager::RenderCratonicScourDialog(SphericalGrid& grid, GlobeRenderer& renderer) {
    if (cratonicScourOpen_) {
        ImGui::OpenPopup("Cratonic Scour and Planation");
        cratonicScourOpen_ = false;
    }
    if (!ImGui::BeginPopupModal("Cratonic Scour and Planation", nullptr,
                                ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    ImGui::InputDouble("Ice flow X", &pendingCratonicScourSettings_.iceFlowDirection.x,
                       0.0, 0.0, "%.6g");
    ImGui::InputDouble("Ice flow Y", &pendingCratonicScourSettings_.iceFlowDirection.y,
                       0.0, 0.0, "%.6g");
    ImGui::InputDouble("Ice flow Z", &pendingCratonicScourSettings_.iceFlowDirection.z,
                       0.0, 0.0, "%.6g");
    ImGui::InputDouble("Erodibility weight",
                       &pendingCratonicScourSettings_.erodibility, 0.0, 0.0, "%.6g");
    ImGui::InputDouble("Stoss abrasion coefficient",
                       &pendingCratonicScourSettings_.stossAbrasionCoefficient,
                       0.0, 0.0, "%.6g");
    ImGui::InputDouble("Lee plucking rate",
                       &pendingCratonicScourSettings_.pluckingRate, 0.0, 0.0, "%.6g");
    ImGui::InputDouble("Craton elevation (m)",
                       &pendingCratonicScourSettings_.cratonElevation, 0.0, 0.0, "%.6g");
    ImGui::InputDouble("Planation attenuation (1/m)",
                       &pendingCratonicScourSettings_.planationAttenuation,
                       0.0, 0.0, "%.6g");
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 560.0F);
    ImGui::TextWrapped("One pass estimates the local tangent-plane elevation gradient, applies stoss-side Laplacian abrasion or lee-side plucking, then attenuates elevations above the craton baseline.");
    if (!cratonicScourError_.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0F, 0.35F, 0.3F, 1.0F));
        ImGui::TextWrapped("%s", cratonicScourError_.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::PopTextWrapPos();
    if (ImGui::Button("Apply")) {
        try {
            auto& filter = dynamic_cast<CratonicScourFilter&>(
                filters_.GetFilter("Cratonic scour and planation"));
            filter.SetSettings(pendingCratonicScourSettings_);
            ApplyTerrainFilter(filter, grid, renderer);
            cratonicScourError_.clear();
            ImGui::CloseCurrentPopup();
        } catch (const std::exception& error) {
            cratonicScourError_ = error.what();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        cratonicScourError_.clear();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void UIManager::ApplyActiveLayerColorMaps(SphericalGrid& grid, GlobeRenderer& renderer) {
    if (!grid.HasActiveLayer()) {
        renderer.ClearLayerStack();
        return;
    }
    if (colorMapDirectory_.empty()) {
        renderer.UpdateElevations(grid.GetSnapshot()->GetVertices());
        return;
    }
    const auto& layer = grid.GetElevationLayer();
    renderer.SetColorMap(GetColorMap(std::string(layer.GetColorMap())));
    renderer.SetSelectionColorMap(GetColorMap(std::string(layer.GetSelectionColorMap())));
    colorMapName_ = layer.GetColorMap();
    selectionColorMapName_ = layer.GetSelectionColorMap();
}

const ColorMap& UIManager::GetColorMap(const std::string& name) {
    const auto found = colorMapCache_.find(name);
    if (found != colorMapCache_.end()) {
        return found->second;
    }
    auto [inserted, wasInserted] = colorMapCache_.emplace(
        name, ColorMap::Load(colorMapDirectory_ / name));
    (void)wasInserted;
    return inserted->second;
}

void UIManager::OpenLayerProperties(ElevationLayer& layer) {
    propertiesLayerIdentity_ = layer.GetIdentity();
    propertiesNameEditing_ = false;
    propertiesLayerNameBuffer_ = layer.GetName();
    layerError_.clear();
    layerPropertiesOpen_ = true;
}

void UIManager::RenameLayer(SphericalGrid& grid, ElevationLayer& layer,
                            const std::string& name) {
    const std::string oldName(layer.GetName());
    grid.RenameLayer(oldName, name);
    if (selectedLayerNames_.erase(oldName) != 0) {
        selectedLayerNames_.insert(name);
    }
    if (layerSelectionAnchor_ && *layerSelectionAnchor_ == oldName) {
        layerSelectionAnchor_ = name;
    }
    layerError_.clear();
}

void UIManager::RenderLayerDisplayControls(ElevationLayer& layer, SphericalGrid& grid,
                                           GlobeRenderer& renderer, float width) {
    const float labelWidth = ImGui::CalcTextSize("Selected colour map").x;
    const float controlWidth = std::max(1.0F, width - labelWidth -
                                               ImGui::GetStyle().ItemSpacing.x);
    const auto label = [&](const char* text) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(text);
        ImGui::SameLine(0.0F, labelWidth - ImGui::CalcTextSize(text).x +
                                  ImGui::GetStyle().ItemSpacing.x);
    };
    float opacity = layer.GetOpacity() * 100.0F;
    label("Opacity");
    ImGui::SetNextItemWidth(controlWidth);
    if (ImGui::SliderFloat("##Opacity", &opacity, 0.0F, 100.0F, "%.0f%%")) {
        layer.SetOpacity(std::clamp(opacity / 100.0F, 0.0F, 1.0F));
    }

    label("Selected colour map");
    ImGui::SetNextItemWidth(controlWidth);
    const std::string selectedMap(layer.GetColorMap());
    if (ImGui::BeginCombo("##SelectedColourMap", nullptr, ImGuiComboFlags_CustomPreview)) {
        try {
            std::vector<std::filesystem::path> maps;
            if (!colorMapDirectory_.empty()) {
                for (const auto& entry : std::filesystem::directory_iterator(colorMapDirectory_)) {
                    if (entry.is_regular_file() && entry.path().extension() == ".map") {
                        maps.push_back(entry.path());
                    }
                }
            }
            std::sort(maps.begin(), maps.end());
            for (const auto& path : maps) {
                const std::string name = path.filename().string();
                if (ImGui::Selectable(name.c_str(), name == selectedMap)) {
                    GetColorMap(name);
                    layer.SetColorMap(name);
                    if (grid.HasActiveLayer() && &layer == &grid.GetElevationLayer()) {
                        ApplyActiveLayerColorMaps(grid, renderer);
                    }
                    layerError_.clear();
                }
            }
        } catch (const std::exception& error) {
            layerError_ = error.what();
        }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("%s", std::string(layer.GetColorMap()).c_str());
    }
    if (ImGui::BeginComboPreview()) {
        if (!colorMapDirectory_.empty()) {
            try {
                const auto stops = GetColorMap(std::string(layer.GetColorMap())).GetStops();
                const ImVec2 min = ImGui::GetCursorScreenPos();
                const ImRect preview = ImGui::GetCurrentContext()->ComboPreviewData.PreviewRect;
                const ImVec2 max(preview.Max.x - ImGui::GetStyle().FramePadding.x,
                                 preview.Max.y - ImGui::GetStyle().FramePadding.y);
                const float gradientWidth = std::max(0.0F, max.x - min.x);
                const auto color = [](const glm::vec4& stop) {
                    return ImGui::GetColorU32(ImVec4(stop.y, stop.z, stop.w, 1.0F));
                };
                for (std::size_t i = 1; i < stops.size(); ++i) {
                    const float left = min.x + gradientWidth * (stops[i - 1].x + 32767.0F) /
                                                   65534.0F;
                    const float right = min.x + gradientWidth * (stops[i].x + 32767.0F) /
                                                    65534.0F;
                    ImGui::GetWindowDrawList()->AddRectFilledMultiColor(
                        ImVec2(left, min.y), ImVec2(right, max.y),
                        color(stops[i - 1]), color(stops[i]), color(stops[i]),
                        color(stops[i - 1]));
                }
            } catch (const std::exception& error) {
                layerError_ = error.what();
            }
        }
        ImGui::EndComboPreview();
    }

    constexpr std::array names{"Replace", "Add", "Subtract", "Minimum", "Maximum",
                               "Multiply", "Custom"};
    constexpr std::array modes{LayerBlendMode::Overlay, LayerBlendMode::Add,
                               LayerBlendMode::Subtract, LayerBlendMode::Minimum,
                               LayerBlendMode::Maximum, LayerBlendMode::Multiply,
                               LayerBlendMode::Custom};
    const auto current = std::find(modes.begin(), modes.end(), layer.GetBlendMode());
    const auto index = static_cast<std::size_t>(std::distance(modes.begin(), current));
    const float buttonWidth = ImGui::CalcTextSize("...").x + 2.0F * ImGui::GetStyle().FramePadding.x;
    label("Blend mode");
    ImGui::SetNextItemWidth(std::max(1.0F, controlWidth - buttonWidth -
                                            ImGui::GetStyle().ItemSpacing.x));
    if (ImGui::BeginCombo("##BlendMode", names.at(index))) {
        for (std::size_t i = 0; i < modes.size(); ++i) {
            if (ImGui::Selectable(names[i], i == index)) {
                layer.SetBlendMode(modes[i]);
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(layer.GetBlendMode() != LayerBlendMode::Custom);
    ImGui::Button("...");
    ImGui::EndDisabled();
}

void UIManager::RenderLayerPanel(SphericalGrid& grid, GlobeRenderer& renderer) {
    std::erase_if(histogramCache_, [&](const auto& entry) {
        return std::none_of(grid.GetLayers().begin(), grid.GetLayers().end(),
            [&](const auto& layer) { return layer.get() == entry.first; });
    });
    const auto colorMaps = [&]() {
        std::vector<std::filesystem::path> maps;
        if (colorMapDirectory_.empty()) {
            return maps;
        }
        try {
            for (const auto& entry : std::filesystem::directory_iterator(colorMapDirectory_)) {
                if (entry.is_regular_file() && entry.path().extension() == ".map") {
                    maps.push_back(entry.path());
                }
            }
        } catch (const std::exception& error) {
            layerError_ = error.what();
        }
        std::sort(maps.begin(), maps.end());
        return maps;
    };
    if (ImGui::Begin("Layers")) {
        if (layerDialogOpen_) {
            std::fill(newLayerName_.begin(), newLayerName_.end(), '\0');
            const std::string defaultName = "Elevation " +
                                            std::to_string(grid.GetLayers().size() + 1);
            std::copy_n(defaultName.c_str(),
                        std::min(defaultName.size(), newLayerName_.size() - 1),
                        newLayerName_.begin());
            const auto& templateLayer = grid.HasActiveLayer()
                                            ? grid.GetElevationLayer()
                                            : *grid.GetLayers().front();
            newLayerColorMap_ = std::string(templateLayer.GetColorMap());
            newLayerSelectionColorMap_ = std::string(templateLayer.GetSelectionColorMap());
            ImGui::OpenPopup("New Layer");
            layerDialogOpen_ = false;
        }
        if (deleteLayerDialogOpen_) {
            ImGui::OpenPopup("Delete Layer");
            deleteLayerDialogOpen_ = false;
        }
        if (ImGui::Button("New layer")) {
            layerError_.clear();
            layerDialogOpen_ = true;
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(!grid.HasActiveLayer());
        if (ImGui::Button("Duplicate")) {
            try {
                if (stroke_ || selectionStroke_) {
                    throw std::logic_error(
                        "Finish the current stroke before duplicating a layer.");
                }
                grid.DuplicateLayer(grid.GetActiveLayer().GetName());
                selectedLayerNames_.clear();
                undoStack_.Clear();
                ApplyActiveLayerColorMaps(grid, renderer);
                renderer.UpdateSelection(grid.GetSnapshot()->GetVertices(),
                                         grid.GetSnapshot()->HasSelection());
                nameEditLayer_ = nullptr;
                layerError_.clear();
            } catch (const std::exception& error) {
                layerError_ = error.what();
            }
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(grid.GetLayers().size() <= 1 || !grid.HasActiveLayer());
        if (ImGui::Button("Delete layer")) {
            pendingLayerDeletions_.clear();
            if (!selectedLayerNames_.empty()) {
                for (const auto& layer : grid.GetLayers()) {
                    const std::string name(layer->GetName());
                    if (selectedLayerNames_.count(name) &&
                        pendingLayerDeletions_.size() < grid.GetLayers().size() - 1) {
                        pendingLayerDeletions_.push_back(name);
                    }
                }
            }
            if (pendingLayerDeletions_.empty()) {
                pendingLayerDeletions_.push_back(
                    std::string(grid.GetActiveLayer().GetName()));
            }
            deleteLayerDialogOpen_ = true;
        }
        ImGui::EndDisabled();
        if (!layerError_.empty()) {
            ImGui::TextWrapped("%s", layerError_.c_str());
        }

        bool reordered = false;
        bool openLayerOperations = false;
        for (std::size_t index = 0; index < grid.GetLayers().size(); ++index) {
            auto& layer = *grid.GetLayers()[index];
            ImGui::PushID(static_cast<int>(index));
            const ImVec2 cardMin = ImGui::GetCursorScreenPos();
            const float cardWidth = ImGui::GetContentRegionAvail().x;
            const float padding = std::max(6.0F, ImGui::GetStyle().FramePadding.x);
            ImGui::Indent(padding);
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + padding);
            ImGui::BeginGroup();
            const bool isActive = grid.HasActiveLayer() &&
                                  grid.GetActiveLayer().GetName() == layer.GetName();
            bool visible = layer.IsVisible();
            if (ImGui::Checkbox("##visible", &visible)) {
                if (isActive && !visible) {
                    if (stroke_ || selectionStroke_) {
                        layerError_ = "Finish the current stroke before hiding the active layer.";
                    } else {
                        grid.SetLayerVisible(layer.GetName(), false);
                        brushTools_.SetActive(false);
                        stampActive_ = false;
                        undoStack_.Clear();
                    }
                } else {
                    grid.SetLayerVisible(layer.GetName(), visible);
                }
            }
            ImGui::SameLine();
            const std::string activeLabel =
                propertiesNameEditing_ && propertiesLayerIdentity_ == layer.GetIdentity()
                    ? propertiesLayerNameBuffer_
                    : std::string(layer.GetName());
            const ImGuiIO& io = ImGui::GetIO();
            const bool nameEditing = nameEditLayer_ == &layer;
            const float nameWidth = std::max(
                1.0F, cardMin.x + cardWidth - padding - ImGui::GetCursorScreenPos().x -
                          ImGui::GetStyle().ItemSpacing.x * 0.5F);
            if (nameEditing) {
                ImGui::SetNextItemWidth(nameWidth);
                if (focusLayerName_) {
                    ImGui::SetKeyboardFocusHere();
                    focusLayerName_ = false;
                }
                ImGui::InputText("##LayerName", &layerNameBuffer_);
                if (ImGui::IsItemDeactivated()) {
                    if (ImGui::IsItemDeactivatedAfterEdit()) {
                        try {
                            RenameLayer(grid, layer, layerNameBuffer_);
                        } catch (const std::exception& error) {
                            layerError_ = error.what();
                        }
                    }
                    nameEditLayer_ = nullptr;
                }
            } else {
                const ImVec2 namePos = ImGui::GetCursorScreenPos();
                const bool clicked = ImGui::Selectable("##layer", isActive, 0,
                                                       ImVec2(nameWidth, 0.0F));
                const ImVec4 clip(namePos.x, namePos.y, namePos.x + nameWidth,
                                  namePos.y + ImGui::GetTextLineHeight());
                ImGui::GetWindowDrawList()->AddText(nullptr, 0.0F, namePos,
                                                   ImGui::GetColorU32(ImGuiCol_Text),
                                                   activeLabel.data(),
                                                   activeLabel.data() + activeLabel.size(),
                                                   0.0F, &clip);
                if (ImGui::GetCurrentContext()->LogEnabled) {
                    ImGui::LogRenderedText(&namePos, activeLabel.data(),
                                           activeLabel.data() + activeLabel.size());
                }
                if (clicked) {
                    const std::string name(layer.GetName());
                    if (io.KeyCtrl) {
                        if (selectedLayerNames_.count(name)) {
                            selectedLayerNames_.erase(name);
                        } else {
                            selectedLayerNames_.insert(name);
                            if (!layerSelectionAnchor_) {
                                layerSelectionAnchor_ = name;
                            }
                        }
                    } else if (io.KeyShift && layerSelectionAnchor_) {
                        selectedLayerNames_.clear();
                        bool selecting = false;
                        for (const auto& candidate : grid.GetLayers()) {
                            const std::string candidateName(candidate->GetName());
                            if (candidateName == *layerSelectionAnchor_ ||
                                candidateName == name) {
                                selectedLayerNames_.insert(candidateName);
                                selecting = !selecting;
                            } else if (selecting) {
                                selectedLayerNames_.insert(candidateName);
                            }
                        }
                    } else {
                        selectedLayerNames_.clear();
                        selectedLayerNames_.insert(name);
                        layerSelectionAnchor_ = name;
                    }
                    if (!isActive && !io.KeyCtrl) {
                        try {
                            if (stroke_ || selectionStroke_) {
                                throw std::logic_error(
                                    "Finish the current stroke before switching layers.");
                            }
                            undoStack_.Clear();
                            grid.SetActiveLayer(layer.GetName());
                            ApplyActiveLayerColorMaps(grid, renderer);
                            renderer.UpdateSelection(grid.GetSnapshot()->GetVertices(),
                                                     grid.GetSnapshot()->HasSelection());
                            layerError_.clear();
                        } catch (const std::exception& error) {
                            layerError_ = error.what();
                        }
                    }
                }
            }
            if (!nameEditing && ImGui::IsItemHovered() &&
                ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                nameEditLayer_ = &layer;
                layerNameBuffer_ = layer.GetName();
                focusLayerName_ = true;
            }
            if (ImGui::BeginDragDropSource()) {
                const std::string payload(layer.GetName());
                ImGui::SetDragDropPayload("OSWALD_LAYER", payload.c_str(), payload.size() + 1);
                ImGui::TextUnformatted(payload.c_str());
                ImGui::EndDragDropSource();
            }
            if (ImGui::BeginDragDropTarget()) {
                if (const auto* payload = ImGui::AcceptDragDropPayload("OSWALD_LAYER")) {
                    const std::string source(static_cast<const char*>(payload->Data));
                    try {
                        grid.MoveLayer(source, index);
                        reordered = true;
                    } catch (const std::exception& error) {
                        layerError_ = error.what();
                    }
                }
                ImGui::EndDragDropTarget();
            }
            ImGui::Text("Type: Elevation (Raster)");
            RenderLayerDisplayControls(layer, grid, renderer,
                                       std::max(1.0F, cardMin.x + cardWidth - padding -
                                                        ImGui::GetCursorScreenPos().x));
            ImGui::EndGroup();
            const ImVec2 cardMax(cardMin.x + cardWidth, ImGui::GetItemRectMax().y + padding);
            const bool activeBorder = grid.HasActiveLayer() &&
                                      &grid.GetElevationLayer() == &layer;
            ImGui::GetWindowDrawList()->AddRect(cardMin, cardMax,
                                                activeBorder
                                                    ? ImGui::GetColorU32(ImVec4(1, 1, 1, 1))
                                                    : ImGui::GetColorU32(ImGuiCol_TextDisabled),
                                                ImGui::GetStyle().FrameRounding, 0, 2.0F);
            if (ImGui::IsWindowHovered() &&
                ImGui::IsMouseHoveringRect(cardMin, cardMax) &&
                ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                selectedLayerNames_.clear();
                selectedLayerNames_.insert(std::string(layer.GetName()));
                openLayerOperations = true;
            }
            ImGui::Unindent(padding);
            ImGui::SetCursorScreenPos(ImVec2(cardMin.x, cardMax.y));
            ImGui::Dummy(ImVec2(cardWidth, 0.0F));
            ImGui::PopID();
            if (reordered) {
                break;
            }
        }
        if (openLayerOperations) ImGui::OpenPopup("Layer Operations");
        if (ImGui::BeginPopup("Layer Operations")) {
            if (ImGui::MenuItem("Properties", nullptr, false,
                                !selectedLayerNames_.empty())) {
                for (const auto& layer : grid.GetLayers()) {
                    if (selectedLayerNames_.count(std::string(layer->GetName())) != 0) {
                        OpenLayerProperties(*layer);
                        break;
                    }
                }
            }
            if (ImGui::MenuItem("Duplicate Layer")) {
                try {
                    if (stroke_ || selectionStroke_) {
                        throw std::logic_error(
                            "Finish the current stroke before duplicating a layer.");
                    }
                    if (!selectedLayerNames_.empty()) {
                        grid.DuplicateLayer(*selectedLayerNames_.begin());
                        undoStack_.Clear();
                        ApplyActiveLayerColorMaps(grid, renderer);
                        renderer.UpdateSelection(grid.GetSnapshot()->GetVertices(),
                                                 grid.GetSnapshot()->HasSelection());
                        nameEditLayer_ = nullptr;
                        selectedLayerNames_.clear();
                    }
                    layerError_.clear();
                } catch (const std::exception& error) {
                    layerError_ = error.what();
                }
            }
            bool mergeDownEnabled = false;
            if (grid.HasActiveLayer()) {
                for (std::size_t index = 0; index + 1 < grid.GetLayers().size(); ++index) {
                    if (grid.GetLayers()[index].get() == &grid.GetElevationLayer() &&
                        grid.GetLayers()[index]->GetType() ==
                            grid.GetLayers()[index + 1]->GetType()) {
                        mergeDownEnabled = true;
                        break;
                    }
                }
            }
            if (ImGui::MenuItem("Merge down", nullptr, false,
                                mergeDownEnabled && !stroke_ && !selectionStroke_)) {
                try {
                    undoStack_.Execute(std::make_unique<MergeDownCommand>(grid, renderer));
                    selectedLayerNames_.clear();
                    nameEditLayer_ = nullptr;
                    SyncLayerStack(grid, renderer);
                    renderer.UpdateSelection(grid.GetSnapshot()->GetVertices(),
                                             grid.GetSnapshot()->HasSelection());
                    layerError_.clear();
                } catch (const std::exception& error) {
                    layerError_ = error.what();
                }
            }
            if (ImGui::MenuItem("Export layer...", nullptr, false,
                                !selectedLayerNames_.empty() && !stroke_ && !selectionStroke_ &&
                                !pasteActive_)) {
                try {
                    const auto& name = *selectedLayerNames_.begin();
                    if (!grid.HasActiveLayer() || grid.GetActiveLayer().GetName() != name) {
                        grid.SetActiveLayer(name);
                        undoStack_.Clear();
                        ApplyActiveLayerColorMaps(grid, renderer);
                        renderer.UpdateSelection(grid.GetSnapshot()->GetVertices(),
                                                 grid.GetSnapshot()->HasSelection());
                    }
                    BeginProjectDialog(ProjectAction::ExportLayer);
                    layerError_.clear();
                } catch (const std::exception& error) {
                    layerError_ = error.what();
                }
            }
            if (ImGui::MenuItem("Delete Layer",
                                nullptr, false,
                                grid.GetLayers().size() > 1)) {
                pendingLayerDeletions_.clear();
                for (const auto& layer : grid.GetLayers()) {
                    const std::string name(layer->GetName());
                    if (selectedLayerNames_.count(name) &&
                        pendingLayerDeletions_.size() < grid.GetLayers().size() - 1) {
                        pendingLayerDeletions_.push_back(name);
                    }
                }
                if (pendingLayerDeletions_.empty() && grid.HasActiveLayer()) {
                    pendingLayerDeletions_.push_back(
                        std::string(grid.GetActiveLayer().GetName()));
                }
                deleteLayerDialogOpen_ = true;
            }
            ImGui::EndPopup();
        }
    }

    if (layerPropertiesOpen_) {
        ImGui::OpenPopup("Layer Properties");
        layerPropertiesOpen_ = false;
    }
    if (ImGui::BeginPopupModal("Layer Properties", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ElevationLayer* propertiesLayer = nullptr;
        for (const auto& candidate : grid.GetLayers()) {
            if (candidate->GetIdentity() == propertiesLayerIdentity_) {
                propertiesLayer = candidate.get();
                break;
            }
        }
        if (propertiesLayer == nullptr) {
            ImGui::TextDisabled("The selected layer is no longer available.");
        } else {
            if (!propertiesNameEditing_) {
                propertiesLayerNameBuffer_ = propertiesLayer->GetName();
            }
            ImGui::InputText("Layer Name", &propertiesLayerNameBuffer_);
            propertiesNameEditing_ = ImGui::IsItemActive();
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                try {
                    RenameLayer(grid, *propertiesLayer, propertiesLayerNameBuffer_);
                } catch (const std::exception& error) {
                    layerError_ = error.what();
                }
            }
            if (!layerError_.empty()) {
                ImGui::TextWrapped("%s", layerError_.c_str());
            }
            ImGui::Text("Type: Elevation (Raster)");

            RenderLayerDisplayControls(*propertiesLayer, grid, renderer, 320.0F);
            std::array<char, 1024> description{};
            const auto descriptionText = propertiesLayer->GetDescription();
            std::copy_n(descriptionText.data(),
                        std::min(descriptionText.size(), description.size() - 1),
                        description.begin());
            if (ImGui::InputTextMultiline("Description", description.data(),
                                          description.size(), ImVec2(320.0F, 54.0F))) {
                propertiesLayer->SetDescription(description.data());
            }
            const auto choosePropertiesMap = [&] {
                const std::string value(propertiesLayer->GetSelectionColorMap());
                if (ImGui::BeginCombo("Unselected colour map", value.c_str())) {
                    if (!colorMapDirectory_.empty()) {
                        try {
                            std::vector<std::filesystem::path> maps;
                            for (const auto& entry :
                                 std::filesystem::directory_iterator(colorMapDirectory_)) {
                                if (entry.is_regular_file() &&
                                    entry.path().extension() == ".map") {
                                    maps.push_back(entry.path());
                                }
                            }
                            std::sort(maps.begin(), maps.end());
                            for (const auto& path : maps) {
                                const std::string name = path.filename().string();
                                if (ImGui::Selectable(name.c_str(), name == value)) {
                                    GetColorMap(name);
                                    propertiesLayer->SetSelectionColorMap(name);
                                    if (grid.HasActiveLayer() &&
                                        propertiesLayer == &grid.GetElevationLayer()) {
                                        ApplyActiveLayerColorMaps(grid, renderer);
                                    }
                                    layerError_.clear();
                                }
                            }
                        } catch (const std::exception& error) {
                            layerError_ = error.what();
                        }
                    }
                    ImGui::EndCombo();
                }
            };
            choosePropertiesMap();
        }
        if (ImGui::Button("Close")) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (ImGui::BeginPopupModal("New Layer", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::InputText("Name", newLayerName_.data(), newLayerName_.size());
        constexpr const char* layerTypes[]{"Elevation (Raster)"};
        int layerType = 0;
        ImGui::BeginDisabled();
        ImGui::Combo("Layer type", &layerType, layerTypes, 1);
        ImGui::EndDisabled();
        if (colorMapDirectory_.empty()) {
            ImGui::TextDisabled("No colour maps are available.");
        } else {
            const auto maps = colorMaps();
            const auto choose = [&](const char* label, std::string& selected) {
                if (ImGui::BeginCombo(label, selected.c_str())) {
                    for (const auto& path : maps) {
                        const std::string name = path.filename().string();
                        if (ImGui::Selectable(name.c_str(), selected == name)) {
                            selected = name;
                        }
                    }
                    ImGui::EndCombo();
                }
            };
            choose("Selected colour map", newLayerColorMap_);
            choose("Unselected colour map", newLayerSelectionColorMap_);
        }
        if (ImGui::Button("Create")) {
            try {
                if (stroke_ || selectionStroke_) {
                    throw std::logic_error(
                        "Finish the current stroke before adding a layer.");
                }
                grid.AddElevationLayer(newLayerName_.data(),
                                       newLayerColorMap_, newLayerSelectionColorMap_);
                undoStack_.Clear();
                nameEditLayer_ = nullptr;
                ApplyActiveLayerColorMaps(grid, renderer);
                renderer.UpdateSelection(grid.GetSnapshot()->GetVertices(),
                                         grid.GetSnapshot()->HasSelection());
                layerError_.clear();
                ImGui::CloseCurrentPopup();
            } catch (const std::exception& error) {
                layerError_ = error.what();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (ImGui::BeginPopupModal("Delete Layer", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        if (pendingLayerDeletions_.size() == 1) {
            ImGui::TextWrapped("Delete layer \"%s\"?", pendingLayerDeletions_[0].c_str());
        } else {
            ImGui::TextWrapped("Delete %zu selected layers?", pendingLayerDeletions_.size());
            for (const auto& name : pendingLayerDeletions_) {
                ImGui::BulletText("%s", name.c_str());
            }
        }
        if (ImGui::Button("Delete")) {
            try {
                if (stroke_ || selectionStroke_) {
                    throw std::logic_error(
                        "Finish the current stroke before deleting layers.");
                }
                bool wasActive = false;
                for (const auto& name : pendingLayerDeletions_) {
                    if (grid.GetLayers().size() <= 1) {
                        break;
                    }
                    wasActive = wasActive || (grid.HasActiveLayer() &&
                        grid.GetActiveLayer().GetName() == name);
                    grid.RemoveLayer(name);
                }
                if (wasActive) {
                    undoStack_.Clear();
                    ApplyActiveLayerColorMaps(grid, renderer);
                    renderer.UpdateSelection(grid.GetSnapshot()->GetVertices(),
                                             grid.GetSnapshot()->HasSelection());
                }
                selectedLayerNames_.clear();
                pendingLayerDeletions_.clear();
                nameEditLayer_ = nullptr;
                layerError_.clear();
                ImGui::CloseCurrentPopup();
            } catch (const std::exception& error) {
                layerError_ = error.what();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::End();
    SyncLayerStack(grid, renderer);
}

void UIManager::SyncLayerStack(SphericalGrid& grid, GlobeRenderer& renderer) {
    if (colorMapDirectory_.empty()) {
        renderer.ClearLayerStack();
        renderer.SetLayerVisible(grid.HasActiveLayer() && grid.GetActiveLayer().IsVisible());
        return;
    }
    try {
        std::vector<GlobeRenderLayer> renderLayers;
        renderLayers.reserve(grid.GetLayers().size());
        for (const auto& layer : grid.GetLayers()) {
            renderLayers.emplace_back(*layer, GetColorMap(std::string(layer->GetColorMap())),
                GetColorMap(std::string(layer->GetSelectionColorMap())));
        }
        renderer.SetLayerStack(std::move(renderLayers));
        renderer.SetLayerVisible(true);
    } catch (const std::exception& error) {
        renderer.ClearLayerStack();
        renderer.SetLayerVisible(true);
        layerError_ = error.what();
    }
}

void UIManager::FinishPolygonSelection(SphericalGrid& grid, GlobeRenderer& renderer) {
    if (polygonPoints_.size() >= 3) {
        const auto snapshot = grid.GetSnapshot();
        std::vector<float> after;
        if (computeBackendPreference_ == ComputeBackendPreference::Gpu) {
            if (!computeContext_) {
                computeContext_ = std::make_unique<ComputeContext>();
            }
            const auto shaderDirectory =
                colorMapDirectory_.parent_path().parent_path() / "shaders/compute";
            after = computeContext_->ApplyPolygonSelection(
                snapshot, polygonPoints_, shaderDirectory);
        } else {
            after = SelectSphericalPolygon(*snapshot, polygonPoints_);
        }
        auto before = selectionWeightsOf(*snapshot);
        if (polygonAdditive_ && snapshot->HasSelection()) {
            std::transform(after.begin(), after.end(), before.begin(), after.begin(),
                           [](float added, float existing) { return std::max(added, existing); });
        }
        undoStack_.Execute(std::make_unique<SelectionCommand>(
            grid, renderer, std::move(before), snapshot->HasSelection(),
            std::move(after), true));
    }
    SetSelectionMode(SelectionMode::None);
}

void UIManager::ProcessStampInput(SphericalGrid& grid, GlobeRenderer& renderer,
                                  const glm::mat4& modelMatrix, float zoom) {
    if (!stampActive_) return;
    const auto& io = ImGui::GetIO();
    if (io.WantCaptureMouse || !grid.HasActiveLayer() || !stampImage_) return;
    const auto projection = camera_ ? camera_->GetProjection() : ViewProjection::Orthographic;
    const auto mvp = brushMvp(io.DisplaySize, modelMatrix, zoom, projection);
    const auto centre = pickView(io.MousePos, io.DisplaySize, mvp, projection);
    if (!centre) return;
    try {
        const auto snapshot = grid.GetSnapshot();
        const RasterStamp stamp(*stampImage_, stampMask_ ? &*stampMask_ : nullptr,
                                stampSettings_, *centre, snapshot->GetOptions().planetRadius);
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            std::vector<float> before;
            before.reserve(snapshot->GetVertices().size());
            for (const auto& vertex : snapshot->GetVertices()) before.push_back(vertex.elevation);
            auto after = before;
            const auto validity = grid.GetElevationLayer().GetValidity();
            std::vector<std::uint8_t> beforeValidity(validity.begin(), validity.end());
            auto afterValidity = beforeValidity;
            const auto changed = stamp.Apply(*snapshot, after, beforeValidity);
            for (const auto index : changed) afterValidity[index] = 1;
            if (before != after || beforeValidity != afterValidity) {
                undoStack_.Execute(std::make_unique<BrushStrokeCommand>(
                    grid, renderer, std::move(before), std::move(after),
                    std::move(beforeValidity), std::move(afterValidity)));
            }
            stampError_.clear();
        }
        if (!stampTexture_) return;

        constexpr int subdivisions = 32;
        const double mapLongitude = camera_ ? camera_->GetMapCenterLongitude() : 0.0;
        auto* draw = ImGui::GetBackgroundDrawList();
        const auto texture = reinterpret_cast<ImTextureID>(static_cast<std::uintptr_t>(stampTexture_));
        for (int y = 0; y < subdivisions; ++y) {
            for (int x = 0; x < subdivisions; ++x) {
                const float u0 = static_cast<float>(x) / subdivisions;
                const float u1 = static_cast<float>(x + 1) / subdivisions;
                const float v0 = static_cast<float>(y) / subdivisions;
                const float v1 = static_cast<float>(y + 1) / subdivisions;
                const std::array<ImVec2, 4> uv{ImVec2(u0, v0), ImVec2(u1, v0),
                                                ImVec2(u1, v1), ImVec2(u0, v1)};
                std::array<ImVec2, 4> screen;
                bool valid = true;
                for (std::size_t i = 0; i < uv.size(); ++i) {
                    const auto point = stamp.Point(uv[i].x, uv[i].y);
                    bool visible = false;
                    if (!point || !projectPoint(*point, modelMatrix, mvp, io.DisplaySize,
                                                 screen[i], visible, projection, mapLongitude) ||
                        !visible) {
                        valid = false;
                        break;
                    }
                }
                if (!valid) continue;
                // Avoid drawing a quad across the map's longitude seam.
                for (std::size_t i = 0; i < screen.size(); ++i) {
                    if (std::abs(screen[i].x - screen[(i + 1) % screen.size()].x) >
                        io.DisplaySize.x * 0.5F) valid = false;
                }
                if (valid) {
                    draw->AddImageQuad(texture, screen[0], screen[1], screen[2], screen[3],
                                       uv[0], uv[1], uv[2], uv[3]);
                }
            }
        }
    } catch (const std::exception& error) {
        stampError_ = error.what();
    }
}

void UIManager::ProcessBrushInput(SphericalGrid& grid, GlobeRenderer& renderer,
                                  const glm::mat4& modelMatrix, float zoom) {
    auto& io = ImGui::GetIO();
    const auto projection = camera_ == nullptr ? ViewProjection::Orthographic
                                               : camera_->GetProjection();
    const double mapCenterLongitude = camera_ == nullptr ? 0.0 : camera_->GetMapCenterLongitude();
    const auto mvp = brushMvp(io.DisplaySize, modelMatrix, zoom, projection);
    const bool captured = io.WantCaptureMouse;
    if (stroke_ && (ImGui::IsMouseReleased(ImGuiMouseButton_Left) || !brushTools_.IsActive())) {
        auto before = std::move(stroke_->original);
        auto after = std::move(stroke_->working);
        auto beforeValidity = std::move(stroke_->originalValidity);
        auto afterValidity = std::move(stroke_->workingValidity);
        stroke_.reset();
        renderer.ClearLayerValidityPreview();
        // Tools clamp their output, but never let a bad value reach the grid's validation:
        // restore non-finite values and clamp the rest before committing the stroke.
        for (std::size_t index = 0; index < after.size() && index < before.size(); ++index) {
            if (!std::isfinite(after[index])) {
                after[index] = before[index];
                afterValidity[index] = beforeValidity[index];
            }
            after[index] = std::clamp(after[index], -32767.0f, 32767.0f);
        }
        if (before != after || beforeValidity != afterValidity) {
            try {
                undoStack_.Execute(std::make_unique<BrushStrokeCommand>(
                    grid, renderer, std::move(before), std::move(after),
                    std::move(beforeValidity), std::move(afterValidity)));
            } catch (const std::exception& error) {
                brushError_ = std::string("Brush stroke discarded: ") + error.what();
                std::vector<float> current;
                const auto snapshot = grid.GetSnapshot();
                current.reserve(snapshot->GetVertices().size());
                for (const auto& vertex : snapshot->GetVertices()) {
                    current.push_back(vertex.elevation);
                }
                renderer.UpdateLayerElevations(grid.GetElevationLayer(), current);
            }
        }
    }

    std::optional<glm::dvec3> cursorCenter;
    if (brushTools_.IsActive() && !captured) {
        {
            const LatencyProfileScope timing(LatencyStage::BrushPick);
            cursorCenter = pickView(io.MousePos, io.DisplaySize, mvp, projection);
        }
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && cursorCenter) {
            Stroke stroke;
            const auto snapshot = grid.GetSnapshot();
            stroke.original.reserve(snapshot->GetVertices().size());
            for (const auto& vertex : snapshot->GetVertices()) {
                stroke.original.push_back(vertex.elevation);
            }
            stroke.working = stroke.original;
            const auto validity = grid.GetElevationLayer().GetValidity();
            stroke.originalValidity.assign(validity.begin(), validity.end());
            stroke.workingValidity = stroke.originalValidity;
            stroke_ = std::move(stroke);
        }
    }

    if (stroke_ && brushTools_.IsActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
        !captured && cursorCenter) {
        latencyProfileSynchronize(LatencyStage::SyncPrior);
        const auto snapshot = grid.GetSnapshot();
        const auto& tool = brushTools_.GetSelectedTool();
        std::vector<std::size_t> changed;
        // Tools leave their output untouched when Apply throws, so a failed dab is skipped.
        const auto applyTool = [&](std::vector<float>& values) {
            const LatencyProfileScope timing(LatencyStage::BrushApply);
            try {
                auto settings = brushTools_.GetSettings();
                settings.validity = tool.IsContinuous()
                    ? std::span<const std::uint8_t>(stroke_->workingValidity)
                    : std::span<const std::uint8_t>(stroke_->originalValidity);
                settings.writeNoData = true;
                auto result = tool.Apply(*snapshot, *cursorCenter, values,
                    settings, io.DeltaTime);
                brushError_.clear();
                return result;
            } catch (const std::exception& error) {
                brushError_ = error.what();
                return std::vector<std::size_t>{};
            }
        };
        if (tool.IsContinuous()) {
            changed = applyTool(stroke_->working);
        } else {
            // Evaluate each dab against the pre-stroke terrain and keep the strongest
            // effect per vertex, so overlapping or stationary dabs never compound.
            if (stroke_->scratch.empty()) {
                stroke_->scratch = stroke_->original;
            }
            const auto dabChanged = applyTool(stroke_->scratch);
            for (const auto index : dabChanged) {
                const float original = stroke_->original[index];
                const float baseline = stroke_->originalValidity[index] ? original : 0.0F;
                if (!stroke_->workingValidity[index] ||
                    std::abs(stroke_->scratch[index] - baseline) >
                    std::abs(stroke_->working[index] - baseline)) {
                    stroke_->working[index] = stroke_->scratch[index];
                    changed.push_back(index);
                }
                stroke_->scratch[index] = original;
            }
        }
        latencyProfileCount(LatencyCounter::BrushChanged, changed.size());
        if (!changed.empty()) {
            const LatencyProfileScope timing(LatencyStage::BrushUpload);
            bool validityChanged = false;
            for (const auto index : changed) {
                if (!stroke_->workingValidity[index]) {
                    stroke_->workingValidity[index] = 1;
                    validityChanged = true;
                }
            }
            if (validityChanged) {
                renderer.PreviewLayerValidity(grid.GetElevationLayer(), stroke_->workingValidity);
            }
            renderer.UpdateLayerElevations(grid.GetElevationLayer(), stroke_->working, changed);
        }
    }

    if (brushTools_.IsActive() && cursorCenter && !captured) {
        const auto& settings = brushTools_.GetSettings();
        const double planetRadius = PlanetRadiusInUnit(*grid.GetSnapshot(), settings.distanceUnit);
        const double outerRadius = settings.radius;
        const double innerRadius = outerRadius * (1.0 - settings.falloffPercent / 100.0);
        constexpr ImU32 white = IM_COL32(255, 255, 255, 230);
        {
            const LatencyProfileScope timing(LatencyStage::RingOuter);
            drawBrushRing(*cursorCenter, outerRadius, planetRadius, modelMatrix, mvp,
                          io.DisplaySize, white, projection, mapCenterLongitude);
        }
        {
            const LatencyProfileScope timing(LatencyStage::RingInner);
            drawBrushRing(*cursorCenter, innerRadius, planetRadius, modelMatrix, mvp,
                          io.DisplaySize, white, projection, mapCenterLongitude);
        }
    }
}

void UIManager::ProcessSelectionInput(SphericalGrid& grid, GlobeRenderer& renderer,
                                      const glm::mat4& modelMatrix, float zoom) {
    auto& io = ImGui::GetIO();
    const auto projection = camera_ == nullptr ? ViewProjection::Orthographic
                                               : camera_->GetProjection();
    const double mapCenterLongitude = camera_ == nullptr ? 0.0 : camera_->GetMapCenterLongitude();
    const auto mvp = brushMvp(io.DisplaySize, modelMatrix, zoom, projection);
    const bool captured = io.WantCaptureMouse;
    const bool radiusMode = selectionMode_ == SelectionMode::Radius;
    const bool polygonMode = selectionMode_ == SelectionMode::Polygon;

    if (selectionStroke_ && (ImGui::IsMouseReleased(ImGuiMouseButton_Left) || !radiusMode)) {
        auto before = std::move(selectionStroke_->before);
        auto after = std::move(selectionStroke_->working);
        const bool wasActive = selectionStroke_->wasActive;
        selectionStroke_.reset();
        if (before != after || !wasActive) {
            undoStack_.Execute(std::make_unique<SelectionCommand>(
                grid, renderer, std::move(before), wasActive, std::move(after), true));
        }
    }

    std::optional<glm::dvec3> cursorCenter;
    if (radiusMode || polygonMode) {
        {
            const LatencyProfileScope timing(LatencyStage::SelectionPick);
            cursorCenter = pickView(io.MousePos, io.DisplaySize, mvp, projection);
        }
        if (!captured && isInsideViewport(io.MousePos, io.DisplaySize) &&
            ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !cursorCenter) {
            if (io.KeyShift) {
                return;
            }
            selectionStroke_.reset();
            polygonPoints_.clear();
            const auto snapshot = grid.GetSnapshot();
            if (snapshot->HasSelection()) {
                auto before = selectionWeightsOf(*snapshot);
                std::vector<float> after(before.size(), 0.0F);
                undoStack_.Execute(std::make_unique<SelectionCommand>(
                    grid, renderer, std::move(before), true, std::move(after), false));
            } else {
                renderer.UpdateSelection(snapshot->GetVertices(), false);
            }
            return;
        }
    }

    if (radiusMode && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
        !captured && cursorCenter) {
        const auto snapshot = grid.GetSnapshot();
        SelectionStroke stroke;
        stroke.before = selectionWeightsOf(*snapshot);
        stroke.wasActive = snapshot->HasSelection();
        if (io.KeyShift && stroke.wasActive) {
            stroke.working = stroke.before;
        } else {
            stroke.working.assign(stroke.before.size(), 0.0F);
        }
        stroke.renderVertices = snapshot->GetVertices();
        selectionStroke_ = std::move(stroke);
    }

    if (radiusMode && selectionStroke_ && ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
        !captured && cursorCenter) {
        latencyProfileSynchronize(LatencyStage::SyncPrior);
        const auto snapshot = grid.GetSnapshot();
        std::vector<std::size_t> changed;
        {
            const LatencyProfileScope timing(LatencyStage::SelectionApply);
            changed = radiusSelectionTool_.Apply(
                *snapshot, *cursorCenter, selectionStroke_->working, selectionSettings_);
        }
        latencyProfileCount(LatencyCounter::SelectionChanged, changed.size());
        if (!changed.empty()) {
            {
                const LatencyProfileScope timing(LatencyStage::SelectionVertices);
                for (std::size_t i = 0; i < selectionStroke_->working.size(); ++i) {
                    selectionStroke_->renderVertices[i].selectionWeight =
                        selectionStroke_->working[i];
                }
            }
            const LatencyProfileScope timing(LatencyStage::SelectionUpload);
            renderer.UpdateSelection(selectionStroke_->renderVertices, true);
        }
    }

    if (polygonMode && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
        !captured && cursorCenter) {
        if (polygonPoints_.empty()) {
            polygonAdditive_ = io.KeyShift;
        }
        const auto addPoint = [&] {
            if (polygonPoints_.empty() ||
                glm::length(polygonPoints_.back() - *cursorCenter) > 1e-8) {
                polygonPoints_.push_back(*cursorCenter);
            }
        };
        addPoint();
        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            FinishPolygonSelection(grid, renderer);
        }
    }

    if (polygonMode && !captured && ImGui::IsKeyPressed(ImGuiKey_Enter)) {
        FinishPolygonSelection(grid, renderer);
    } else if (polygonMode && ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        SetSelectionMode(SelectionMode::None);
    }

    if (radiusMode && cursorCenter && !captured) {
        const double planetRadius = PlanetRadiusInUnit(*grid.GetSnapshot(), selectionSettings_.distanceUnit);
        const double outerRadius = selectionSettings_.radius;
        const double innerRadius = outerRadius *
                                   (1.0 - selectionSettings_.falloffPercent / 100.0);
        constexpr ImU32 selectionRing = IM_COL32(255, 190, 40, 240);
        {
            const LatencyProfileScope timing(LatencyStage::RingOuter);
            drawBrushRing(*cursorCenter, outerRadius, planetRadius, modelMatrix, mvp,
                          io.DisplaySize, selectionRing, projection, mapCenterLongitude);
        }
        {
            const LatencyProfileScope timing(LatencyStage::RingInner);
            drawBrushRing(*cursorCenter, innerRadius, planetRadius, modelMatrix, mvp,
                          io.DisplaySize, selectionRing, projection, mapCenterLongitude);
        }
    }

    if (polygonMode && !polygonPoints_.empty()) {
        auto* drawList = ImGui::GetForegroundDrawList();
        ImVec2 previous{};
        bool previousVisible = false;
        for (const auto point : polygonPoints_) {
            ImVec2 projected{};
            bool visible = false;
            if (projectPoint(point, modelMatrix, mvp, io.DisplaySize, projected, visible,
                             projection, mapCenterLongitude) &&
                visible && previousVisible) {
                drawList->AddLine(previous, projected, IM_COL32(255, 190, 40, 240), 2.0F);
            }
            previous = projected;
            previousVisible = visible;
        }
        if (cursorCenter && previousVisible) {
            ImVec2 projected{};
            bool visible = false;
            if (projectPoint(*cursorCenter, modelMatrix, mvp, io.DisplaySize, projected, visible,
                             projection, mapCenterLongitude) &&
                visible) {
                drawList->AddLine(previous, projected, IM_COL32(255, 190, 40, 180), 1.5F);
            }
        }
    }
}

void UIManager::BeginProjectDialog(ProjectAction action) {
    projectAction_ = action;
    projectDialogOpen_ = true;
    projectError_.clear();
    overwritePath_.clear();
    projectFileName_ = action == ProjectAction::Open || action == ProjectAction::ImportScript ? "" :
        action == ProjectAction::ExportScript ? BrushScriptFileName(scriptName_).string() :
        action == ProjectAction::ExportImage ? "map.png" :
        action == ProjectAction::ExportLayer ? "layer.png" :
        action == ProjectAction::Export ? "elevation.png" :
        projectPath_.empty() ? "project.oswald" : projectPath_.filename().string();
    if (action == ProjectAction::Export || action == ProjectAction::ExportImage ||
        action == ProjectAction::ExportLayer) {
        const std::array extensions{".png", ".bmp", ".tga", ".tif"};
        projectFileName_ = std::filesystem::path(projectFileName_)
                               .replace_extension(extensions[exportFormat_]).string();
    }
    try {
        const bool script = action == ProjectAction::ImportScript ||
                            action == ProjectAction::ExportScript;
        const auto directory = script ?
            (!scriptBrowserDirectory_.empty() ? scriptBrowserDirectory_ :
             !brushScriptDirectory_.empty() && std::filesystem::is_directory(brushScriptDirectory_) ?
                 brushScriptDirectory_ : std::filesystem::current_path()) :
            !projectPath_.empty() ? projectPath_.parent_path() :
            projectBrowser_.GetDirectory().empty() ? std::filesystem::current_path() :
                                                    projectBrowser_.GetDirectory();
        projectBrowser_.Navigate(directory, true);
        projectDirectory_ = projectBrowser_.GetDirectory().string();
    } catch (const std::exception& error) {
        projectError_ = error.what();
    }
}

void UIManager::SaveProject(SphericalGrid& grid) {
    if (projectPath_.empty()) {
        BeginProjectDialog(ProjectAction::Save);
        return;
    }
    try {
        ProjectFile::Save(projectPath_, grid);
    } catch (const std::exception& error) {
        projectError_ = error.what();
        projectErrorOpen_ = true;
    }
}

void UIManager::PerformProjectAction(SphericalGrid& grid, GlobeRenderer& renderer,
                                     const std::filesystem::path& path) {
    if (projectAction_ == ProjectAction::ImportScript) {
        LoadScriptIntoEditor(BrushScriptFile::Load(path));
        scriptBrowserDirectory_ = path.parent_path();
        scriptLibraryMessage_ = "Imported " + path.filename().string() + ".";
        scriptLibraryMessageIsError_ = false;
    } else if (projectAction_ == ProjectAction::ExportScript) {
        CurrentScriptFile().Save(path);
        scriptBrowserDirectory_ = path.parent_path();
        scriptLibraryMessage_ = "Exported " + path.filename().string() + ".";
        scriptLibraryMessageIsError_ = false;
        std::error_code ignored;
        if (!brushScriptDirectory_.empty() &&
            std::filesystem::equivalent(path.parent_path(), brushScriptDirectory_, ignored)) {
            RescanScriptLibrary();
        }
    } else if (projectAction_ == ProjectAction::Save) {
        ProjectFile::Save(path, grid);
        projectPath_ = std::filesystem::absolute(path);
    } else if (projectAction_ == ProjectAction::Export) {
        if (computeBackendPreference_ == ComputeBackendPreference::Gpu) {
            if (!computeContext_) {
                computeContext_ = std::make_unique<ComputeContext>();
            }
            const auto shaderDirectory =
                colorMapDirectory_.parent_path().parent_path() / "shaders/compute";
            ElevationRaster::Export(path, grid, exportWidth_, exportWidth_ / 2,
                static_cast<ElevationRaster::TiffSampleType>(exportTiffSampleType_),
                *computeContext_, shaderDirectory);
        } else {
            ElevationRaster::Export(path, grid, exportWidth_, exportWidth_ / 2,
                static_cast<ElevationRaster::TiffSampleType>(exportTiffSampleType_));
        }
    } else if (projectAction_ == ProjectAction::ExportImage) {
        const auto& layer = grid.GetActiveLayer();
        const auto& map = GetColorMap(std::string(layer.GetColorMap()));
        const auto* selectionMap = exportSelectionHighlight_ ?
            &GetColorMap(std::string(layer.GetSelectionColorMap())) : nullptr;
        if (computeBackendPreference_ == ComputeBackendPreference::Gpu) {
            if (!computeContext_) {
                computeContext_ = std::make_unique<ComputeContext>();
            }
            const auto shaderDirectory =
                colorMapDirectory_.parent_path().parent_path() / "shaders/compute";
            ElevationRaster::ExportImage(path, grid, map, selectionMap, exportWidth_,
                exportWidth_ / 2, *computeContext_, shaderDirectory);
        } else {
            ElevationRaster::ExportImage(path, grid, map, selectionMap,
                                         exportWidth_, exportWidth_ / 2);
        }
    } else if (projectAction_ == ProjectAction::ExportLayer) {
        const auto* map = exportLayerColor_
            ? &GetColorMap(std::string(grid.GetActiveLayer().GetColorMap())) : nullptr;
        if (computeBackendPreference_ == ComputeBackendPreference::Gpu) {
            if (!computeContext_) computeContext_ = std::make_unique<ComputeContext>();
            const auto shaderDirectory =
                colorMapDirectory_.parent_path().parent_path() / "shaders/compute";
            ElevationRaster::ExportLayer(path, grid, map, exportWidth_, exportWidth_ / 2,
                                         computeContext_.get(), shaderDirectory,
                                         exportLayerColor_ ? ElevationRaster::LayerBitDepth::Grayscale8 :
                                         static_cast<ElevationRaster::LayerBitDepth>(exportLayerBitDepth_));
        } else {
            ElevationRaster::ExportLayer(path, grid, map, exportWidth_, exportWidth_ / 2,
                                         nullptr, {}, exportLayerColor_ ?
                                         ElevationRaster::LayerBitDepth::Grayscale8 :
                                         static_cast<ElevationRaster::LayerBitDepth>(exportLayerBitDepth_));
        }
    } else {
        auto loaded = ProjectFile::Load(path);
        std::vector<GlobeRenderLayer> renderLayers;
        if (!colorMapDirectory_.empty()) {
            for (const auto& layer : loaded->GetLayers()) {
                renderLayers.emplace_back(*layer, GetColorMap(std::string(layer->GetColorMap())),
                    GetColorMap(std::string(layer->GetSelectionColorMap())));
            }
        }
        renderer.ClearLayerStack();
        renderer.UploadGrid(*loaded->GetSnapshot());
        ProjectFile::Install(grid, *loaded);
        if (!colorMapDirectory_.empty()) {
            renderer.SetLayerStack(std::move(renderLayers));
        }
        renderer.SetLayerVisible(true);
        undoStack_.Clear();
        stroke_.reset();
        selectionStroke_.reset();
        polygonPoints_.clear();
        brushTools_.SetActive(false);
        SetSelectionMode(SelectionMode::None);
        raster_.reset();
        loadedRasterPath_.clear();
        nameEditLayer_ = nullptr;
        layerError_.clear();
        options_ = grid.GetSnapshot()->GetOptions();
        previousOptions_ = options_;
        if (grid.HasActiveLayer()) {
            ApplyActiveLayerColorMaps(grid, renderer);
        }
        projectPath_ = std::filesystem::absolute(path);
    }
}

void UIManager::RenderProjectDialogs(SphericalGrid& grid, GlobeRenderer& renderer) {
    planetDialog_.Render(grid, renderer, undoStack_, colorMapDirectory_,
        [this, &grid, &renderer](const PlanetApplyRequest& request) {
            options_ = request.options;
            const bool samplingChanged =
                request.options.pointCount != grid.GetSnapshot()->GetOptions().pointCount ||
                request.options.relaxationIterations != grid.GetSnapshot()->GetOptions().relaxationIterations;
            if (!colorMapDirectory_.empty()) {
                densityColorMapName_ = request.densityColorMap;
                renderer.SetDensityColorMap(GetColorMap(densityColorMapName_));
                densityColorMapConfigured_ = true;
            }
            if (samplingChanged) {
                StartGridGeneration(grid, renderer, GridTransfer::PreserveLayers);
            } else {
                grid.SetPlanetRadius(request.options.planetRadius);
                previousOptions_ = options_;
            }
            return true;
        });

    if (projectDialogOpen_) {
        ImGui::OpenPopup("Project File");
        projectDialogOpen_ = false;
    }
    if (projectAction_ == ProjectAction::ExportLayer) {
        ImGui::SetNextWindowSizeConstraints(ImVec2(680, 550), ImVec2(FLT_MAX, FLT_MAX));
    }
    ImGui::SetNextWindowSize(ImVec2(680, 480), ImGuiCond_FirstUseEver);
    if (ImGui::BeginPopupModal("Project File")) {
        const bool opening = projectAction_ == ProjectAction::Open ||
                             projectAction_ == ProjectAction::ImportScript;
        const bool scriptFile = projectAction_ == ProjectAction::ImportScript ||
                                projectAction_ == ProjectAction::ExportScript;
        const bool imageExport = projectAction_ == ProjectAction::ExportImage;
        const bool layerExport = projectAction_ == ProjectAction::ExportLayer;
        const bool exporting = projectAction_ == ProjectAction::Export || imageExport || layerExport;
        ImGui::TextUnformatted(projectAction_ == ProjectAction::ImportScript ? "Import Brush Script" :
                               projectAction_ == ProjectAction::ExportScript ? "Export Brush Script" :
                               opening ? "Open Project" :
                               layerExport ? "Export Layer" :
                               imageExport ? "Export Image" : exporting ? "Export Data" : "Save Project");
        const auto navigate = [&](const std::filesystem::path& directory) {
            try {
                projectBrowser_.Navigate(directory, true);
                projectDirectory_ = projectBrowser_.GetDirectory().string();
                projectError_.clear();
            } catch (const std::exception& error) {
                projectError_ = error.what();
            }
        };
        const bool go = ImGui::InputText("Folder", &projectDirectory_,
                                         ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        if (ImGui::Button("Go") || go) {
            navigate(projectDirectory_);
        }
        if (ImGui::Button("Up")) {
            navigate(projectBrowser_.GetDirectory().parent_path());
        }
        ImGui::SameLine();
        if (ImGui::Button("Refresh")) {
            navigate(projectBrowser_.GetDirectory());
        }
        std::filesystem::path nextDirectory;
        bool perform = false;
        bool fileNameChanged = false;
        if (ImGui::BeginChild("ProjectFiles", ImVec2(0, 170), true)) {
            for (const auto& entry : projectBrowser_.GetEntries()) {
                ImGui::PushID(&entry);
                const auto position = ImGui::GetCursorScreenPos();
                const auto name = entry.path.filename().string();
                if (ImGui::Selectable("##file", name == projectFileName_,
                                      ImGuiSelectableFlags_AllowDoubleClick)) {
                    if (entry.isDirectory) {
                        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                            nextDirectory = entry.path;
                        }
                    } else {
                        projectFileName_ = name;
                        fileNameChanged = true;
                        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && opening) {
                            perform = true;
                        }
                    }
                }
                const auto label = (entry.isDirectory ? "[Folder] " : "") + name;
                ImGui::GetWindowDrawList()->AddText(position, ImGui::GetColorU32(ImGuiCol_Text),
                                                   label.c_str());
                ImGui::PopID();
            }
        }
        ImGui::EndChild();
        if (!nextDirectory.empty()) {
            navigate(nextDirectory);
        }
        perform |= ImGui::InputText("File name", &projectFileName_,
                                    ImGuiInputTextFlags_EnterReturnsTrue);
        fileNameChanged |= ImGui::IsItemEdited();
        if (exporting) {
            if (fileNameChanged) {
                auto extension = std::filesystem::path(projectFileName_).extension().string();
                std::transform(extension.begin(), extension.end(), extension.begin(),
                    [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
                if (extension == ".png") exportFormat_ = 0;
                if (extension == ".bmp") exportFormat_ = 1;
                if (extension == ".tga") exportFormat_ = 2;
                if (extension == ".tif" || extension == ".tiff") exportFormat_ = 3;
            }
            if (ImGui::Combo("Format", &exportFormat_, "PNG\0BMP\0TGA\0TIFF\0")) {
                const std::array extensions{".png", ".bmp", ".tga", ".tif"};
                projectFileName_ = std::filesystem::path(projectFileName_)
                                       .replace_extension(extensions[exportFormat_]).string();
            }
            ImGui::InputInt("Width (pixels)", &exportWidth_);
            ImGui::Text("Height: %d (2:1, maximum 8192 x 4096)", exportWidth_ / 2);
            if (exportFormat_ == 3) {
                if (!imageExport && !layerExport) {
                    ImGui::Combo("TIFF samples", &exportTiffSampleType_,
                        "8-bit grayscale\0Signed 16-bit elevations\0Float32 elevations\0");
                    if (exportTiffSampleType_ == 1) {
                        ImGui::TextWrapped("Direct elevations [-32767, 32767], rounded to whole units.");
                    } else if (exportTiffSampleType_ == 2) {
                        ImGui::TextWrapped("Direct Float32 elevations; preserves fractional values.");
                    }
                }
                ImGui::TextWrapped("TIFF also writes .tfw and .tif/.tiff.aux.xml sidecars "
                                   "for WGS 84 (EPSG:4326). Keep them with the image.");
            }
            if (layerExport) {
                ImGui::Checkbox("Use layer colourmap", &exportLayerColor_);
                if (!exportLayerColor_) {
                    ImGui::Combo("Grayscale depth", &exportLayerBitDepth_, "8-bit\0" "16-bit\0");
                    if (exportLayerBitDepth_ == 1 && exportFormat_ != 0 && exportFormat_ != 3) {
                        ImGui::TextWrapped("16-bit grayscale requires PNG or TIFF.");
                    }
                }
                ImGui::TextWrapped("%s, with the layer validity mask in alpha. "
                                   "Only the active layer is exported; blend mode and selection "
                                   "highlighting are ignored.",
                                   exportLayerColor_ ? "8-bit colour" :
                                   exportLayerBitDepth_ ? "16-bit grayscale" : "8-bit grayscale");
                if (!exportLayerColor_) {
                    ImGui::TextWrapped(exportLayerBitDepth_ ?
                        "-32767 = black, +32767 = white (about one elevation unit per gray level)." :
                        "-32767 = black, +32767 = white (about 257 elevation units per gray level).");
                }
            } else if (imageExport) {
                ImGui::Checkbox("Include selection highlighting", &exportSelectionHighlight_);
                ImGui::TextWrapped("8-bit RGB through the active layer's colourmap. "
                                   "Selection highlighting uses the active layer's colourmaps and weights. "
                                   "Layer opacity is ignored. "
                                   "No graticule or globe lighting is included.");
            } else if (exportFormat_ != 3 || exportTiffSampleType_ == 0) {
                ImGui::TextWrapped("8-bit grayscale: -32767 = black, +32767 = white "
                                   "(about 257 elevation units per gray level).");
            }
            ImGui::TextWrapped(layerExport ? "North is at the top." :
                               "Cumulative elevation through the active layer. North is at the top.");
        }
        if (!projectError_.empty()) {
            ImGui::TextWrapped("%s", projectError_.c_str());
        }
        ImGui::BeginDisabled(projectFileName_.empty());
        perform |= ImGui::Button(projectAction_ == ProjectAction::ImportScript ? "Import" :
                                 opening ? "Open" :
                                 exporting || scriptFile ? "Export" : "Save");
        ImGui::EndDisabled();
        if (perform && !projectFileName_.empty()) {
            try {
                auto path = std::filesystem::path(projectFileName_);
                if (path.is_relative()) {
                    path = projectBrowser_.GetDirectory() / path;
                }
                if (!opening && path.extension().empty()) {
                    const std::array extensions{".png", ".bmp", ".tga", ".tif"};
                    path += exporting ? extensions[exportFormat_] :
                            scriptFile ? ".toml" : ".oswald";
                }
                if (exporting && (exportWidth_ < 2 || exportWidth_ > 8192 || exportWidth_ % 2)) {
                    throw std::invalid_argument("Export width must be even and between 2 and 8192.");
                }
                const auto outputs = exporting ? ElevationRaster::ExportPaths(path) :
                    std::vector<std::filesystem::path>{path};
                const bool exists = std::any_of(outputs.begin(), outputs.end(),
                    [](const auto& output) { return std::filesystem::exists(output); });
                if (!opening && exists) {
                    overwritePath_ = path;
                    ImGui::OpenPopup("Overwrite File?");
                } else {
                    PerformProjectAction(grid, renderer, path);
                    projectError_.clear();
                    ImGui::CloseCurrentPopup();
                }
            } catch (const std::exception& error) {
                projectError_ = error.what();
            }
        }
        bool completedOverwrite = false;
        const bool overwriteOpen = ImGui::IsPopupOpen("Overwrite File?");
        if (ImGui::BeginPopupModal("Overwrite File?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextWrapped("Replace %s?", overwritePath_.string().c_str());
            if ((projectAction_ == ProjectAction::Export || projectAction_ == ProjectAction::ExportImage ||
                 projectAction_ == ProjectAction::ExportLayer) &&
                ElevationRaster::ExportPaths(overwritePath_).size() > 1) {
                ImGui::TextWrapped("This also replaces the TIFF georeferencing sidecars.");
            }
            if (ImGui::Button("Replace")) {
                try {
                    PerformProjectAction(grid, renderer, overwritePath_);
                    projectError_.clear();
                    completedOverwrite = true;
                    ImGui::CloseCurrentPopup();
                } catch (const std::exception& error) {
                    projectError_ = error.what();
                    ImGui::CloseCurrentPopup();
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        if (completedOverwrite) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel") || (!overwriteOpen && ImGui::IsKeyPressed(ImGuiKey_Escape))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (projectErrorOpen_) {
        ImGui::OpenPopup("Project Error");
        projectErrorOpen_ = false;
    }
    if (ImGui::BeginPopupModal("Project Error", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextWrapped("%s", projectError_.c_str());
        if (ImGui::Button("Close")) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void UIManager::RenderEditActions(SphericalGrid& grid, GlobeRenderer& renderer, bool projectBusy) {
    const auto snapshot = grid.GetSnapshot();
    const bool canEditSelection = grid.HasActiveLayer() &&
                                  snapshot->HasSelection() && !projectBusy;
    ImGui::BeginDisabled(!canEditSelection);
    if (ImGui::MenuItem("Cut")) {
        EndPaste(true);
        try {
            auto buffer = std::make_unique<EditBuffer>();
            buffer->Capture(*snapshot, grid.GetElevationLayer().GetValues(),
                            grid.GetElevationLayer().GetValidity());
            std::vector<float> before;
            before.reserve(snapshot->GetVertices().size());
            for (const auto& vertex : snapshot->GetVertices()) {
                before.push_back(vertex.elevation);
            }
            auto after = before;
            for (std::size_t i = 0; i < after.size(); ++i) {
                if (!grid.GetElevationLayer().HasData(i)) continue;
                const float weight = std::clamp(
                    snapshot->GetVertices()[i].selectionWeight, 0.0F, 1.0F);
                after[i] *= 1.0F - weight;
            }
            if (before != after) {
                undoStack_.Execute(std::make_unique<BrushStrokeCommand>(
                    grid, renderer, std::move(before), std::move(after)));
            }
            editBuffer_ = std::move(buffer);
            editBufferTextureDirty_ = true;
            editBufferError_.clear();
        } catch (const std::exception& error) {
            editBufferError_ = std::string("Cut failed: ") + error.what();
        }
    }
    if (ImGui::MenuItem("Copy")) {
        EndPaste(true);
        try {
            auto buffer = std::make_unique<EditBuffer>();
            buffer->Capture(*snapshot, grid.GetElevationLayer().GetValues(),
                            grid.GetElevationLayer().GetValidity());
            editBuffer_ = std::move(buffer);
            editBufferTextureDirty_ = true;
            editBufferError_.clear();
        } catch (const std::exception& error) {
            editBufferError_ = std::string("Copy failed: ") + error.what();
        }
    }
    if (ImGui::MenuItem("Clear")) {
        EndPaste(true);
        try {
            std::vector<float> before;
            before.reserve(snapshot->GetVertices().size());
            for (const auto& vertex : snapshot->GetVertices()) {
                before.push_back(vertex.elevation);
            }
            auto after = before;
            for (std::size_t i = 0; i < after.size(); ++i) {
                if (!grid.GetElevationLayer().HasData(i)) continue;
                const float weight = std::clamp(
                    snapshot->GetVertices()[i].selectionWeight, 0.0F, 1.0F);
                after[i] *= 1.0F - weight;
            }
            if (before != after) {
                undoStack_.Execute(std::make_unique<BrushStrokeCommand>(
                    grid, renderer, std::move(before), std::move(after)));
            }
            editBufferError_.clear();
        } catch (const std::exception& error) {
            editBufferError_ = std::string("Clear failed: ") + error.what();
        }
    }
    ImGui::EndDisabled();
    ImGui::BeginDisabled(!grid.HasActiveLayer() || !editBuffer_ ||
                         editBuffer_->IsEmpty() || projectBusy);
    if (ImGui::MenuItem("Paste", nullptr, pasteActive_)) {
        if (pasteActive_) EndPaste(true);
        else BeginPaste();
    }
    ImGui::EndDisabled();
    if (ImGui::BeginMenu("Transform", grid.HasActiveLayer() &&
                         snapshot->HasSelection() && !stroke_ && !selectionStroke_)) {
        constexpr std::array names{"Move", "Rotate", "Scale"};
        constexpr std::array modes{TransformMode::Move, TransformMode::Rotate,
                                    TransformMode::Scale};
        for (std::size_t i = 0; i < names.size(); ++i) {
            if (ImGui::MenuItem(names[i], nullptr, transformMode_ == modes[i])) {
                if (transformMode_ == modes[i]) {
                    EndPaste(true);
                    transformMode_ = TransformMode::None;
                } else {
                    transformMode_ = modes[i];
                    pastePointerDown_ = false;
                }
            }
        }
        ImGui::Separator();
        const auto flipSelection = [&](bool longitude) {
            try {
                if (!pasteAdvanced_) {
                    EndPaste(true, false);
                    BeginSelectionTransform(grid, false);
                    if (transformMode_ == TransformMode::None) {
                        transformMode_ = TransformMode::Move;
                    }
                    pasteAdvanced_ = true;
                }
                pastePointerDown_ = false;
                pasteFlipTouched_ = true;
                if (longitude) pasteFlipLongitude_ = !pasteFlipLongitude_;
                else pasteFlipLatitude_ = !pasteFlipLatitude_;
                editBufferError_.clear();
            } catch (const std::exception& error) {
                editBufferError_ = std::string("Flip selection failed: ") + error.what();
            }
        };
        if (ImGui::MenuItem("Flip longitudes")) flipSelection(true);
        if (ImGui::MenuItem("Flip latitudes")) flipSelection(false);
        ImGui::EndMenu();
    }
    if (!editBufferError_.empty()) {
        ImGui::TextWrapped("%s", editBufferError_.c_str());
    }
}

bool UIManager::Render(SphericalGrid& grid, GlobeRenderer& renderer,
                       const glm::mat4& modelMatrix, float zoom) {
    renderer.SetWireframeEnabled(viewportWireframe_);
    renderer.SetGraticuleEnabled(viewportGraticule_);
    renderer.SetEquirectangular(camera_ != nullptr &&
                                camera_->GetProjection() == ViewProjection::Equirectangular);
    renderer.SetDensityEnabled(densityMapEnabled_);
    renderer.SetDensityOpacity(densityMapOpacity_);
    if (!densityColorMapConfigured_ && !colorMapDirectory_.empty()) {
        try {
            renderer.SetDensityColorMap(GetColorMap(densityColorMapName_));
            densityColorMapConfigured_ = true;
        } catch (const std::exception&) {
            // The density map is optional; the user can select another .map in Planet.
        }
    }

    PollGridGeneration(grid, renderer);
    // The generation worker reads the current layers until its result is ready.
    if (gridFuture_.valid()) {
        RenderGridProgressDialog();
        return false;
    }
    bool requestExit = false;
    const auto runHistory = [&](bool (UndoStack::*step)(), const char* name) {
        EndPaste(true);
        try {
            (undoStack_.*step)();
            SyncLayerStack(grid, renderer);
        } catch (const std::exception& error) {
            projectError_ = std::string(name) + " failed: " + error.what();
            projectErrorOpen_ = true;
        }
    };
    const auto undo = [&] { runHistory(&UndoStack::Undo, "Undo"); };
    const auto redo = [&] { runHistory(&UndoStack::Redo, "Redo"); };
    const bool projectBusy = stroke_.has_value() || selectionStroke_.has_value() || pasteActive_;
    if (!projectBusy && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId) &&
        ImGui::GetIO().KeyCtrl && !ImGui::GetIO().WantTextInput) {
        if (ImGui::IsKeyPressed(ImGuiKey_O)) {
            if (ImGui::GetIO().KeyShift) {
                rasterDialogTarget_ = RasterDialogTarget::Global;
                rasterOpen_ = true;
                errorMessage_.clear();
            } else {
                BeginProjectDialog(ProjectAction::Open);
            }
        } else if (ImGui::IsKeyPressed(ImGuiKey_S)) {
            if (ImGui::GetIO().KeyShift) {
                BeginProjectDialog(ProjectAction::Save);
            } else {
                SaveProject(grid);
            }
        }
    }
    if (!ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId) &&
        !ImGui::GetIO().WantTextInput && ImGui::GetIO().KeyCtrl) {
        if (ImGui::IsKeyPressed(ImGuiKey_Z)) {
            undo();
        } else if (ImGui::IsKeyPressed(ImGuiKey_Y)) {
            redo();
        }
    }
    if (camera_ != nullptr) {
        const auto* drawList = ImGui::GetForegroundDrawList();
        ImGui::SetNextWindowPos(ImVec2(14.0F, 28.0F), ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(0.75F);
        ImGui::Begin("Viewport Controls", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing);
        if (ImGui::Button("Reset")) {
            camera_->Reset();
        }
        ImGui::SameLine();
        bool spinEnabled = camera_->IsAutoSpinEnabled();
        if (ImGui::Checkbox("Spin", &spinEnabled)) {
            camera_->SetAutoSpin(spinEnabled);
        }
        ImGui::SameLine();
        bool wireframe = viewportWireframe_;
        if (ImGui::Checkbox("Wireframe", &wireframe)) {
            viewportWireframe_ = wireframe;
        }
        ImGui::SameLine();
        bool graticule = viewportGraticule_;
        if (ImGui::Checkbox("Graticule", &graticule)) {
            viewportGraticule_ = graticule;
        }
        ImGui::End();
    }

    if (ImGui::BeginMainMenuBar()) {
        if (ImGui::BeginMenu("File")) {
            ImGui::BeginDisabled(projectBusy);
            if (ImGui::MenuItem("Open", "Ctrl+O")) {
                BeginProjectDialog(ProjectAction::Open);
            }
            if (ImGui::MenuItem("Save", "Ctrl+S")) {
                SaveProject(grid);
            }
            if (ImGui::MenuItem("Save As...", "Ctrl+Shift+S")) {
                BeginProjectDialog(ProjectAction::Save);
            }
            if (ImGui::BeginMenu("Export", grid.HasActiveLayer())) {
                if (ImGui::MenuItem("Export data...")) {
                    BeginProjectDialog(ProjectAction::Export);
                }
                if (ImGui::MenuItem("Export Image...")) {
                    BeginProjectDialog(ProjectAction::ExportImage);
                }
                ImGui::EndMenu();
            }
            if (ImGui::MenuItem("Planet...")) {
                planetDialog_.Open(grid);
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Open Raster...", "Ctrl+Shift+O", false, grid.HasActiveLayer())) {
                rasterDialogTarget_ = RasterDialogTarget::Global;
                rasterOpen_ = true;
                errorMessage_.clear();
            }
            ImGui::EndDisabled();
            if (ImGui::MenuItem("Settings...")) {
                settingsOpen_ = true;
                errorMessage_.clear();
            }
            ImGui::Separator();
            requestExit = ImGui::MenuItem("Exit");
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Edit")) {
            ImGui::BeginDisabled(!undoStack_.CanUndo());
            if (ImGui::MenuItem("Undo", "Ctrl+Z")) {
                undo();
            }
            ImGui::EndDisabled();
            ImGui::BeginDisabled(!undoStack_.CanRedo());
            if (ImGui::MenuItem("Redo", "Ctrl+Y")) {
                redo();
            }
            ImGui::EndDisabled();
            ImGui::Separator();
            RenderEditActions(grid, renderer, projectBusy);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Select")) {
            if (ImGui::MenuItem("Radius Selection", nullptr,
                                selectionMode_ == SelectionMode::Radius)) {
                SetSelectionMode(selectionMode_ == SelectionMode::Radius
                                     ? SelectionMode::None : SelectionMode::Radius);
            }
            if (ImGui::MenuItem("Polygon Selection", nullptr,
                                selectionMode_ == SelectionMode::Polygon)) {
                SetSelectionMode(selectionMode_ == SelectionMode::Polygon
                                     ? SelectionMode::None : SelectionMode::Polygon);
            }
            if (ImGui::MenuItem("By value...")) {
                valueSelectionOpen_ = true;
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Clear Selection")) {
                const auto snapshot = grid.GetSnapshot();
                if (snapshot->HasSelection()) {
                    auto before = selectionWeightsOf(*snapshot);
                    std::vector<float> after;
                    if (computeBackendPreference_ == ComputeBackendPreference::Gpu) {
                        if (!computeContext_) {
                            computeContext_ = std::make_unique<ComputeContext>();
                        }
                        const auto shaderDirectory =
                            colorMapDirectory_.parent_path().parent_path() / "shaders/compute";
                        after = computeContext_->ApplySelection(
                            SelectionComputeOperation::Clear, snapshot, before,
                            0.0, 0.0, 0.0, shaderDirectory);
                    } else {
                        after.assign(before.size(), 0.0F);
                    }
                    undoStack_.Execute(std::make_unique<SelectionCommand>(
                        grid, renderer, std::move(before), true, std::move(after), false));
                }
            }
            if (ImGui::MenuItem("Invert Selection")) {
                const auto snapshot = grid.GetSnapshot();
                auto before = selectionWeightsOf(*snapshot);
                std::vector<float> after;
                if (computeBackendPreference_ == ComputeBackendPreference::Gpu) {
                    if (!computeContext_) {
                        computeContext_ = std::make_unique<ComputeContext>();
                    }
                    const auto shaderDirectory =
                        colorMapDirectory_.parent_path().parent_path() / "shaders/compute";
                    after = computeContext_->ApplySelection(
                        SelectionComputeOperation::Invert, snapshot, before,
                        0.0, 0.0, 0.0, shaderDirectory);
                } else {
                    after = before;
                    if (snapshot->HasSelection()) {
                        std::transform(after.begin(), after.end(), after.begin(),
                                       [](float weight) { return 1.0F - weight; });
                    } else {
                        std::fill(after.begin(), after.end(), 1.0F);
                    }
                }
                undoStack_.Execute(std::make_unique<SelectionCommand>(
                    grid, renderer, std::move(before), snapshot->HasSelection(),
                    std::move(after), true));
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Brushes")) {
            for (const auto& tool : brushTools_.GetTools()) {
                const std::string name(tool->GetName());
                const bool selected = brushTools_.IsActive() &&
                    brushTools_.GetSelectedTool().GetName() == name;
                if (ImGui::MenuItem(name.c_str(), nullptr, selected)) {
                    SetSelectionMode(SelectionMode::None);
                    brushTools_.SelectTool(name);
                    brushTools_.SetActive(!selected);
                    scriptParameterError_.clear();
                }
                if (ImGui::IsItemHovered()) {
                    const auto entry = std::find_if(scriptLibrary_.entries.begin(), scriptLibrary_.entries.end(),
                        [&](const auto& candidate) { return candidate.file.name == name; });
                    if (entry != scriptLibrary_.entries.end()) {
                        ImGui::SetTooltip("%s\n%s", entry->file.description.c_str(), entry->path.string().c_str());
                    }
                }
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Raster Stamp", nullptr, stampActive_, !projectBusy)) {
                if (pasteActive_) {
                    EndPaste(false);
                    SetSelectionMode(SelectionMode::None);
                    stampActive_ = true;
                } else {
                    const bool activate = !stampActive_;
                    SetSelectionMode(SelectionMode::None);
                    stampActive_ = activate;
                }
            }
            if (ImGui::MenuItem("Refresh brushes", nullptr, false, !stroke_)) {
                RescanScriptLibrary();
            }
            if (!brushLibraryErrors_.empty() && ImGui::BeginMenu("Brush errors")) {
                for (const auto& error : brushLibraryErrors_) {
                    ImGui::TextWrapped("%s", error.c_str());
                }
                ImGui::EndMenu();
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Filter")) {
            if (ImGui::MenuItem("Fill...")) {
                const auto& filter = dynamic_cast<const FillFilter&>(
                    filters_.GetFilter("Fill"));
                pendingFillSettings_ = filter.GetSettings();
                fillFilterError_.clear();
                fillFilterOpen_ = true;
            }
            if (ImGui::BeginMenu("Erosion", grid.HasActiveLayer() && !projectBusy)) {
                if (ImGui::MenuItem("Fill basins...")) {
                    try {
                        ApplyTerrainFilter(filters_.GetFilter("Fill basins"), grid, renderer);
                        fillBasinsError_.clear();
                    } catch (const std::exception& error) {
                        fillBasinsError_ = error.what();
                        fillBasinsErrorOpen_ = true;
                    }
                }
                if (ImGui::MenuItem("Incise flow...")) {
                    const auto& filter = dynamic_cast<const InciseFlowFilter&>(
                        filters_.GetFilter("Incise flow"));
                    pendingInciseFlowSettings_ = filter.GetSettings();
                    inciseFlowError_.clear();
                    inciseFlowOpen_ = true;
                }
                if (ImGui::MenuItem("Precipiton diffusion...")) {
                    const auto& filter = dynamic_cast<const PrecipitonFilter&>(
                        filters_.GetFilter("Precipiton diffusion"));
                    pendingPrecipitonSettings_ = filter.GetSettings();
                    precipitonError_.clear();
                    precipitonOpen_ = true;
                }
                if (ImGui::MenuItem("Thermal weathering...")) {
                    const auto& filter = dynamic_cast<const ThermalWeatheringFilter&>(
                        filters_.GetFilter("Thermal weathering"));
                    pendingThermalWeatheringSettings_ = filter.GetSettings();
                    thermalWeatheringError_.clear();
                    thermalWeatheringOpen_ = true;
                }
                if (ImGui::MenuItem("Glacial erosion...")) {
                    const auto& filter = dynamic_cast<const GlacialErosionFilter&>(
                        filters_.GetFilter("Glacial erosion"));
                    pendingGlacialErosionSettings_ = filter.GetSettings();
                    glacialErosionError_.clear();
                    glacialErosionOpen_ = true;
                }
                if (ImGui::MenuItem("Cratonic directional grooving...")) {
                    const auto& filter = dynamic_cast<const CratonicGroovingFilter&>(
                        filters_.GetFilter("Cratonic directional grooving"));
                    pendingCratonicGroovingSettings_ = filter.GetSettings();
                    cratonicGroovingError_.clear();
                    cratonicGroovingOpen_ = true;
                }
                if (ImGui::MenuItem("Cratonic scour and planation...")) {
                    const auto& filter = dynamic_cast<const CratonicScourFilter&>(
                        filters_.GetFilter("Cratonic scour and planation"));
                    pendingCratonicScourSettings_ = filter.GetSettings();
                    cratonicScourError_.clear();
                    cratonicScourOpen_ = true;
                }
                ImGui::EndMenu();
            }
            if (ImGui::MenuItem("Absolute Magnitude Noise...", nullptr, false,
                                grid.HasActiveLayer() && !projectBusy)) {
                const auto& filter = dynamic_cast<const AbsoluteMagnitudeNoiseFilter&>(
                    filters_.GetFilter("Absolute Magnitude Noise"));
                pendingNoiseAmplitudeFeet_ = filter.GetAmplitudeFeet();
                absoluteMagnitudeNoiseError_.clear();
                absoluteMagnitudeNoiseOpen_ = true;
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Mesh")) {
            const auto snapshot = grid.GetSnapshot();
            ImGui::BeginDisabled(!snapshot->HasSelection());
            if (ImGui::MenuItem("Refine Selection")) {
                try {
                    const auto validity = grid.HasActiveLayer() ? grid.GetElevationLayer().GetValidity()
                                                                : std::span<const std::uint8_t>{};
                    auto refined = snapshot->RefineSelectedRegion(0, validity);
                    if (refined) {
                        undoStack_.Execute(std::make_unique<AdaptiveMeshCommand>(
                            grid, renderer, snapshot, std::move(refined)));
                        meshError_.clear();
                    } else {
                        meshError_ = "No selected faces are available for refinement.";
                        meshErrorOpen_ = true;
                    }
                } catch (const std::exception& error) {
                    meshError_ = error.what();
                    meshErrorOpen_ = true;
                }
            }
            if (ImGui::MenuItem("Coarsen Flat Selection")) {
                try {
                    const auto validity = grid.HasActiveLayer() ? grid.GetElevationLayer().GetValidity()
                                                                : std::span<const std::uint8_t>{};
                    auto coarsened = snapshot->CoarsenSelectedRegion(1.0F, 0, validity);
                    if (coarsened) {
                        undoStack_.Execute(std::make_unique<AdaptiveMeshCommand>(
                            grid, renderer, snapshot, std::move(coarsened)));
                        meshError_.clear();
                    } else {
                        meshError_ = "No selected, locally uniform vertices are available for coarsening.";
                        meshErrorOpen_ = true;
                    }
                } catch (const std::exception& error) {
                    meshError_ = error.what();
                    meshErrorOpen_ = true;
                }
            }
            ImGui::EndDisabled();
            if (ImGui::MenuItem("Optimise...", nullptr, false, !projectBusy)) {
                optimiseGridError_.clear();
                optimiseGridOpen_ = true;
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("View")) {
            const auto projection = camera_ == nullptr ? ViewProjection::Orthographic
                                                       : camera_->GetProjection();
            if (ImGui::BeginMenu("Projection")) {
                if (ImGui::MenuItem("Orthographic", nullptr,
                                    projection == ViewProjection::Orthographic) && camera_ != nullptr) {
                    camera_->SetProjection(ViewProjection::Orthographic);
                }
                if (ImGui::MenuItem("Equirectangular", nullptr,
                                    projection == ViewProjection::Equirectangular) && camera_ != nullptr) {
                    camera_->SetProjection(ViewProjection::Equirectangular);
                }
                ImGui::EndMenu();
            }
            if (ImGui::MenuItem("Density map", nullptr, densityMapEnabled_)) {
                densityMapEnabled_ = !densityMapEnabled_;
                renderer.SetDensityEnabled(densityMapEnabled_);
            }
            if (densityMapEnabled_) {
                float densityOpacityPercent = densityMapOpacity_ * 100.0F;
                if (ImGui::SliderFloat("Density opacity", &densityOpacityPercent, 0.0F, 100.0F,
                                       "%.0f%%")) {
                    densityMapOpacity_ = std::clamp(densityOpacityPercent / 100.0F, 0.0F, 1.0F);
                    renderer.SetDensityOpacity(densityMapOpacity_);
                }
            }
            ImGui::BeginDisabled(!grid.HasActiveLayer());
            if (ImGui::BeginMenu("Legend")) {
                const auto renderColorMapChoices = [&](const char* label, bool selected) {
                    if (!ImGui::BeginMenu(label)) {
                        return;
                    }
                    if (colorMapDirectory_.empty()) {
                        ImGui::TextDisabled("No colour map directory configured");
                    } else {
                        try {
                            std::vector<std::filesystem::path> maps;
                            for (const auto& entry :
                                 std::filesystem::directory_iterator(colorMapDirectory_)) {
                                if (entry.is_regular_file() && entry.path().extension() == ".map") {
                                    maps.push_back(entry.path());
                                }
                            }
                            std::sort(maps.begin(), maps.end());
                            if (maps.empty()) {
                                ImGui::TextDisabled("No colour maps available");
                            }
                            for (const auto& path : maps) {
                                const auto name = path.filename().string();
                                const bool active = selected ? selectionColorMapName_ == name
                                                             : colorMapName_ == name;
                                if (!ImGui::MenuItem(name.c_str(), nullptr, active)) {
                                    continue;
                                }
                                try {
                                    auto map = ColorMap::Load(path);
                                    if (selected) {
                                        renderer.SetSelectionColorMap(map);
                                        selectionColorMapName_ = name;
                                        grid.GetElevationLayer().SetSelectionColorMap(name);
                                    } else {
                                        renderer.SetColorMap(map);
                                        colorMapName_ = name;
                                        grid.GetElevationLayer().SetColorMap(name);
                                    }
                                } catch (const std::exception& error) {
                                    legendError_ = error.what();
                                    legendErrorOpen_ = true;
                                }
                            }
                        } catch (const std::exception& error) {
                            legendError_ = error.what();
                            legendErrorOpen_ = true;
                        }
                    }
                    ImGui::EndMenu();
                };
                renderColorMapChoices("Unselected points", true);
                renderColorMapChoices("Selected points", false);
                ImGui::EndMenu();
            }
            ImGui::EndDisabled();
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Layer")) {
            if (ImGui::MenuItem("Properties", nullptr, false, grid.HasActiveLayer())) {
                OpenLayerProperties(grid.GetElevationLayer());
            }
            if (ImGui::MenuItem("Export layer...", nullptr, false,
                                grid.HasActiveLayer() && !projectBusy)) {
                BeginProjectDialog(ProjectAction::ExportLayer);
            }
            if (ImGui::MenuItem("Duplicate Layer", nullptr, false,
                                grid.HasActiveLayer() && !stroke_ && !selectionStroke_)) {
                try {
                    grid.DuplicateLayer(grid.GetActiveLayer().GetName());
                    selectedLayerNames_.clear();
                    undoStack_.Clear();
                    ApplyActiveLayerColorMaps(grid, renderer);
                    renderer.UpdateSelection(grid.GetSnapshot()->GetVertices(),
                                             grid.GetSnapshot()->HasSelection());
                    nameEditLayer_ = nullptr;
                    layerError_.clear();
                } catch (const std::exception& error) {
                    layerError_ = error.what();
                }
            }
            bool mergeDownEnabled = false;
            if (grid.HasActiveLayer()) {
                for (std::size_t index = 0; index + 1 < grid.GetLayers().size(); ++index) {
                    if (grid.GetLayers()[index].get() == &grid.GetElevationLayer() &&
                        grid.GetLayers()[index]->GetType() ==
                            grid.GetLayers()[index + 1]->GetType()) {
                        mergeDownEnabled = true;
                        break;
                    }
                }
            }
            if (ImGui::MenuItem("Merge down", nullptr, false,
                                mergeDownEnabled && !stroke_ && !selectionStroke_)) {
                try {
                    undoStack_.Execute(std::make_unique<MergeDownCommand>(grid, renderer));
                    selectedLayerNames_.clear();
                    nameEditLayer_ = nullptr;
                    SyncLayerStack(grid, renderer);
                    renderer.UpdateSelection(grid.GetSnapshot()->GetVertices(),
                                             grid.GetSnapshot()->HasSelection());
                    layerError_.clear();
                } catch (const std::exception& error) {
                    layerError_ = error.what();
                }
            }
            if (ImGui::MenuItem("Delete Layer", nullptr, false,
                                grid.GetLayers().size() > 1 &&
                                (grid.HasActiveLayer() || !selectedLayerNames_.empty()))) {
                pendingLayerDeletions_.clear();
                if (!selectedLayerNames_.empty()) {
                    for (const auto& layer : grid.GetLayers()) {
                        const std::string name(layer->GetName());
                        if (selectedLayerNames_.count(name) &&
                            pendingLayerDeletions_.size() < grid.GetLayers().size() - 1) {
                            pendingLayerDeletions_.push_back(name);
                        }
                    }
                }
                if (pendingLayerDeletions_.empty() && grid.HasActiveLayer()) {
                    pendingLayerDeletions_.push_back(
                        std::string(grid.GetActiveLayer().GetName()));
                }
                deleteLayerDialogOpen_ = true;
            }
            ImGui::EndMenu();
        }
        ImGui::EndMainMenuBar();
    }

    RenderLayerPanel(grid, renderer);

    if (legendErrorOpen_) {
        ImGui::OpenPopup("Legend Error");
        legendErrorOpen_ = false;
    }
    if (ImGui::BeginPopupModal("Legend Error", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextWrapped("%s", legendError_.c_str());
        if (ImGui::Button("Close")) {
            legendError_.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (meshErrorOpen_) {
        ImGui::OpenPopup("Mesh Operation");
        meshErrorOpen_ = false;
    }
    if (ImGui::BeginPopupModal("Mesh Operation", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextWrapped("%s", meshError_.c_str());
        if (ImGui::Button("Close")) {
            meshError_.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (rasterOpen_) {
        NavigateRasterDirectory(rasterBrowser_.GetDirectory());
        ImGui::OpenPopup("Open Raster");
        rasterOpen_ = false;
    }
    ImGui::SetNextWindowSize(ImVec2(640.0F, 320.0F), ImGuiCond_FirstUseEver);
    if (ImGui::BeginPopupModal("Open Raster")) {
        const auto& directory = rasterBrowser_.GetDirectory();
        ImGui::TextWrapped("Folder: %s", directory.string().c_str());
        ImGui::BeginDisabled(directory.empty() || directory == directory.root_path());
        if (ImGui::Button("Up")) {
            NavigateRasterDirectory(directory.parent_path());
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Refresh")) {
            NavigateRasterDirectory(directory);
        }
        ImGui::TextWrapped("Supported images: PNG, JPEG, BMP, TGA, TIFF, PSD, GIF, HDR, PIC, "
                           "binary PPM/PGM/PNM. %s",
                           rasterDialogTarget_ == RasterDialogTarget::Global ?
                           "Select an equirectangular raster." : "Select a stamp image.");

        bool openSelection = false;
        std::filesystem::path nextDirectory;
        const auto selectionText = "Selected: " + selectedRasterPath_.filename().string();
        const float footerWidth = ImGui::GetContentRegionAvail().x;
        float footerHeight = ImGui::CalcTextSize(selectionText.c_str(), nullptr, false,
                                                footerWidth).y +
                             ImGui::GetFrameHeightWithSpacing() +
                             3.0F * ImGui::GetStyle().ItemSpacing.y;
        if (!errorMessage_.empty()) {
            footerHeight += ImGui::CalcTextSize(errorMessage_.c_str(), nullptr, false,
                                               footerWidth).y +
                            ImGui::GetStyle().ItemSpacing.y;
        }
        const float listHeight = std::max(80.0F, ImGui::GetContentRegionAvail().y - footerHeight);
        if (ImGui::BeginChild("RasterFiles", ImVec2(0.0F, listHeight), true)) {
            if (rasterBrowser_.GetEntries().empty()) {
                ImGui::TextUnformatted("No folders or supported raster files.");
            }
            for (const auto& entry : rasterBrowser_.GetEntries()) {
                const auto name = entry.path.filename().string();
                ImGui::PushID(&entry);
                const auto textPosition = ImGui::GetCursorScreenPos();
                const bool selected = entry.path == selectedRasterPath_;
                if (ImGui::Selectable("##entry", selected, ImGuiSelectableFlags_AllowDoubleClick)) {
                    selectedRasterPath_ = entry.path;
                    selectedRasterIsDirectory_ = entry.isDirectory;
                    errorMessage_.clear();
                    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                        if (entry.isDirectory) {
                            nextDirectory = entry.path;
                        } else {
                            openSelection = true;
                        }
                    }
                }
                // Draw filenames literally, including ImGui's special "##" sequences.
                const auto label = (entry.isDirectory ? "[Folder] " : "") + name;
                ImGui::GetWindowDrawList()->AddText(textPosition,
                    ImGui::GetColorU32(ImGuiCol_Text), label.c_str());
                ImGui::PopID();
            }
        }
        ImGui::EndChild();
        if (!nextDirectory.empty()) {
            NavigateRasterDirectory(nextDirectory);
        }
        ImGui::TextWrapped("Selected: %s", selectedRasterPath_.filename().string().c_str());
        if (!errorMessage_.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0F, 0.35F, 0.3F, 1.0F));
            ImGui::TextWrapped("%s", errorMessage_.c_str());
            ImGui::PopStyleColor();
        }
        ImGui::BeginDisabled(selectedRasterPath_.empty());
        openSelection |= ImGui::Button(selectedRasterIsDirectory_ ? "Open Folder" : "Open");
        openSelection |= !selectedRasterPath_.empty() && ImGui::IsKeyPressed(ImGuiKey_Enter);
        ImGui::EndDisabled();
        if (openSelection && selectedRasterIsDirectory_) {
            NavigateRasterDirectory(selectedRasterPath_);
        } else if (openSelection) {
            try {
                const auto path = selectedRasterPath_;
                if (rasterDialogTarget_ != RasterDialogTarget::Global) {
                    LoadStampImage(rasterDialogTarget_ == RasterDialogTarget::StampMask, path);
                    if (!stampError_.empty()) throw std::runtime_error(stampError_);
                    errorMessage_.clear();
                    ImGui::CloseCurrentPopup();
                } else {
                auto loaded = std::make_shared<ElevationRaster>(ElevationRaster::Load(path));
                std::vector<float> elevations;
                if (computeBackendPreference_ == ComputeBackendPreference::Gpu) {
                    if (!computeContext_) {
                        computeContext_ = std::make_unique<ComputeContext>();
                    }
                    const auto shaderDirectory =
                        colorMapDirectory_.parent_path().parent_path() / "shaders/compute";
                    elevations = loaded->SampleElevations(
                        *grid.GetSnapshot(), *computeContext_, shaderDirectory);
                } else {
                    elevations = loaded->SampleElevations(*grid.GetSnapshot());
                }
                std::vector<float> previousElevations;
                const auto& previousVertices = grid.GetSnapshot()->GetVertices();
                previousElevations.reserve(previousVertices.size());
                for (const auto& vertex : previousVertices) {
                    previousElevations.push_back(vertex.elevation);
                }
                undoStack_.Execute(std::make_unique<RasterImportCommand>(
                    *this, grid, renderer, std::move(previousElevations),
                    std::move(elevations),
                    std::vector<std::uint8_t>(grid.GetElevationLayer().GetValidity().begin(),
                                              grid.GetElevationLayer().GetValidity().end()),
                    loaded->SampleValidity(*grid.GetSnapshot()),
                    raster_, loadedRasterPath_, loaded, path));
                errorMessage_.clear();
                ImGui::CloseCurrentPopup();
                }
            } catch (const std::exception& error) {
                errorMessage_ = error.what();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            errorMessage_.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (raster_) {
        ImGui::SetNextWindowBgAlpha(0.75F);
        ImGui::Begin("Raster", nullptr, ImGuiWindowFlags_AlwaysAutoResize |
                                       ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing);
        ImGui::Text("%s (%d x %d)", loadedRasterPath_.filename().string().c_str(),
                    raster_->GetWidth(), raster_->GetHeight());
        ImGui::End();
    }

    if (settingsOpen_) {
        pendingRaiseLowerRate_ = brushTools_.GetSettings().raiseLowerRate;
        pendingComputeBackend_ = computeBackendPreference_;
        pendingGraticuleColor_ = graticuleColor_;
        pendingHighlightedGraticuleColor_ = highlightedGraticuleColor_;
        pendingWireframeColor_ = wireframeColor_;
        pendingWireframeSelectedColor_ = wireframeSelectedColor_;
        ImGui::OpenPopup("Settings");
        settingsOpen_ = false;
    }
    if (ImGui::BeginPopupModal("Settings", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        float poissonVariability = static_cast<float>(options_.poissonVariability);
        if (ImGui::SliderFloat("Poisson Variability (J)", &poissonVariability,
                               0.0F, 1.0F, "%.2f")) {
            options_.poissonVariability = poissonVariability;
        }
        ImGui::InputDouble("Raise/Lower speed (units/s)", &pendingRaiseLowerRate_,
                           1.0, 1024.0, "%.0f");
        int computeBackend = static_cast<int>(pendingComputeBackend_);
        if (ImGui::Combo("Compute backend", &computeBackend, "Auto\0CPU\0GPU\0")) {
            pendingComputeBackend_ = static_cast<ComputeBackendPreference>(computeBackend);
        }
        ImGui::TextWrapped("GPU runs the G2 filters, histograms, and value/polygon selection; brushes and radius selection always run on the CPU.");
        ImGui::ColorEdit3("Graticule colour", glm::value_ptr(pendingGraticuleColor_));
        ImGui::ColorEdit3("Highlighted graticule colour",
                          glm::value_ptr(pendingHighlightedGraticuleColor_));
        ImGui::ColorEdit3("Wireframe colour (unselected)",
                          glm::value_ptr(pendingWireframeColor_));
        ImGui::ColorEdit3("Wireframe colour (selected)",
                          glm::value_ptr(pendingWireframeSelectedColor_));
        const auto currentOptions = grid.GetSnapshot()->GetOptions();
        const bool samplingChanged = options_.pointCount != currentOptions.pointCount ||
            options_.poissonVariability != currentOptions.poissonVariability ||
            options_.seed != currentOptions.seed ||
            options_.relaxationIterations != currentOptions.relaxationIterations;
        warnBeforeClearingHistory(samplingChanged, undoStack_);
        if (!errorMessage_.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0F, 0.35F, 0.3F, 1.0F));
            ImGui::TextWrapped("%s", errorMessage_.c_str());
            ImGui::PopStyleColor();
        }
        if (ImGui::Button("Apply")) {
            try {
                if (!std::isfinite(pendingRaiseLowerRate_) || pendingRaiseLowerRate_ <= 0.0) {
                    throw std::invalid_argument("Raise/Lower speed must be finite and positive.");
                }
                brushTools_.GetSettings().raiseLowerRate = pendingRaiseLowerRate_;
                computeBackendPreference_ = pendingComputeBackend_;
                renderer.SetGraticuleColors(pendingGraticuleColor_,
                                            pendingHighlightedGraticuleColor_);
                renderer.SetWireframeColors(pendingWireframeColor_,
                                            pendingWireframeSelectedColor_);
                wireframeColor_ = pendingWireframeColor_;
                wireframeSelectedColor_ = pendingWireframeSelectedColor_;
                graticuleColor_ = pendingGraticuleColor_;
                highlightedGraticuleColor_ = pendingHighlightedGraticuleColor_;
                errorMessage_.clear();
                if (samplingChanged) {
                    StartGridGeneration(grid, renderer, GridTransfer::ReloadRaster);
                }
                ImGui::CloseCurrentPopup();
            } catch (const std::exception& error) {
                errorMessage_ = error.what();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (!gridFuture_.valid()) {
        RenderProjectDialogs(grid, renderer);
    }
    if (gridFuture_.valid()) {
        RenderGridProgressDialog();
        return requestExit;
    }
    const bool projectModal = ImGui::IsPopupOpen("Project File") ||
        ImGui::IsPopupOpen("Planet") || ImGui::IsPopupOpen("Project Error");
    const bool valueSelectionDialog = valueSelectionOpen_ || ImGui::IsPopupOpen("Select By Value");
    RenderValueSelectionDialog(grid, renderer);
    const bool fillFilterDialog = fillFilterOpen_ || ImGui::IsPopupOpen("Fill Filter");
    RenderFillFilterDialog(grid, renderer);
    const bool inciseFlowDialog = inciseFlowOpen_ || ImGui::IsPopupOpen("Incise Flow");
    RenderInciseFlowDialog(grid, renderer);
    const bool precipitonDialog = precipitonOpen_ || ImGui::IsPopupOpen("Precipiton Diffusion");
    RenderPrecipitonDialog(grid, renderer);
    const bool thermalWeatheringDialog = thermalWeatheringOpen_ ||
        ImGui::IsPopupOpen("Thermal Weathering");
    RenderThermalWeatheringDialog(grid, renderer);
    const bool glacialErosionDialog = glacialErosionOpen_ ||
        ImGui::IsPopupOpen("Glacial Erosion");
    RenderGlacialErosionDialog(grid, renderer);
    const bool cratonicGroovingDialog = cratonicGroovingOpen_ ||
        ImGui::IsPopupOpen("Cratonic Directional Grooving");
    RenderCratonicGroovingDialog(grid, renderer);
    const bool cratonicScourDialog = cratonicScourOpen_ ||
        ImGui::IsPopupOpen("Cratonic Scour and Planation");
    RenderCratonicScourDialog(grid, renderer);
    const bool noiseDialog = absoluteMagnitudeNoiseOpen_ ||
        ImGui::IsPopupOpen("Absolute Magnitude Noise");
    RenderAbsoluteMagnitudeNoiseDialog(grid, renderer);
    const bool optimiseDialog = optimiseGridOpen_ || ImGui::IsPopupOpen("Optimise Grid");
    RenderOptimiseGridDialog(grid, renderer);
    if (fillBasinsErrorOpen_) {
        ImGui::OpenPopup("Fill Basins Error");
        fillBasinsErrorOpen_ = false;
    }
    if (ImGui::BeginPopupModal("Fill Basins Error", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextWrapped("%s", fillBasinsError_.c_str());
        if (ImGui::Button("OK") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    const bool fillBasinsDialog = ImGui::IsPopupOpen("Fill Basins Error");
    RenderGridProgressDialog();
    if (pasteActive_ && ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        EndPaste(true, false);
    } else if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        transformMode_ = TransformMode::None;
    }
    if (!ImGui::IsPopupOpen("Open Raster") && !ImGui::IsPopupOpen("Settings") &&
        !valueSelectionDialog && !fillFilterDialog && !fillBasinsDialog &&
        !inciseFlowDialog && !precipitonDialog && !thermalWeatheringDialog &&
        !glacialErosionDialog && !cratonicGroovingDialog && !cratonicScourDialog &&
        !noiseDialog && !optimiseDialog && !projectModal) {
        if (!pasteActive_) {
            RenderBrushPanel(grid, renderer);
            RenderStampPanel(grid);
            RenderSelectionPanel();
        }
    }
    const auto& contextIo = ImGui::GetIO();
    if (!contextIo.WantCaptureMouse && !stroke_ && !selectionStroke_ &&
        !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel) &&
        ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        const auto snapshot = grid.GetSnapshot();
        if (snapshot->HasSelection()) {
            const auto projection = camera_ ? camera_->GetProjection() : ViewProjection::Orthographic;
            const auto point = inspectHoverPoint(contextIo.MousePos, contextIo.DisplaySize,
                                                 modelMatrix, zoom, projection);
            if (point && snapshot->GetVertices()[snapshot->FindNearest(*point)].selectionWeight > 0.0F) {
                ImGui::OpenPopup("Selection Edit Context");
            }
        }
    }
    if (ImGui::BeginPopup("Selection Edit Context")) {
        RenderEditActions(grid, renderer, projectBusy);
        ImGui::EndPopup();
    }
    if (!ImGui::IsPopupOpen("Open Raster") &&
        !valueSelectionDialog && !fillFilterDialog && !fillBasinsDialog &&
        !inciseFlowDialog && !precipitonDialog && !thermalWeatheringDialog &&
        !glacialErosionDialog && !cratonicGroovingDialog && !cratonicScourDialog &&
        !noiseDialog && !optimiseDialog && !projectModal) {
        if (pasteActive_) {
            ProcessPasteInput(grid, renderer, modelMatrix, zoom);
        } else {
            if (BeginSelectionDrag(grid, modelMatrix, zoom)) {
                ProcessPasteInput(grid, renderer, modelMatrix, zoom);
            } else if (transformMode_ == TransformMode::None) {
                ProcessBrushInput(grid, renderer, modelMatrix, zoom);
                ProcessStampInput(grid, renderer, modelMatrix, zoom);
                ProcessSelectionInput(grid, renderer, modelMatrix, zoom);
            }
        }
    }

    const auto& io = ImGui::GetIO();
    if (grid.HasActiveLayer() && !io.WantCaptureMouse &&
        isInsideViewport(io.MousePos, io.DisplaySize)) {
        const auto projection = camera_ == nullptr ? ViewProjection::Orthographic
                               : camera_->GetProjection();
        const auto point = [&] {
            const LatencyProfileScope timing(LatencyStage::HoverPick);
            return inspectHoverPoint(io.MousePos, io.DisplaySize, modelMatrix, zoom, projection);
        }();
        if (point) {
            const auto normalized = glm::normalize(*point);
            const double latitude = glm::degrees(std::atan2(normalized.z,
                std::sqrt(normalized.x * normalized.x + normalized.y * normalized.y)));
            const double longitude = glm::degrees(std::atan2(normalized.y, normalized.x));
            const auto snapshot = grid.GetSnapshot();
            const auto nearestIndex = [&] {
                const LatencyProfileScope timing(LatencyStage::HoverNearest);
                return snapshot->FindNearest(normalized);
            }();
            const auto elevation = grid.FindActiveCompositedElevation(nearestIndex,
                stroke_ ? std::span<const float>(stroke_->working) : std::span<const float>{},
                stroke_ ? std::span<const std::uint8_t>(stroke_->workingValidity)
                        : std::span<const std::uint8_t>{});
            const std::string label = [&] {
                const LatencyProfileScope timing(LatencyStage::HoverFormat);
                return "Lat " + std::to_string(latitude) + "° / Lon " +
                       std::to_string(longitude) + "°\nElev " +
                       (elevation ? std::to_string(*elevation) + " m / " +
                                    std::to_string(*elevation * 3.28083989501312) + " ft"
                                  : "No data");
            }();
            ImGui::SetNextWindowPos(ImVec2(std::min(io.MousePos.x + 18.0F, io.DisplaySize.x - 260.0F),
                                           std::min(io.MousePos.y + 18.0F, io.DisplaySize.y - 80.0F)),
                                    ImGuiCond_Always);
            ImGui::SetNextWindowBgAlpha(0.7F);
            if (ImGui::Begin("Hover Readout", nullptr,
                             ImGuiWindowFlags_NoDecoration |
                             ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoFocusOnAppearing)) {
                ImGui::TextUnformatted(label.c_str());
            }
            ImGui::End();
        }
    }
    return requestExit;
}