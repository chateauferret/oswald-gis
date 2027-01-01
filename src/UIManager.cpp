#include "UIManager.hpp"
#include "ApplicationConfig.hpp"
#include "PlanetDialog.hpp"
#include "LatencyProfile.hpp"
#include "ProjectFile.hpp"
#include "AutomationHost.hpp"
#include "AutomationManagedRunner.hpp"
#include <TextEditor.h>
#include <imcurve_editor.hpp>
#include <ImFileDialog.h>
#include <stb_image.h>

#include <imgui.h>
#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <GLFW/glfw3.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cerrno>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <limits>
#include <numbers>
#include <numeric>
#include <sstream>
#include <random>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <vector>
#include <unistd.h>
#include <sys/stat.h>

struct ValueMappingEditor {
    ImCurveEditor<double> editor{ValueMappingFilter::IdentityCurve()};
    ValueMappingEditor() {
        editor.SetFixedViewport({{-32767.0, -32767.0}, {32767.0, 32767.0}});
        editor.SetPersistence(false);
    }
};

namespace {

TextEditor::LanguageDefinition pythonLanguage() {
    TextEditor::LanguageDefinition definition;
    definition.mName = "Python";
    definition.mKeywords = {"False", "None", "True", "and", "as", "assert", "async", "await",
        "break", "class", "continue", "def", "del", "elif", "else", "except", "finally",
        "for", "from", "global", "if", "import", "in", "is", "lambda", "nonlocal", "not",
        "or", "pass", "raise", "return", "try", "while", "with", "yield", "match", "case"};
    definition.mSingleLineComment = "#";
    definition.mCommentStart = "'''";
    definition.mCommentEnd = "'''";
    using Color = TextEditor::PaletteIndex;
    definition.mTokenRegexStrings = {
        {R"("[^"\\]*(\\.[^"\\]*)*")", Color::String},
        {R"('[^'\\]*(\\.[^'\\]*)*')", Color::String},
        {R"([a-zA-Z_][a-zA-Z0-9_]*)", Color::Identifier},
        {R"([0-9]+(\.[0-9]+)?([eE][+-]?[0-9]+)?)", Color::Number},
        {R"([\[\]{}():.,;+\-*/%=<>!&|^~@])", Color::Punctuation},
    };
    return definition;
}

std::string editorText(const TextEditor& editor) {
    const auto lines = editor.GetTextLines();
    std::string text;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (i) text += '\n';
        text += lines[i];
    }
    return text;
}

const TextEditor::Palette& pythonEditorPalette(int colorScheme) {
    switch (colorScheme) {
    case 1: return TextEditor::GetLightPalette();
    case 2: return TextEditor::GetRetroBluePalette();
    default: return TextEditor::GetDarkPalette();
    }
}
std::string pythonFontName(const ImFont* font) {
    if (!font) return "Default";
    std::string name = font->GetDebugName();
    if (name == "<default>" || name == "<unknown>") return "Default";
    const auto size = name.find(',');
    if (size != std::string::npos) name.resize(size);
    const auto filename = std::filesystem::path(name).stem().string();
    return filename.empty() ? name : filename;
}

bool hasFileExtension(const std::filesystem::path& path, std::string_view extension) {
    auto actual = path.extension().string();
    std::string expected(extension);
    const auto lowercase = [](unsigned char character) { return std::tolower(character); };
    std::transform(actual.begin(), actual.end(), actual.begin(), lowercase);
    std::transform(expected.begin(), expected.end(), expected.begin(), lowercase);
    return actual == expected;
}

std::filesystem::path findPythonBootstrap() {
    if (const char* path = std::getenv("PATH")) {
        std::istringstream entries(path);
        std::string entry;
        while (std::getline(entries, entry, ':')) {
            if (entry.empty()) continue;
            const auto candidate = std::filesystem::absolute(std::filesystem::path(entry) / "python3");
            if (std::filesystem::is_regular_file(candidate) && access(candidate.c_str(), X_OK) == 0)
                return candidate;
        }
    }
    const std::filesystem::path system = "/usr/bin/python3";
    if (std::filesystem::is_regular_file(system) && access(system.c_str(), X_OK) == 0) return system;
    throw std::runtime_error("No python3 interpreter was found on PATH for environment discovery.");
}

std::filesystem::path pythonSettingsPath() {
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    if (xdg && *xdg && std::filesystem::path(xdg).is_absolute())
        return std::filesystem::path(xdg) / "oswald-gis" / "python-environment";
    const char* home = std::getenv("HOME");
    if (!home || !*home) throw std::runtime_error("HOME is not set; Python settings are unavailable.");
    return std::filesystem::path(home) / ".config/oswald-gis/python-environment";
}

std::string shellQuote(const std::string& value) {
    std::string quoted = "'";
    for (char ch : value) quoted += ch == '\'' ? "'\\''" : std::string(1, ch);
    return quoted + "'";
}

GLFWwindow* createComputeWindow() {
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    auto* window = glfwCreateWindow(1, 1, "Background compute", nullptr, nullptr);
    glfwWindowHint(GLFW_VISIBLE, GLFW_TRUE);
    if (!window) throw std::runtime_error("Could not create the background compute context.");
    return window;
}

class ComputeContextBinding {
public:
    explicit ComputeContextBinding(GLFWwindow* window) : bound_(window != nullptr) {
        if (window) {
            glfwMakeContextCurrent(window);
            if (glfwGetCurrentContext() != window) {
                throw std::runtime_error("Could not bind the background compute context.");
            }
        }
    }
    ~ComputeContextBinding() { if (bound_) glfwMakeContextCurrent(nullptr); }
private:
    bool bound_;
};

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

UIManager::UIManager(const GridOptions& options, std::filesystem::path colorMapDirectory,
                     bool showSplash)
    : options_(options), previousOptions_(options),
      colorMapDirectory_(std::move(colorMapDirectory)) {
    splashOpen_ = showSplash;
    splashOptionsVisible_ = showSplash;
    startupGridOptions_ = options;
    const auto aboutPath = ApplicationResourcesDirectory() / "help/about.txt";
    std::ifstream aboutInput(aboutPath, std::ios::binary);
    if (!aboutInput) {
        throw std::runtime_error("Could not read About information: " + aboutPath.string());
    }
    aboutText_.assign(std::istreambuf_iterator<char>(aboutInput), std::istreambuf_iterator<char>());
    if (aboutInput.bad()) {
        throw std::runtime_error("Could not read About information: " + aboutPath.string());
    }
    if (showSplash && glfwGetCurrentContext() != nullptr) {
        const auto splashPath = ApplicationResourcesDirectory() / "images/splash.png";
        int channels = 0;
        unsigned char* pixels = stbi_load(splashPath.string().c_str(), &splashTextureWidth_,
                                          &splashTextureHeight_, &channels, STBI_rgb_alpha);
        if (pixels) {
            glGenTextures(1, &splashTexture_);
            glBindTexture(GL_TEXTURE_2D, splashTexture_);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, splashTextureWidth_, splashTextureHeight_,
                         0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
            glBindTexture(GL_TEXTURE_2D, 0);
            stbi_image_free(pixels);
        }
    }
    auto scripted = std::make_unique<ScriptedBrushTool>();
    scriptedTool_ = scripted.get();
    brushTools_.RegisterTool(std::move(scripted));
    brushTools_.SetActive(false);
    try {
        const auto path = pythonSettingsPath();
        if (std::filesystem::exists(path)) {
            std::ifstream input(path);
            if (!input || !std::getline(input, macroInterpreterPath_))
                throw std::runtime_error("Could not read Python environment setting: " + path.string());
        }
    } catch (const std::exception& error) {
        pythonSettingsError_ = error.what();
    }
    if (const char* home = std::getenv("HOME"); home && *home)
        pythonNewEnvironmentPath_ = (std::filesystem::path(home) / "oswald-python").string();
}

void UIManager::SetBrushScriptDirectory(std::filesystem::path directory) {
    if (stroke_) {
        throw std::logic_error("Finish the current stroke before changing the brush library.");
    }
    brushScriptDirectory_ = std::move(directory);
    RescanScriptLibrary();
}

UIManager::~UIManager() {
    StopManagedMacro();
    if (splashTexture_) {
        glDeleteTextures(1, &splashTexture_);
        splashTexture_ = 0;
    }
    if (editFuture_.valid()) editFuture_.wait();
    if (editTextureFuture_.valid()) editTextureFuture_.wait();
    if (stampFuture_.valid()) stampFuture_.wait();
    if (stampLoadFuture_.valid()) stampLoadFuture_.wait();
    if (stampTextureFuture_.valid()) stampTextureFuture_.wait();
    FinishSelectionStroke(true);
    if (selectionFuture_.valid()) selectionFuture_.wait();
    if (gpuFuture_.valid()) gpuFuture_.wait();
    if (gpuWindow_) glfwDestroyWindow(gpuWindow_);
    FinishBrushStroke(true);
    if (brushFuture_.valid()) brushFuture_.wait();
    if (filterFuture_.valid()) filterFuture_.wait();
    if (filterWindow_) glfwDestroyWindow(filterWindow_);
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

void UIManager::ResetSplash() {
    splashOpen_ = true;
    splashOptionsVisible_ = true;
    startupChoice_ = StartupChoice::Waiting;
    splashActionPending_ = false;
    splashAction_ = SplashAction::None;
}

void UIManager::CompleteSplashAction() {
    splashActionPending_ = false;
    splashAction_ = SplashAction::None;
    splashOpen_ = false;
    splashOptionsVisible_ = false;
}

void UIManager::RenderSplashPanel() {
    if (!splashOpen_) return;

    RenderSplashBackground();
    if (startupAboutOpen_) {
        RenderAboutPanel();
        return;
    }
    if (!splashOptionsVisible_) return;

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    int splashChoice = static_cast<int>(selectedStartupChoice_);
    ImGui::SetNextWindowPos(ImVec2(viewport->Pos.x + viewport->Size.x * 0.5F,
                                   viewport->Pos.y + viewport->Size.y * 0.5F),
                            ImGuiCond_Always, ImVec2(0.5F, 0.5F));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.75F);
    ImGui::SetNextWindowSize(ImVec2(360.0F, 0.0F), ImGuiCond_Always);
    if (ImGui::Begin("Initial Oswald Options", nullptr,
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse |
                         ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::RadioButton("New project", &splashChoice,
                           static_cast<int>(StartupChoice::NewProject));
        ImGui::RadioButton("New project from map", &splashChoice,
                           static_cast<int>(StartupChoice::NewProjectFromMap));
        ImGui::RadioButton("Open existing project", &splashChoice,
                           static_cast<int>(StartupChoice::OpenProject));
        ImGui::RadioButton("Close Oswald", &splashChoice,
                           static_cast<int>(StartupChoice::CloseOswald));
        selectedStartupChoice_ = static_cast<StartupChoice>(splashChoice);
        ImGui::Separator();
        if (ImGui::Button("OK")) {
            splashOptionsVisible_ = false;
            startupChoice_ = selectedStartupChoice_;
        }
        ImGui::SameLine();
        if (ImGui::Button("About Oswald...")) {
            splashOptionsVisible_ = false;
            startupAboutOpen_ = true;
        }
        ImGui::End();
    }
    ImGui::PopStyleVar();
}

void UIManager::RenderSplashBackground() {
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->Pos);
    ImGui::SetNextWindowSize(viewport->Size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
    ImGui::Begin("Oswald Splash", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
    if (splashTexture_) {
        const ImVec2 windowPos = ImGui::GetWindowPos();
        ImGui::GetWindowDrawList()->AddImage(
            reinterpret_cast<ImTextureID>(static_cast<std::uintptr_t>(splashTexture_)),
            windowPos, ImVec2(windowPos.x + viewport->Size.x, windowPos.y + viewport->Size.y),
            ImVec2(0.0F, 0.0F), ImVec2(1.0F, 1.0F));
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
}

void UIManager::RenderAboutPanel() {
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(viewport->Pos.x + viewport->Size.x * 0.5F,
                                   viewport->Pos.y + viewport->Size.y * 0.5F),
                            ImGuiCond_Always, ImVec2(0.5F, 0.5F));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.75F);
    ImGui::SetNextWindowSize(ImVec2(520.0F, 0.0F), ImGuiCond_Always);
    if (ImGui::Begin("About Oswald...", nullptr,
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse |
                         ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextWrapped("%s", aboutText_.c_str());
        ImGui::Spacing();
        if (ImGui::Button("OK")) {
            if (startupAboutOpen_) {
                startupAboutOpen_ = false;
                splashOptionsVisible_ = true;
            } else {
                applicationAboutOpen_ = false;
            }
        }
        ImGui::End();
    }
    ImGui::PopStyleVar();
}

UIManager::StartupChoice UIManager::RenderStartup() {
    RenderSplashPanel();
    if (startupChoice_ == StartupChoice::NewProject ||
        startupChoice_ == StartupChoice::NewProjectFromMap) {
        if (!startupSettingsStarted_) {
            planetDialog_.OpenNewProject(startupGridOptions_);
            startupSettingsStarted_ = true;
        }
        bool cancelled = false;
        const auto request = planetDialog_.RenderNewProject(colorMapDirectory_, cancelled);
        if (request) {
            startupGridOptions_ = request->options;
            startupPlanetRequest_ = request;
            startupChoice_ = selectedStartupChoice_;
        } else if (cancelled) {
            startupSettingsStarted_ = false;
            startupChoice_ = StartupChoice::Waiting;
            ResetSplash();
        } else {
            return StartupChoice::Waiting;
        }
    }
    return startupChoice_;
}

void UIManager::StartStartupAction(StartupChoice choice, SphericalGrid& grid,
                                   GlobeRenderer& renderer) {
    splashOpen_ = false;
    splashOptionsVisible_ = false;
    const bool settingsAlreadyApplied = startupPlanetRequest_.has_value();
    if (startupPlanetRequest_) {
        auto metadata = grid.GetMetadata();
        metadata.description = startupPlanetRequest_->metadata.description;
        metadata.author = startupPlanetRequest_->metadata.author;
        grid.SetMetadata(std::move(metadata));
        if (!colorMapDirectory_.empty()) {
            densityColorMapName_ = startupPlanetRequest_->densityColorMap;
            renderer.SetDensityColorMap(GetColorMap(densityColorMapName_));
            densityColorMapConfigured_ = true;
        }
        startupPlanetRequest_.reset();
    }
    if (choice == StartupChoice::NewProjectFromMap && settingsAlreadyApplied) {
        splashAction_ = SplashAction::OpenRaster;
        splashActionPending_ = true;
        rasterDialogTarget_ = RasterDialogTarget::Global;
        rasterOpen_ = true;
    } else if (choice == StartupChoice::NewProject && settingsAlreadyApplied) {
        CompleteSplashAction();
    } else if (choice == StartupChoice::NewProject ||
               choice == StartupChoice::NewProjectFromMap) {
        splashAction_ = SplashAction::Planet;
        splashActionPending_ = true;
        planetDialog_.Open(grid);
    } else if (choice == StartupChoice::OpenProject) {
        splashAction_ = SplashAction::OpenProject;
        splashActionPending_ = true;
        BeginProjectDialog(ProjectAction::Open);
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
        extentError_ = error.what();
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
    (void)renderer;
    try {
        auto settings = brushTools_.GetSettings();
        settings.coverage = BrushCoverage::Selection;
        StartBrushStroke(grid);
        QueueBrushDab(brushTools_.GetSelectedTool(), settings, {0.0, 0.0, 1.0}, 1.0);
        FinishBrushStroke();
    } catch (const std::exception& error) {
        brushError_ = std::string("Fill selection failed: ") + error.what();
        FinishBrushStroke(true);
    }
}

void UIManager::ReportStampError(std::string error) {
    stampError_ = std::move(error);
    if (!stampActive_) {
        projectError_ = stampError_;
        projectErrorOpen_ = true;
    }
}

void UIManager::LoadStampImage(bool mask, const std::filesystem::path& path, bool fromBrowser) {
    try {
        if (stampLoadFuture_.valid()) throw std::logic_error("A stamp image is already loading.");
        stampLoadingPath_ = path;
        stampLoadFuture_ = std::async(std::launch::async, [mask, path] {
            return StampLoad{std::make_shared<const StampRaster>(StampRaster::Load(path)), path, mask};
        });
        stampLoadingMask_ = mask;
        stampLoadFromBrowser_ = fromBrowser;
        stampError_.clear();
    } catch (const std::exception& error) {
        if (!stampLoadFuture_.valid()) {
            if (mask) stampMask_.reset();
            else stampImage_.reset();
            stampTextureDirty_ = true;
        }
        ReportStampError(error.what());
    }
}

void UIManager::PollStampLoad() {
    if (!stampLoadFuture_.valid() ||
        stampLoadFuture_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    try {
        auto loaded = stampLoadFuture_.get();
        if (loaded.mask) {
            stampMask_ = std::move(loaded.image);
            stampMaskPath_ = loaded.path.string();
        } else {
            stampImage_ = std::move(loaded.image);
            stampPath_ = loaded.path.string();
        }
        stampError_.clear();
    } catch (const std::exception& error) {
        if (stampLoadingMask_) stampMask_.reset();
        else stampImage_.reset();
        if (stampLoadFromBrowser_) {
            stampError_ = error.what();
            const auto directory = stampLoadingPath_.parent_path();
            if (!directory.empty() && directory != rasterBrowser_.GetDirectory()) {
                NavigateRasterDirectory(directory);
            }
            rasterDialogTarget_ = stampLoadingMask_ ? RasterDialogTarget::StampMask : RasterDialogTarget::Stamp;
            selectedRasterPath_ = stampLoadingPath_;
            selectedRasterIsDirectory_ = false;
            errorMessage_ = stampError_;
            rasterOpen_ = reopenRasterError_ = true;
        } else {
            ReportStampError(error.what());
        }
    }
    stampTextureDirty_ = true;
}

void UIManager::UpdateStampTexture() {
    if (stampTextureFuture_.valid()) {
        if (stampTextureFuture_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        try {
            auto texture = stampTextureFuture_.get();
            if (!stampTextureDirty_) {
                glCreateTextures(GL_TEXTURE_2D, 1, &stampTexture_);
                if (!stampTexture_) throw std::runtime_error("Cannot create stamp preview texture.");
                glTextureStorage2D(stampTexture_, 1, GL_RGBA8, texture.width, texture.height);
                glTextureSubImage2D(stampTexture_, 0, 0, 0, texture.width, texture.height, GL_RGBA,
                                   GL_UNSIGNED_BYTE, texture.pixels.data());
                glTextureParameteri(stampTexture_, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTextureParameteri(stampTexture_, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTextureParameteri(stampTexture_, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTextureParameteri(stampTexture_, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                if (glGetError() != GL_NO_ERROR) throw std::runtime_error("Cannot upload stamp preview texture.");
            }
        } catch (const std::exception& error) {
            if (!stampTextureDirty_) ReportStampError(error.what());
            if (stampTexture_) glDeleteTextures(1, &stampTexture_);
            stampTexture_ = 0;
        }
    }
    if (!stampTextureDirty_) return;
    stampTextureDirty_ = false;
    if (stampTexture_) {
        glDeleteTextures(1, &stampTexture_);
        stampTexture_ = 0;
    }
    if (!stampImage_) return;
    try {
        stampTextureFuture_ = std::async(std::launch::async,
            [image = stampImage_, mask = stampMask_, settings = stampSettings_] {
                const RasterStamp stamp(*image, mask.get(), settings, {0.0, -1.0, 0.0}, 6371.0);
                const double factor = std::min(1.0, 512.0 / std::max(image->Width(), image->Height()));
                const int width = std::max(1, static_cast<int>(image->Width() * factor));
                const int height = std::max(1, static_cast<int>(image->Height() * factor));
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
                return StampTexture{width, height, std::move(pixels)};
            });
    } catch (const std::exception& error) {
        if (stampTexture_) glDeleteTextures(1, &stampTexture_);
        stampTexture_ = 0;
        ReportStampError(error.what());
    }
}

void UIManager::UpdateEditBufferTexture() {
    constexpr int size = 256;
    if (editTextureFuture_.valid()) {
        if (editTextureFuture_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        try {
            auto texture = editTextureFuture_.get();
            if (!editBufferTextureDirty_ && texture.buffer == editBuffer_) {
                glCreateTextures(GL_TEXTURE_2D, 1, &editBufferTexture_);
                if (!editBufferTexture_) throw std::runtime_error("Cannot create edit-buffer preview texture.");
                glTextureStorage2D(editBufferTexture_, 1, GL_RGBA8, size, size);
                glTextureSubImage2D(editBufferTexture_, 0, 0, 0, size, size, GL_RGBA,
                                   GL_UNSIGNED_BYTE, texture.pixels.data());
                glTextureParameteri(editBufferTexture_, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTextureParameteri(editBufferTexture_, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTextureParameteri(editBufferTexture_, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTextureParameteri(editBufferTexture_, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                if (glGetError() != GL_NO_ERROR) throw std::runtime_error("Cannot upload edit-buffer preview texture.");
            }
        } catch (const std::exception& error) {
            if (editBufferTexture_) glDeleteTextures(1, &editBufferTexture_);
            editBufferTexture_ = 0;
            if (!editBufferTextureDirty_) ReportEditError(error.what());
        }
    }
    if (!editBufferTextureDirty_) return;
    editBufferTextureDirty_ = false;
    if (editBufferTexture_) {
        glDeleteTextures(1, &editBufferTexture_);
        editBufferTexture_ = 0;
    }
    if (!editBuffer_ || editBuffer_->IsEmpty()) return;

    try {
        editTextureFuture_ = std::async(std::launch::async, [buffer = editBuffer_] {
            std::vector<unsigned char> pixels(static_cast<std::size_t>(size) * size * 4, 0);
            for (int y = 0; y < size; ++y) {
                for (int x = 0; x < size; ++x) {
                    const double u = (x + 0.5) / size;
                    const double v = (y + 0.5) / size;
                    const glm::dvec2 point(
                        std::lerp(buffer->GetMinimumX(), buffer->GetMinimumX() + buffer->GetWidth(), u),
                        std::lerp(buffer->GetMinimumY() + buffer->GetHeight(), buffer->GetMinimumY(), v));
                    const auto sample = buffer->GetSample(point);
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
            return EditTexture{buffer, std::move(pixels)};
        });
    } catch (const std::exception& error) {
        ReportEditError(error.what());
    }
}

void UIManager::ReportEditError(std::string error) {
    editBufferError_ = std::move(error);
    projectError_ = editBufferError_;
    projectErrorOpen_ = true;
}

void UIManager::StartEditJob(SphericalGrid& grid, std::string name,
                              std::function<EditCompletion()> prepare) {
    if (editFuture_.valid() || stampFuture_.valid() || brushFuture_.valid() || selectionFuture_.valid() ||
        filterFuture_.valid() || gpuFuture_.valid() || gridFuture_.valid() || automationEditActive_ ||
        stroke_ || selectionStroke_ || !grid.HasActiveLayer()) {
        throw std::logic_error("Cannot prepare clipboard/paste while another edit is active.");
    }
    editDocument_ = grid.GetDocumentId();
    editTarget_ = grid.GetActiveLayer().GetIdentity()->value;
    editRevision_ = grid.GetDocumentRevision();
    editMeshRevision_ = grid.GetMeshRevision();
    editJobName_ = std::move(name);
    editFuture_ = std::async(std::launch::async, std::move(prepare));
    editDiscard_ = false;
    editBufferError_.clear();
}

void UIManager::PollEditJob(SphericalGrid& grid, GlobeRenderer& renderer) {
    if (!editFuture_.valid()) return;
    const bool matches = grid.GetDocumentId() == editDocument_ &&
        grid.GetDocumentRevision() == editRevision_ && grid.GetMeshRevision() == editMeshRevision_ &&
        grid.HasActiveLayer() && grid.GetActiveLayer().GetIdentity()->value == editTarget_;
    if (!matches && !editDiscard_) {
        editDiscard_ = true;
        EndPaste(true, false);
        ReportEditError(editJobName_ + " cancelled: document or active layer changed.");
    }
    if (editFuture_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    try {
        auto complete = editFuture_.get();
        if (editDiscard_) {
            EndPaste(true, false);
            return;
        }
        complete(grid, renderer);
    } catch (const std::exception& error) {
        EndPaste(true, false);
        ReportEditError(editJobName_ + " failed: " + error.what());
    }
}

void UIManager::StartClipboard(SphericalGrid& grid, ClipboardOperation operation) {
    if (!grid.HasActiveLayer()) throw std::logic_error("Clipboard capture requires an active layer.");
    const auto snapshot = grid.GetSnapshot();
    const ElevationLayer* validityLayer = &grid.GetElevationLayer();
    const auto name = operation == ClipboardOperation::Copy ? "Copy" :
                      operation == ClipboardOperation::Cut ? "Cut" :
                      operation == ClipboardOperation::Clear ? "Clear" : "Selection capture";
    StartEditJob(grid, name,
        [this, snapshot, validityLayer, operation]() mutable -> EditCompletion {
            const auto values = validityLayer->GetValues();
            const auto validity = validityLayer->GetValidity();
            auto before = std::vector<float>(values.begin(), values.end());
            auto validityCopy = std::vector<std::uint8_t>(validity.begin(), validity.end());
            std::shared_ptr<EditBuffer> buffer;
            if (operation != ClipboardOperation::Clear) {
                buffer = std::make_shared<EditBuffer>();
                buffer->Capture(*snapshot, before, validityCopy);
            }
            auto sourceWeights = std::make_shared<const std::vector<float>>(selectionWeightsOf(*snapshot));
            auto after = before;
            if (operation == ClipboardOperation::Cut || operation == ClipboardOperation::Clear) {
                for (std::size_t i = 0; i < after.size(); ++i) {
                    if (validityCopy[i]) after[i] *= 1.0F - std::clamp((*sourceWeights)[i], 0.0F, 1.0F);
                }
            }
            const bool changed = before != after;
            return [this, operation, buffer = std::move(buffer), sourceWeights = std::move(sourceWeights),
                    before = std::move(before), after = std::move(after), changed]
                    (SphericalGrid& target, GlobeRenderer& renderer) mutable {
                if (changed) {
                    undoStack_.Execute(std::make_unique<BrushStrokeCommand>(
                        target, renderer, std::move(before), std::move(after)));
                }
                if (operation == ClipboardOperation::Transform) {
                    pastePreviousBuffer_ = std::move(editBuffer_);
                    pasteBufferReplaced_ = true;
                    pasteSourceWeights_ = std::move(sourceWeights);
                    pasteCentre_ = buffer->GetCentre();
                }
                if (buffer) {
                    editBuffer_ = std::move(buffer);
                    editBufferTextureDirty_ = true;
                }
            };
        });
}

void UIManager::StartPasteCommit(SphericalGrid& grid, glm::dvec3 centre) {
    if (!editBuffer_ || editBuffer_->IsEmpty() || !grid.HasActiveLayer()) {
        throw std::logic_error("Paste requires a captured buffer and an active layer.");
    }
    const auto snapshot = grid.GetSnapshot();
    const ElevationLayer* validityLayer = &grid.GetElevationLayer();
    StartEditJob(grid, pasteAdvanced_ ? "Transform" : "Paste",
        [this, snapshot, validityLayer, buffer = editBuffer_, sourceWeights = pasteSourceWeights_,
         centre = pasteAdvanced_ ? pasteCentre_ : centre, scale = pasteScale_, rotation = pasteRotation_,
         flip = glm::dvec2(pasteFlipLongitude_ ? -1.0 : 1.0, pasteFlipLatitude_ ? -1.0 : 1.0),
         advanced = pasteAdvanced_, clearsSource = pasteClearsSource_]() mutable -> EditCompletion {
            const auto values = validityLayer->GetValues();
            const auto validity = validityLayer->GetValidity();
            auto before = std::vector<float>(values.begin(), values.end());
            auto beforeValidity = std::vector<std::uint8_t>(validity.begin(), validity.end());
            if (!std::isfinite(scale) || scale <= 0 || !std::isfinite(rotation)) {
                throw std::invalid_argument("Paste scale and rotation must be finite, with a positive scale.");
            }
            if ((advanced || clearsSource) && (!sourceWeights || sourceWeights->size() != before.size())) {
                throw std::logic_error("The source selection no longer matches the grid.");
            }
            const StampProjectionTransform transform(StampProjection::AzimuthalEquidistant,
                centre, snapshot->GetOptions().planetRadius, rotation);
            auto after = before;
            auto afterValidity = beforeValidity;
            if (clearsSource) {
                for (std::size_t i = 0; i < after.size(); ++i) {
                    if (afterValidity[i]) after[i] *= 1.0F - std::clamp((*sourceWeights)[i], 0.0F, 1.0F);
                }
            }
            const double sourceCentreX = buffer->GetMinimumX() + buffer->GetWidth() / 2.0;
            const double sourceCentreY = buffer->GetMinimumY() + buffer->GetHeight() / 2.0;
            std::vector<float> afterSelection(before.size(), 0.0F);
            bool placedAny = false;
            for (std::size_t i = 0; i < snapshot->GetVertices().size(); ++i) {
                const auto position = transform.Project(glm::dvec3(snapshot->GetVertices()[i].position));
                if (!position) continue;
                const auto source = buffer->GetSample({
                    (advanced ? 0.0 : sourceCentreX) + position->x / scale * flip.x,
                    (advanced ? 0.0 : sourceCentreY) + position->y / scale * flip.y});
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
                    after[i] + weight * (value - after[i]), -32767.0, 32767.0));
            }
            if (!placedAny) throw std::runtime_error("The paste footprint does not cover any mesh vertices.");
            auto beforeSelection = advanced ? *sourceWeights : std::vector<float>{};
            const bool changed = before != after || beforeValidity != afterValidity;
            return [this, advanced, changed, beforeSelection = std::move(beforeSelection),
                    before = std::move(before), after = std::move(after),
                    beforeValidity = std::move(beforeValidity), afterValidity = std::move(afterValidity),
                    afterSelection = std::move(afterSelection)](SphericalGrid& target, GlobeRenderer& renderer) mutable {
                if (advanced) {
                    undoStack_.Execute(std::make_unique<TransformCommand>(
                        target, renderer, std::move(before), std::move(after), std::move(beforeSelection),
                        std::move(afterSelection), std::move(beforeValidity), std::move(afterValidity)));
                } else if (changed) {
                    undoStack_.Execute(std::make_unique<BrushStrokeCommand>(
                        target, renderer, std::move(before), std::move(after),
                        std::move(beforeValidity), std::move(afterValidity)));
                }
                EndPaste(true, true);
            };
        });
}

void UIManager::BeginPaste() {
    if ((!editBuffer_ || editBuffer_->IsEmpty()) && !editFuture_.valid()) return;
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
    if (editFuture_.valid()) editDiscard_ = true;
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
    pasteSourceWeights_.reset();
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
    StartClipboard(grid, ClipboardOperation::Transform);
    pasteClearsSource_ = !copy;
    pasteDragActive_ = true;
    BeginPaste();
    pasteAdvanced_ = transformMode_ != TransformMode::None;
    pasteSourceSnapshot_ = grid.GetSnapshot();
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
        ReportEditError(std::string("Drag selection failed: ") + error.what());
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
    if (valueMappingOpen_ || automationEditActive_ || editFuture_.valid() || filterFuture_.valid() || gpuFuture_.valid() || stampFuture_.valid()) return false;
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
    if (valueMappingOpen_ || automationEditActive_ || editFuture_.valid() || filterFuture_.valid() || gpuFuture_.valid() || stampFuture_.valid()) return false;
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
    if (valueMappingOpen_ || automationEditActive_ || editFuture_.valid() || filterFuture_.valid() || gpuFuture_.valid() || stampFuture_.valid()) return false;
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
        ImGui::BeginDisabled(stampLoadFuture_.valid());
        ImGui::TextUnformatted("Stamp file");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(std::max(80.0F, ImGui::GetContentRegionAvail().x - 190.0F));
        ImGui::InputText("##Stamp file", &stampPath_);
        if (ImGui::IsItemDeactivatedAfterEdit()) LoadStampImage(false, stampPath_);
        ImGui::SameLine();
        if (ImGui::Button("...##stamp")) {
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
            ImGui::TextUnformatted("Mask file");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(std::max(80.0F, ImGui::GetContentRegionAvail().x - 190.0F));
            ImGui::InputText("##Mask file", &stampMaskPath_);
            if (ImGui::IsItemDeactivatedAfterEdit()) LoadStampImage(true, stampMaskPath_);
            ImGui::SameLine();
            if (ImGui::Button("...##mask")) {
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
        ImGui::EndDisabled();
        if (stampLoadFuture_.valid()) ImGui::TextUnformatted("Loading stamp image...");
        UpdateStampTexture();
        if (stampTextureFuture_.valid()) ImGui::TextUnformatted("Preparing stamp preview...");
        if (!stampError_.empty()) {
            ImGui::TextColored(ImVec4(1, 0.4F, 0.4F, 1), "%s", stampError_.c_str());
        }
    }
    ImGui::End();
    if (!open) stampActive_ = false;
}

void UIManager::ProcessPasteInput(SphericalGrid& grid, GlobeRenderer& renderer,
                                  const glm::mat4& modelMatrix, float zoom) {
    (void)renderer;
    if (editFuture_.valid()) return;
    if (!pasteActive_) return;
    const auto& io = ImGui::GetIO();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        EndPaste(true, false);
        return;
    }
    if (pasteSourceSnapshot_ &&
        (grid.GetSnapshot() != pasteSourceSnapshot_ || !grid.HasActiveLayer() ||
         &grid.GetElevationLayer() != pasteSourceLayer_ || grid.GetDocumentId() != editDocument_ ||
         grid.GetDocumentRevision() != editRevision_ || grid.GetMeshRevision() != editMeshRevision_)) {
        EndPaste(true, false);
        ReportEditError("Transform cancelled because the source layer or grid changed.");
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
                          !ImGui::IsMouseDown(ImGuiMouseButton_Left);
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
            StartPasteCommit(grid, *centre);
            return;
        } catch (const std::exception& error) {
            EndPaste(true, false);
            ReportEditError(std::string("Paste failed: ") + error.what());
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
        if (!selectionError_.empty()) ImGui::TextColored(ImVec4(1, 0.4F, 0.4F, 1), "%s", selectionError_.c_str());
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
                if (computeBackendPreference_ == ComputeBackendPreference::Gpu) {
                    StartGpuSelection(grid, SelectionComputeOperation::ByValue);
                } else {
                    OperationsService operations(grid, renderer, undoStack_);
                    operations.SelectByValue(selectionLowerBound_, selectionUpperBound_,
                                             selectionFeatherPercent_);
                }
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

void UIManager::RenderNamedExtents(SphericalGrid& grid, GlobeRenderer& renderer) {
    if (saveExtentOpen_) {
        ImGui::OpenPopup("Save Selection as Extent");
        saveExtentOpen_ = false;
    }
    if (ImGui::BeginPopupModal("Save Selection as Extent", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("Name this selection extent:");
        ImGui::SetNextItemWidth(300.0F);
        ImGui::InputText("##ExtentName", &saveExtentName_);
        if (!extentError_.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0F, 0.35F, 0.3F, 1.0F));
            ImGui::TextWrapped("%s", extentError_.c_str());
            ImGui::PopStyleColor();
        }
        if (ImGui::Button("Save")) {
            try {
                grid.SaveSelectionAsExtent(saveExtentName_);
                selectedExtentIndex_ = grid.GetNamedExtents().size() - 1;
                saveExtentName_.clear();
                extentError_.clear();
                ImGui::CloseCurrentPopup();
            } catch (const std::exception& error) {
                errorMessage_ = error.what();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            saveExtentName_.clear();
            extentError_.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (manageExtentsOpen_) {
        ImGui::SetNextWindowSize(ImVec2(520.0F, 360.0F), ImGuiCond_FirstUseEver);
        if (ImGui::Begin("Manage Extents", &manageExtentsOpen_)) {
            const auto& extents = grid.GetNamedExtents();
            if (selectedExtentIndex_ >= extents.size()) selectedExtentIndex_ = extents.empty() ? 0 : extents.size() - 1;
            ImGui::TextUnformatted("Drag extents to reorder them.");
            ImGui::BeginChild("ExtentList", ImVec2(240.0F, 250.0F), true);
            for (std::size_t i = 0; i < extents.size(); ++i) {
                ImGui::PushID(static_cast<int>(i));
                const bool selected = selectedExtentIndex_ == i;
                if (ImGui::Selectable(extents[i].name.c_str(), selected)) {
                    selectedExtentIndex_ = i;
                    extentNameBuffer_ = extents[i].name;
                }
                if (ImGui::BeginDragDropSource()) {
                    ImGui::SetDragDropPayload("OSWALD_NAMED_EXTENT", &i, sizeof(i));
                    ImGui::TextUnformatted(extents[i].name.c_str());
                    ImGui::EndDragDropSource();
                }
                if (ImGui::BeginDragDropTarget()) {
                    if (const auto* payload = ImGui::AcceptDragDropPayload("OSWALD_NAMED_EXTENT")) {
                        if (payload->DataSize == sizeof(std::size_t)) {
                            const auto from = *static_cast<const std::size_t*>(payload->Data);
                            try {
                                grid.MoveNamedExtent(from, i);
                                if (selectedExtentIndex_ == from) selectedExtentIndex_ = i;
                                else if (from < selectedExtentIndex_ && i >= selectedExtentIndex_) --selectedExtentIndex_;
                                else if (from > selectedExtentIndex_ && i <= selectedExtentIndex_) ++selectedExtentIndex_;
                            } catch (const std::exception& error) {
                                errorMessage_ = error.what();
                            }
                        }
                    }
                    ImGui::EndDragDropTarget();
                }
                ImGui::PopID();
            }
            ImGui::EndChild();
            ImGui::SameLine();
            ImGui::BeginGroup();
            if (!extents.empty()) {
                if (extentNameBuffer_.empty()) extentNameBuffer_ = extents[selectedExtentIndex_].name;
                ImGui::TextUnformatted("Rename selected extent");
                ImGui::SetNextItemWidth(220.0F);
                ImGui::InputText("##RenameExtent", &extentNameBuffer_);
                if (ImGui::Button("Rename")) {
                    try {
                        grid.RenameNamedExtent(selectedExtentIndex_, extentNameBuffer_);
                        extentNameBuffer_ = grid.GetNamedExtents()[selectedExtentIndex_].name;
                        extentError_.clear();
                    } catch (const std::exception& error) {
                        extentError_ = error.what();
                    }
                }
                ImGui::SameLine();
                if (ImGui::Button("Delete...")) {
                    deleteExtentIndex_ = selectedExtentIndex_;
                    deleteExtentOpen_ = true;
                }
            } else {
                ImGui::TextUnformatted("No named extents.");
                extentNameBuffer_.clear();
            }
            if (!extentError_.empty()) {
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 220.0F);
                ImGui::TextColored(ImVec4(1.0F, 0.35F, 0.3F, 1.0F), "%s", extentError_.c_str());
                ImGui::PopTextWrapPos();
            }
            ImGui::EndGroup();
        }
        ImGui::End();
    }

    if (deleteExtentOpen_) {
        ImGui::OpenPopup("Delete Extent");
        deleteExtentOpen_ = false;
    }
    if (ImGui::BeginPopupModal("Delete Extent", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("Delete this named extent?");
        if (ImGui::Button("Delete") && deleteExtentIndex_) {
            try {
                grid.DeleteNamedExtent(*deleteExtentIndex_);
                if (selectedExtentIndex_ >= grid.GetNamedExtents().size() &&
                    !grid.GetNamedExtents().empty()) selectedExtentIndex_ = grid.GetNamedExtents().size() - 1;
                extentNameBuffer_.clear();
                extentError_.clear();
                deleteExtentIndex_.reset();
                deleteExtentOpen_ = false;
                ImGui::CloseCurrentPopup();
            } catch (const std::exception& error) {
                extentError_ = error.what();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            deleteExtentIndex_.reset();
            deleteExtentOpen_ = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    (void)renderer;
}

void UIManager::StartGpuOperation(SphericalGrid& grid, std::string name,
                                  std::function<GpuCompletion(ComputeContext&)> prepare,
                                  GpuErrorTarget errorTarget, bool writesFile) {
    if (editFuture_.valid() || gpuFuture_.valid() || filterFuture_.valid() || brushFuture_.valid() || selectionFuture_.valid() || stampFuture_.valid() ||
        gridFuture_.valid() || automationEditActive_ || stroke_ || selectionStroke_) {
        throw std::logic_error("Another operation is already running.");
    }
    gpuDocument_ = grid.GetDocumentId();
    gpuTarget_ = grid.HasActiveLayer() ? grid.GetActiveLayer().GetIdentity()->value : std::string{};
    gpuRevision_ = grid.GetDocumentRevision();
    gpuMeshRevision_ = grid.GetMeshRevision();
    gpuName_ = std::move(name);
    gpuErrorTarget_ = errorTarget;
    gpuWritesFile_ = writesFile;
    gpuDiscard_ = false;
    gpuWindow_ = createComputeWindow();
    try {
        gpuFuture_ = std::async(std::launch::async,
            [window = gpuWindow_, prepare = std::move(prepare)] {
                ComputeContextBinding binding(window);
                ComputeContext compute;
                return prepare(compute);
            });
    } catch (...) {
        glfwDestroyWindow(gpuWindow_);
        gpuWindow_ = nullptr;
        throw;
    }
}

void UIManager::PollGpuOperation(SphericalGrid& grid, GlobeRenderer& renderer) {
    if (!gpuFuture_.valid() ||
        gpuFuture_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    try {
        auto complete = gpuFuture_.get();
        glfwDestroyWindow(gpuWindow_);
        gpuWindow_ = nullptr;
        if (gpuDiscard_) return;
        const auto target = grid.HasActiveLayer() ? grid.GetActiveLayer().GetIdentity()->value : std::string{};
        if (!gpuWritesFile_ && (grid.GetDocumentId() != gpuDocument_ ||
            grid.GetDocumentRevision() != gpuRevision_ || grid.GetMeshRevision() != gpuMeshRevision_ ||
            target != gpuTarget_)) {
            throw std::runtime_error("Document or active layer changed while GPU preparation was running.");
        }
        if (complete) complete(grid, renderer);
    } catch (const std::exception& error) {
        if (gpuWindow_) glfwDestroyWindow(gpuWindow_);
        gpuWindow_ = nullptr;
        if (gpuErrorTarget_ == GpuErrorTarget::ValueSelection) {
            valueSelectionError_ = error.what();
            valueSelectionOpen_ = true;
        } else if (gpuErrorTarget_ == GpuErrorTarget::Raster) {
            errorMessage_ = error.what();
            rasterOpen_ = true;
            reopenRasterError_ = true;
        } else {
            projectError_ = gpuName_ + " failed: " + error.what();
            projectErrorOpen_ = true;
        }
    }
}

void UIManager::RenderGpuProgress() {
    ImGui::Begin("GPU operation", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
    ImGui::Text("%s: %s", gpuName_.c_str(), gpuDiscard_ ? "discarding when finished" : "working");
    ImGui::TextUnformatted("Editing is paused. Navigation remains available.");
    if (gpuWritesFile_) {
        ImGui::TextUnformatted("Writing the captured export. Please wait for completion.");
    } else {
        ImGui::BeginDisabled(gpuDiscard_);
        if (ImGui::Button("Cancel operation")) gpuDiscard_ = true;
        ImGui::EndDisabled();
    }
    ImGui::End();
}

void UIManager::StartGpuSelection(SphericalGrid& grid, SelectionComputeOperation operation,
                                  std::vector<glm::dvec3> polygon) {
    auto snapshot = grid.GetSnapshot();
    if (polygon.empty() && operation == SelectionComputeOperation::Clear && !snapshot->HasSelection()) return;
    std::vector<std::uint8_t> validity;
    if (grid.HasActiveLayer()) {
        const auto mask = grid.GetElevationLayer().GetValidity();
        validity.assign(mask.begin(), mask.end());
    }
    const auto shaders = ApplicationShadersDirectory() / "compute";
    const bool isPolygon = !polygon.empty();
    StartGpuOperation(grid, isPolygon ? "Polygon selection" : "Selection",
        [this, snapshot, polygon = std::move(polygon), validity = std::move(validity), operation, shaders,
         lower = selectionLowerBound_, upper = selectionUpperBound_, feather = selectionFeatherPercent_,
         additive = polygonAdditive_](ComputeContext& compute) -> GpuCompletion {
            auto before = selectionWeightsOf(*snapshot);
            auto after = polygon.empty()
                ? compute.ApplySelection(operation, snapshot, before, lower, upper, feather, shaders)
                : compute.ApplyPolygonSelection(snapshot, polygon, shaders);
            if (after.size() != before.size() ||
                std::any_of(after.begin(), after.end(), [](float weight) {
                    return !std::isfinite(weight) || weight < 0 || weight > 1;
                })) throw std::runtime_error("GPU returned invalid selection weights.");
            if (polygon.empty() && operation == SelectionComputeOperation::Clear &&
                std::any_of(after.begin(), after.end(), [](float weight) { return weight != 0; })) {
                throw std::runtime_error("GPU clear selection returned nonzero weights.");
            }
            if (!polygon.empty() && additive && snapshot->HasSelection()) {
                std::transform(after.begin(), after.end(), before.begin(), after.begin(),
                               [](float a, float b) { return std::max(a, b); });
            }
            if (polygon.empty() && operation == SelectionComputeOperation::ByValue && !validity.empty()) {
                if (validity.size() != after.size()) throw std::runtime_error("Selection validity count mismatch.");
                for (std::size_t i = 0; i < after.size(); ++i) if (!validity[i]) after[i] = 0;
            }
            const bool active = !polygon.empty() || operation != SelectionComputeOperation::Clear;
            return [this, before = std::move(before), after = std::move(after),
                    wasActive = snapshot->HasSelection(), active](SphericalGrid& target, GlobeRenderer& renderer) mutable {
                undoStack_.Execute(std::make_unique<SelectionCommand>(
                    target, renderer, std::move(before), wasActive, std::move(after), active));
            };
        }, !isPolygon && operation == SelectionComputeOperation::ByValue
             ? GpuErrorTarget::ValueSelection : GpuErrorTarget::Project);
}

void UIManager::ApplyTerrainFilter(const Filter& filter, SphericalGrid& grid,
                                   GlobeRenderer& renderer) {
    (void)renderer;
    StartFilter(filter, grid, false);
}

void UIManager::StartFilter(const Filter& filter, SphericalGrid& grid, bool preview) {
    if (editFuture_.valid() || filterFuture_.valid() || gpuFuture_.valid() || selectionFuture_.valid() || stampFuture_.valid() ||
        automationEditActive_ || gridFuture_.valid() || stroke_) {
        throw std::logic_error("Another operation is already running.");
    }
    if (!grid.HasActiveLayer()) throw std::logic_error("A filter requires an active layer.");
    auto owned = filter.Clone();
    if (!owned) throw std::logic_error("Filter did not provide an owned copy.");
    auto snapshot = grid.GetSnapshot();
    const auto mask = grid.GetElevationLayer().GetValidity();
    std::vector<std::uint8_t> validity(mask.begin(), mask.end());
    auto original = preview ? glacialPreviewBefore_ : std::optional<std::vector<float>>{};
    if (preview && glacialPreviewSnapshot_) snapshot = glacialPreviewSnapshot_;
    const auto* noise = dynamic_cast<const AbsoluteMagnitudeNoiseFilter*>(&filter);
    const bool createsData = dynamic_cast<const FillFilter*>(&filter) != nullptr ||
                             (noise != nullptr && noise->GetAmplitudeFeet() > 0.0F);
    const bool gpu = computeBackendPreference_ == ComputeBackendPreference::Gpu;
    const auto shaderDirectory = ApplicationShadersDirectory() / "compute";
    filterName_ = filter.GetName();
    filterDocument_ = grid.GetDocumentId();
    filterTarget_ = grid.GetActiveLayer().GetIdentity()->value;
    filterRevision_ = grid.GetDocumentRevision();
    filterMeshRevision_ = grid.GetMeshRevision();
    filterPreview_ = preview;
    filterDiscard_ = false;
    filterHasProgress_ = !gpu && dynamic_cast<const DeterraceFilter*>(&filter) != nullptr;
    filterStartedAt_ = ImGui::GetTime();
    filterProgress_.store(0.0F, std::memory_order_relaxed);
    auto* progressState = &filterProgress_;
    if (gpu) {
        // GLFW window creation/destruction belongs to the main thread; only the
        // isolated context's use (including readback and destruction) is off-thread.
        filterWindow_ = createComputeWindow();
    }
    try {
        filterFuture_ = std::async(std::launch::async,
            [filter = std::move(owned), snapshot = std::move(snapshot), validity = std::move(validity),
             original = std::move(original), createsData, gpu, shaderDirectory,
             reportsProgress = filterHasProgress_, progressState, window = filterWindow_]() mutable {
            ComputeContextBinding binding(window);
            FilterResult result;
            result.snapshot = snapshot;
            if (original) result.before = std::move(*original);
            else {
                result.before.reserve(snapshot->GetVertices().size());
                for (const auto& vertex : snapshot->GetVertices()) result.before.push_back(vertex.elevation);
            }
            result.beforeValidity = std::move(validity);
            if (result.beforeValidity.size() != result.before.size()) {
                throw std::runtime_error("Filter validity count does not match the terrain.");
            }
            result.afterValidity = result.beforeValidity;
            auto input = result.before;
            if (createsData) {
                for (std::size_t i = 0; i < input.size(); ++i) {
                    if (!result.beforeValidity[i]) input[i] = 0;
                }
            }
            const auto mask = createsData ? std::span<const std::uint8_t>{}
                                          : std::span<const std::uint8_t>(result.beforeValidity);
            if (gpu) {
                ComputeContext compute;
                result.after = compute.ApplyFilter(*filter, snapshot, input, shaderDirectory, mask);
            } else if (reportsProgress) {
                result.after = filter->ApplyWithProgress(*snapshot, input, mask,
                    [progressState](float value) {
                        progressState->store(std::clamp(value, 0.0F, 0.98F),
                                             std::memory_order_relaxed);
                    });
            } else {
                result.after = filter->Apply(*snapshot, input, mask);
            }
            if (result.after.size() != result.before.size()) {
                throw std::runtime_error("Filter returned an invalid result size.");
            }
            for (std::size_t i = 0; i < result.after.size(); ++i) {
                if (!result.beforeValidity[i]) {
                    if (createsData && (!snapshot->HasSelection() ||
                                        snapshot->GetVertices()[i].selectionWeight > 0)) {
                        result.afterValidity[i] = 1;
                    } else result.after[i] = result.before[i];
                }
                if (!std::isfinite(result.after[i]) || result.after[i] < -32767 || result.after[i] > 32767) {
                    throw std::runtime_error("Filter returned an invalid elevation.");
                }
                if (reportsProgress && (i % 256 == 0 || i + 1 == result.after.size())) {
                    const float validationProgress = result.after.empty() ? 1.0F :
                        static_cast<float>(i + 1) / static_cast<float>(result.after.size());
                    progressState->store(0.98F + 0.02F * validationProgress,
                                         std::memory_order_relaxed);
                }
            }
            result.changed = result.before != result.after || result.beforeValidity != result.afterValidity;
            if (reportsProgress) progressState->store(1.0F, std::memory_order_relaxed);
            return result;
        });
    } catch (...) {
        if (filterWindow_) glfwDestroyWindow(filterWindow_);
        filterWindow_ = nullptr;
        throw;
    }
}

void UIManager::PollFilter(SphericalGrid& grid, GlobeRenderer& renderer) {
    if (!filterFuture_.valid() ||
        filterFuture_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    try {
        auto result = filterFuture_.get();
        if (filterWindow_) glfwDestroyWindow(filterWindow_);
        filterWindow_ = nullptr;
        if (filterDiscard_) return;
        if (grid.GetDocumentId() != filterDocument_ || grid.GetDocumentRevision() != filterRevision_ ||
            grid.GetMeshRevision() != filterMeshRevision_ || !grid.HasActiveLayer() ||
            grid.GetActiveLayer().GetIdentity()->value != filterTarget_) {
            throw std::runtime_error("Document or active layer changed while the filter was running.");
        }
        if (filterPreview_) {
            glacialPreviewBefore_ = std::move(result.before);
            glacialPreviewAfter_ = std::move(result.after);
            glacialPreviewSnapshot_ = std::move(result.snapshot);
            grid.SetElevations(*glacialPreviewAfter_);
            renderer.UpdateLayerElevations(grid.GetElevationLayer(), *glacialPreviewAfter_);
        } else if (result.changed) {
            undoStack_.Execute(std::make_unique<BrushStrokeCommand>(
                grid, renderer, std::move(result.before), std::move(result.after),
                std::move(result.beforeValidity), std::move(result.afterValidity)));
        }
    } catch (const std::exception& error) {
        if (filterWindow_) glfwDestroyWindow(filterWindow_);
        filterWindow_ = nullptr;
        if (filterPreview_) glacialErosionError_ = error.what();
        else if (filterName_ == "Fill basins") {
            fillBasinsError_ = error.what();
            fillBasinsErrorOpen_ = true;
        } else if (filterName_ == "Fill") {
            fillFilterError_ = error.what();
            fillFilterOpen_ = true;
        } else if (filterName_ == "Map values") {
            valueMappingError_ = error.what();
            valueMappingOpen_ = true;
        } else if (filterName_ == "Incise flow") {
            inciseFlowError_ = error.what();
            inciseFlowOpen_ = true;
        } else if (filterName_ == "Precipiton diffusion") {
            precipitonError_ = error.what();
            precipitonOpen_ = true;
        } else if (filterName_ == "Thermal weathering") {
            thermalWeatheringError_ = error.what();
            thermalWeatheringOpen_ = true;
        } else if (filterName_ == "Glacial erosion") {
            glacialErosionError_ = error.what();
            glacialErosionOpen_ = true;
        } else if (filterName_ == "Cratonic directional grooving") {
            cratonicGroovingError_ = error.what();
            cratonicGroovingOpen_ = true;
        } else if (filterName_ == "Cratonic scour and planation") {
            cratonicScourError_ = error.what();
            cratonicScourOpen_ = true;
        } else if (filterName_ == "Absolute Magnitude Noise") {
            absoluteMagnitudeNoiseError_ = error.what();
            absoluteMagnitudeNoiseOpen_ = true;
        } else {
            projectError_ = filterName_ + " failed: " + error.what();
            projectErrorOpen_ = true;
        }
    }
}

void UIManager::RenderFilterProgress() {
    ImGui::Begin("Filter running", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
    ImGui::Text("%s: %s", filterName_.c_str(), filterDiscard_ ? "discarding when finished" : "calculating");
    float progress = filterProgress_.load(std::memory_order_relaxed);
    if (!filterHasProgress_) {
        const double elapsed = std::max(0.0, ImGui::GetTime() - filterStartedAt_);
        const float estimate = static_cast<float>(0.95 * (1.0 - std::exp(-elapsed / 30.0)));
        progress = std::max(progress, estimate);
        filterProgress_.store(progress, std::memory_order_relaxed);
    }
    ImGui::ProgressBar(progress, ImVec2(-1.0F, 0.0F), filterHasProgress_ ? "%.0f%%" : nullptr);
    ImGui::TextDisabled(filterHasProgress_
        ? "Progress is based on Deterrace component and distance-field work."
        : "Estimated progress; the filter does not report an exact completion percentage.");
    ImGui::TextUnformatted("Editing is paused. Navigation remains available.");
    ImGui::BeginDisabled(filterDiscard_);
    if (ImGui::Button("Cancel filter")) filterDiscard_ = true;
    ImGui::EndDisabled();
    ImGui::End();
}

void UIManager::RenderValueMappingDialog(SphericalGrid& grid, GlobeRenderer& renderer) {
    if (!valueMappingOpen_) return;
    if (!valueMappingEditor_) valueMappingEditor_ = std::make_unique<ValueMappingEditor>();
    bool open = true;
    ImGui::SetNextWindowSize(ImVec2(560.0F, 0.0F), ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Map values", &open, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("Input (horizontal) and output (vertical): -32767 to +32767");
        ImGui::TextWrapped("Click the curve to edit. Double-click to add a point; drag points, right-click for interpolation, and Delete to remove points. Close the curve window when finished.");
        valueMappingEditor_->editor.Draw("Value mapping curve", ImVec2(520.0F, 160.0F));
        ImGui::TextWrapped("Outside the first and last points, the nearest endpoint is used. Selection weights blend the mapped values.");
        if (!valueMappingError_.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0F, 0.35F, 0.3F, 1.0F));
            ImGui::TextWrapped("%s", valueMappingError_.c_str());
            ImGui::PopStyleColor();
        }
        if (ImGui::Button("Apply")) {
            try {
                ValueMappingFilter filter(valueMappingEditor_->editor.GetCurve());
                ApplyTerrainFilter(filter, grid, renderer);
                valueMappingError_.clear();
                open = false;
            } catch (const std::exception& error) {
                valueMappingError_ = error.what();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel") ||
            (ImGui::IsKeyPressed(ImGuiKey_Escape) &&
             !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))) {
            open = false;
        }
    }
    ImGui::End();
    if (!open) valueMappingOpen_ = false;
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
    if (filterFuture_.valid()) {
        ImGui::TextUnformatted(filterDiscard_ ? "Discarding preview when finished..." : "Calculating preview...");
        if (!filterDiscard_ && ImGui::Button("Cancel calculation")) filterDiscard_ = true;
        ImGui::EndPopup();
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
            StartFilter(filter, grid, true);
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

void UIManager::OpenColorMapEditor(const std::string& name) {
    colorMapEditorStatus_.clear();
    std::string initial = name;
    if (initial.empty()) {
        if (!colorMapName_.empty()) initial = colorMapName_;
        else initial = "default.map";
    }
    if (!initial.empty()) LoadColorMapEditor(initial);
    colorMapEditorOpen_ = true;
}

void UIManager::LoadColorMapEditor(const std::string& name) {
    if (colorMapDirectory_.empty()) {
        throw std::runtime_error("No colour map directory configured.");
    }
    const auto map = ColorMap::Load(colorMapDirectory_ / name);
    const auto stops = map.GetStops();
    if (stops.size() > MarkerMax) {
        throw std::runtime_error("Colour map has " + std::to_string(stops.size()) +
                                 " stops; the editor supports at most " +
                                 std::to_string(MarkerMax) + ".");
    }
    if (map.GetAlphaStops().size() > MarkerMax) {
        throw std::runtime_error("Colour map has " + std::to_string(map.GetAlphaStops().size()) +
                                 " alpha stops; the editor supports at most " +
                                 std::to_string(MarkerMax) + ".");
    }
    ImGradientHDRState state{};
    for (const auto& stop : stops) {
        const float position = (stop.x + 32767.0F) / 65534.0F;
        if (state.ColorCount > 0 && position <= state.Colors[state.ColorCount - 1].Position) {
            throw std::runtime_error("Colour map stops are too close together for the editor.");
        }
        if (!state.AddColorMarker(position, {stop.y, stop.z, stop.w}, 1.0F)) {
            throw std::runtime_error("Could not load colour map stops into the editor.");
        }
    }
    for (const auto& stop : map.GetAlphaStops()) {
        const float position = (stop.x + 32767.0F) / 65534.0F;
        if (state.AlphaCount > 0 && position <= state.Alphas[state.AlphaCount - 1].Position) {
            throw std::runtime_error("Colour map alpha stops are too close together for the editor.");
        }
        if (!state.AddAlphaMarker(position, stop.y)) {
            throw std::runtime_error("Could not load colour map alpha stops into the editor.");
        }
    }
    colorMapEditorStatus_.clear();
    colorMapEditorName_ = name;
    colorMapEditorOriginalName_ = name;
    colorMapEditorNameBuffer_ = {};
    std::copy_n(name.c_str(), std::min(name.size(), colorMapEditorNameBuffer_.size() - 1),
                colorMapEditorNameBuffer_.begin());
    colorMapGradientState_ = std::move(state);
    colorMapGradientTemporary_ = ImGradientHDRTemporaryState{};
    colorMapEditorInterpolate_ = map.IsInterpolated();
    colorMapEditorDirty_ = false;
}

bool UIManager::RefreshColorMapEditorPreview(SphericalGrid& grid, GlobeRenderer& renderer) {
    if (colorMapEditorName_.empty()) {
        legendError_ = "No colour map is selected.";
        legendErrorOpen_ = true;
        return false;
    }

    std::vector<glm::vec4> stops;
    stops.reserve(colorMapGradientState_.ColorCount + 2);
    for (int i = 0; i < colorMapGradientState_.ColorCount; ++i) {
        const auto& marker = colorMapGradientState_.Colors[i];
        const float elevation = -32767.0F + marker.Position * 65534.0F;
        const float r = std::clamp(marker.Color[0] * marker.Intensity, 0.0F, 1.0F);
        const float g = std::clamp(marker.Color[1] * marker.Intensity, 0.0F, 1.0F);
        const float b = std::clamp(marker.Color[2] * marker.Intensity, 0.0F, 1.0F);
        if (!stops.empty() && std::abs(stops.back().x - elevation) < 0.0001F) continue;
        stops.emplace_back(elevation, r, g, b);
    }
    if (stops.empty() || stops.front().x > -32767.0F) {
        const glm::vec4 end = stops.empty() ? glm::vec4(-32767.0F, 0.0F, 0.0F, 0.0F)
                                            : stops.front();
        stops.insert(stops.begin(), glm::vec4(-32767.0F, end.y, end.z, end.w));
    } else if (stops.front().x < -32767.0F) {
        stops.front().x = -32767.0F;
    }
    if (stops.back().x < 32767.0F) {
        stops.emplace_back(32767.0F, stops.back().y, stops.back().z, stops.back().w);
    } else if (stops.back().x > 32767.0F) {
        stops.back().x = 32767.0F;
    }

    try {
        std::vector<glm::vec2> alphaStops;
        alphaStops.reserve(colorMapGradientState_.AlphaCount);
        for (int i = 0; i < colorMapGradientState_.AlphaCount; ++i) {
            const auto& marker = colorMapGradientState_.Alphas[i];
            alphaStops.emplace_back(-32767.0F + marker.Position * 65534.0F, marker.Alpha);
        }
        auto map = ColorMap::Create(std::move(stops), std::move(alphaStops),
                        colorMapEditorInterpolate_);
        colorMapCache_.insert_or_assign(colorMapEditorName_, std::move(map));
        const auto& cached = GetColorMap(colorMapEditorName_);
        for (const auto& layer : grid.GetLayers()) {
            if (std::string(layer->GetColorMap()) == colorMapEditorName_) {
                renderer.RefreshColorMap(cached, false);
            }
            if (std::string(layer->GetSelectionColorMap()) == colorMapEditorName_) {
                renderer.RefreshColorMap(cached, true);
            }
        }
        if (densityColorMapConfigured_ && densityColorMapName_ == colorMapEditorName_) {
            renderer.SetDensityColorMap(cached);
        }
        if (grid.HasActiveLayer()) {
            if (std::string(grid.GetActiveLayer().GetColorMap()) == colorMapEditorName_) {
                renderer.SetColorMap(cached);
            }
            if (std::string(grid.GetActiveLayer().GetSelectionColorMap()) == colorMapEditorName_) {
                renderer.SetSelectionColorMap(cached);
            }
        }
        SyncLayerStack(grid, renderer);
        return true;
    } catch (const std::exception& error) {
        legendError_ = error.what();
        legendErrorOpen_ = true;
        return false;
    }
}

bool UIManager::CancelColorMapEditor(SphericalGrid& grid, GlobeRenderer& renderer) {
    try {
        const std::string name = colorMapEditorOriginalName_.empty()
            ? colorMapEditorName_ : colorMapEditorOriginalName_;
        if (name.empty()) throw std::runtime_error("No colour map is selected.");
        auto restored = ColorMap::Load(colorMapDirectory_ / name);
        colorMapCache_.insert_or_assign(name, std::move(restored));
        const auto& cached = GetColorMap(name);
        for (const auto& layer : grid.GetLayers()) {
            if (std::string(layer->GetColorMap()) == name)
                renderer.RefreshColorMap(cached, false);
            if (std::string(layer->GetSelectionColorMap()) == name)
                renderer.RefreshColorMap(cached, true);
        }
        if (densityColorMapConfigured_ && densityColorMapName_ == name)
            renderer.SetDensityColorMap(cached);
        if (grid.HasActiveLayer()) {
            if (std::string(grid.GetActiveLayer().GetColorMap()) == name)
                renderer.SetColorMap(cached);
            if (std::string(grid.GetActiveLayer().GetSelectionColorMap()) == name)
                renderer.SetSelectionColorMap(cached);
        }
        LoadColorMapEditor(name);
        SyncLayerStack(grid, renderer);
        colorMapEditorDirty_ = false;
        return true;
    } catch (const std::exception& error) {
        colorMapEditorStatus_ = "Cancel failed";
        legendError_ = error.what();
        legendErrorOpen_ = true;
        return false;
    }
}

bool UIManager::SaveColorMapEditor(SphericalGrid& grid, GlobeRenderer& renderer) {
    try {
        if (!RefreshColorMapEditorPreview(grid, renderer)) {
            colorMapEditorStatus_ = "Save failed";
            return false;
        }
        std::string name(colorMapEditorNameBuffer_.data());
        if (name.empty()) throw std::runtime_error("Colour map file name cannot be empty.");
        if (name.find('/') != std::string::npos || name.find("\\") != std::string::npos)
            throw std::runtime_error("Colour map file name cannot contain a path.");
        if (!name.ends_with(".map")) name += ".map";
        const auto path = colorMapDirectory_ / name;
        const auto found = colorMapCache_.find(colorMapEditorName_);
        if (found == colorMapCache_.end())
            throw std::runtime_error("The edited colour map is not loaded.");
        found->second.Save(path);
        auto saved = ColorMap::Load(path);
        colorMapCache_.insert_or_assign(name, std::move(saved));
        const auto& cached = GetColorMap(name);
        if (densityColorMapConfigured_ && densityColorMapName_ == name)
            renderer.SetDensityColorMap(cached);
        for (const auto& layer : grid.GetLayers()) {
            if (std::string(layer->GetColorMap()) == name)
                renderer.RefreshColorMap(cached, false);
            if (std::string(layer->GetSelectionColorMap()) == name)
                renderer.RefreshColorMap(cached, true);
        }
        if (grid.HasActiveLayer()) {
            if (std::string(grid.GetActiveLayer().GetColorMap()) == name)
                renderer.SetColorMap(cached);
            if (std::string(grid.GetActiveLayer().GetSelectionColorMap()) == name)
                renderer.SetSelectionColorMap(cached);
        }
        if (name != colorMapEditorName_) {
            colorMapEditorName_ = name;
            colorMapEditorNameBuffer_ = {};
            std::copy_n(name.c_str(), std::min(name.size(), colorMapEditorNameBuffer_.size() - 1),
                        colorMapEditorNameBuffer_.begin());
        }
        colorMapEditorOriginalName_ = name;
        SyncLayerStack(grid, renderer);
        colorMapEditorDirty_ = false;
        colorMapEditorStatus_ = "Saved " + name + ".";
        return true;
    } catch (const std::exception& error) {
        colorMapEditorStatus_ = "Save failed";
        legendError_ = error.what();
        legendErrorOpen_ = true;
        return false;
    }
}

void UIManager::RenderColorMapEditor(SphericalGrid& grid, GlobeRenderer& renderer) {
    if (colorMapEditorOpen_) {
        ImGui::OpenPopup("Colourmap Editor");
        colorMapEditorOpen_ = false;
    }
    if (ImGui::BeginPopupModal("Colourmap Editor", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        if (colorMapDirectory_.empty()) {
            ImGui::TextDisabled("No colour map directory configured");
        } else {
            std::vector<std::filesystem::path> maps;
            try {
                for (const auto& entry : std::filesystem::directory_iterator(colorMapDirectory_)) {
                    if (entry.is_regular_file() && entry.path().extension() == ".map") {
                        maps.push_back(entry.path());
                    }
                }
                std::sort(maps.begin(), maps.end());
                if (ImGui::BeginCombo("Colour map", colorMapEditorName_.c_str())) {
                    for (const auto& path : maps) {
                        const auto name = path.filename().string();
                        if (ImGui::Selectable(name.c_str(), name == colorMapEditorName_)) {
                            try { LoadColorMapEditor(name); }
                            catch (const std::exception& error) {
                                legendError_ = error.what();
                                legendErrorOpen_ = true;
                            }
                        }
                    }
                    ImGui::EndCombo();
                }
            } catch (const std::exception& error) {
                ImGui::TextWrapped("%s", error.what());
            }

            ImGui::SetNextItemWidth(260.0F);
            ImGui::InputText("File name", colorMapEditorNameBuffer_.data(),
                             colorMapEditorNameBuffer_.size());
            if (!colorMapEditorStatus_.empty()) {
                ImGui::TextDisabled("%s", colorMapEditorStatus_.c_str());
            }
            ImGui::TextDisabled("Stops: colour %d/%d, alpha %d/%d",
                                colorMapGradientState_.ColorCount, MarkerMax,
                                colorMapGradientState_.AlphaCount, MarkerMax);
            if (ImGui::Checkbox("Interpolate colours", &colorMapEditorInterpolate_)) {
                colorMapEditorDirty_ = true;
                colorMapEditorStatus_ = "Unsaved changes";
                RefreshColorMapEditorPreview(grid, renderer);
            }
            if (!colorMapEditorInterpolate_) {
                ImGui::TextDisabled("Discrete colour bands");
                const ImVec2 previewOrigin = ImGui::GetCursorScreenPos();
                const float previewWidth = std::max(1.0F, ImGui::GetContentRegionAvail().x);
                const float previewHeight = 16.0F;
                auto* drawList = ImGui::GetWindowDrawList();
                for (int i = 0; i < colorMapGradientState_.ColorCount; ++i) {
                    const auto& marker = colorMapGradientState_.Colors[i];
                    const float left = std::clamp(marker.Position, 0.0F, 1.0F);
                    const float right = i + 1 < colorMapGradientState_.ColorCount
                        ? std::clamp(colorMapGradientState_.Colors[i + 1].Position, left, 1.0F)
                        : 1.0F;
                    const ImVec4 color(
                        std::clamp(marker.Color[0] * marker.Intensity, 0.0F, 1.0F),
                        std::clamp(marker.Color[1] * marker.Intensity, 0.0F, 1.0F),
                        std::clamp(marker.Color[2] * marker.Intensity, 0.0F, 1.0F), 1.0F);
                    drawList->AddRectFilled(
                        ImVec2(previewOrigin.x + left * previewWidth, previewOrigin.y),
                        ImVec2(previewOrigin.x + right * previewWidth,
                               previewOrigin.y + previewHeight),
                        ImGui::ColorConvertFloat4ToU32(color));
                }
                drawList->AddRect(previewOrigin,
                                  ImVec2(previewOrigin.x + previewWidth,
                                         previewOrigin.y + previewHeight),
                                  ImGui::GetColorU32(ImGuiCol_Border));
                ImGui::Dummy(ImVec2(previewWidth, previewHeight));
            }

            const ImVec2 gradientOrigin = ImGui::GetCursorScreenPos();
            const float gradientWidth = std::max(1.0F,
                ImGui::GetContentRegionAvail().x - 10.0F);
            const float topHalfHeight = 25.0F;
            const ImVec2 mouse = ImGui::GetIO().MousePos;
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                if (mouse.x >= gradientOrigin.x && mouse.x <= gradientOrigin.x + gradientWidth) {
                    const float position = std::clamp((mouse.x - gradientOrigin.x) / gradientWidth,
                                                      0.0F, 1.0F);
                    if (mouse.y >= gradientOrigin.y &&
                        mouse.y < gradientOrigin.y + topHalfHeight) {
                        const int countBefore = colorMapGradientState_.AlphaCount;
                        const float alpha = colorMapGradientState_.GetAlpha(position);
                        colorMapGradientState_.AddAlphaMarker(position, alpha);
                        if (colorMapGradientState_.AlphaCount != countBefore) {
                            colorMapEditorDirty_ = true;
                            colorMapEditorStatus_ = "Unsaved changes";
                            RefreshColorMapEditorPreview(grid, renderer);
                        } else {
                            colorMapEditorStatus_ = "Maximum alpha stops reached (" +
                                                    std::to_string(MarkerMax) + ").";
                        }
                    } else if (mouse.y >= gradientOrigin.y + topHalfHeight &&
                               mouse.y <= gradientOrigin.y + 50.0F) {
                        const int countBefore = colorMapGradientState_.ColorCount;
                        const auto color = colorMapGradientState_.GetColorAndIntensity(position);
                        colorMapGradientState_.AddColorMarker(position,
                                                              {color[0], color[1], color[2]},
                                                              color[3]);
                        if (colorMapGradientState_.ColorCount != countBefore) {
                            colorMapEditorDirty_ = true;
                            colorMapEditorStatus_ = "Unsaved changes";
                            RefreshColorMapEditorPreview(grid, renderer);
                        } else {
                            colorMapEditorStatus_ = "Maximum colour stops reached (" +
                                                    std::to_string(MarkerMax) + ").";
                        }
                    }
                }
            }

            if (ImGradientHDR(reinterpret_cast<int32_t>(0x434D4150),
                              colorMapGradientState_, colorMapGradientTemporary_, true)) {
                colorMapEditorDirty_ = true;
                colorMapEditorStatus_ = "Unsaved changes";
                RefreshColorMapEditorPreview(grid, renderer);
            }

            if (colorMapGradientTemporary_.selectedMarkerType == ImGradientHDRMarkerType::Color) {
                auto* marker = colorMapGradientState_.GetColorMarker(
                    colorMapGradientTemporary_.selectedIndex);
                if (marker) {
                    float elevation = -32767.0F + marker->Position * 65534.0F;
                    if (ImGui::DragFloat("Elevation", &elevation, 16.0F, -32767.0F, 32767.0F, "%.1f")) {
                        marker->Position = std::clamp((elevation + 32767.0F) / 65534.0F, 0.0F, 1.0F);
                        colorMapEditorDirty_ = true;
                        colorMapEditorStatus_ = "Unsaved changes";
                        RefreshColorMapEditorPreview(grid, renderer);
                    }
                    if (ImGui::ColorEdit3("Colour", marker->Color.data())) {
                        colorMapEditorDirty_ = true;
                        colorMapEditorStatus_ = "Unsaved changes";
                        RefreshColorMapEditorPreview(grid, renderer);
                    }
                    if (ImGui::SliderFloat("Intensity", &marker->Intensity, 0.0F, 4.0F)) {
                        colorMapEditorDirty_ = true;
                        colorMapEditorStatus_ = "Unsaved changes";
                        RefreshColorMapEditorPreview(grid, renderer);
                    }
                    if (ImGui::Button("Remove selected colour stop") &&
                        colorMapGradientState_.ColorCount > 2) {
                        colorMapGradientState_.RemoveColorMarker(
                            colorMapGradientTemporary_.selectedIndex);
                        colorMapGradientTemporary_.selectedMarkerType = ImGradientHDRMarkerType::Unknown;
                        colorMapGradientTemporary_.selectedIndex = -1;
                        colorMapEditorDirty_ = true;
                        colorMapEditorStatus_ = "Unsaved changes";
                        RefreshColorMapEditorPreview(grid, renderer);
                    }
                }
            } else if (colorMapGradientTemporary_.selectedMarkerType == ImGradientHDRMarkerType::Alpha) {
                auto* marker = colorMapGradientState_.GetAlphaMarker(
                    colorMapGradientTemporary_.selectedIndex);
                if (marker && ImGui::SliderFloat("Alpha", &marker->Alpha, 0.0F, 1.0F)) {
                    colorMapEditorDirty_ = true;
                    colorMapEditorStatus_ = "Unsaved changes";
                    RefreshColorMapEditorPreview(grid, renderer);
                }
            }

            const auto cancelEditor = [&]() {
                try {
                    const std::string name = colorMapEditorOriginalName_.empty()
                        ? colorMapEditorName_ : colorMapEditorOriginalName_;
                    if (name.empty()) throw std::runtime_error("No colour map is selected.");
                    auto restored = ColorMap::Load(colorMapDirectory_ / name);
                    colorMapCache_.insert_or_assign(name, std::move(restored));
                    const auto& cached = GetColorMap(name);
                    for (const auto& layer : grid.GetLayers()) {
                        if (std::string(layer->GetColorMap()) == name)
                            renderer.RefreshColorMap(cached, false);
                        if (std::string(layer->GetSelectionColorMap()) == name)
                            renderer.RefreshColorMap(cached, true);
                    }
                    if (densityColorMapConfigured_ && densityColorMapName_ == name)
                        renderer.SetDensityColorMap(cached);
                    if (grid.HasActiveLayer()) {
                        if (std::string(grid.GetActiveLayer().GetColorMap()) == name)
                            renderer.SetColorMap(cached);
                        if (std::string(grid.GetActiveLayer().GetSelectionColorMap()) == name)
                            renderer.SetSelectionColorMap(cached);
                    }
                    LoadColorMapEditor(name);
                    SyncLayerStack(grid, renderer);
                    colorMapEditorDirty_ = false;
                    ImGui::CloseCurrentPopup();
                } catch (const std::exception& error) {
                    colorMapEditorStatus_ = "Cancel failed";
                    legendError_ = error.what();
                    legendErrorOpen_ = true;
                }
            };

            if (ImGui::Button("OK")) {
                colorMapEditorDirty_ = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Save")) {
                SaveColorMapEditor(grid, renderer);
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
                if (CancelColorMapEditor(grid, renderer)) {
                    ImGui::CloseCurrentPopup();
                }
            }
        }
        ImGui::EndPopup();
    }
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
                const auto stops = GetColorMap(std::string(layer.GetColorMap())).PackRgbaStops();
                const ImVec2 min = ImGui::GetCursorScreenPos();
                const ImRect preview = ImGui::GetCurrentContext()->ComboPreviewData.PreviewRect;
                const ImVec2 max(preview.Max.x - ImGui::GetStyle().FramePadding.x,
                                 preview.Max.y - ImGui::GetStyle().FramePadding.y);
                const float gradientWidth = std::max(0.0F, max.x - min.x);
                const auto color = [&](std::size_t index) {
                    const auto& stop = stops[index * 2];
                    return ImGui::GetColorU32(ImVec4(stop.y, stop.z, stop.w, stops[index * 2 + 1].x));
                };
                for (std::size_t i = 1; i < stops.size() / 2; ++i) {
                    const float left = min.x + gradientWidth * (stops[(i - 1) * 2].x + 32767.0F) /
                                                   65534.0F;
                    const float right = min.x + gradientWidth * (stops[i * 2].x + 32767.0F) /
                                                    65534.0F;
                    ImGui::GetWindowDrawList()->AddRectFilledMultiColor(
                        ImVec2(left, min.y), ImVec2(right, max.y),
                        color(i - 1), color(i), color(i), color(i - 1));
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
        ImGui::BeginDisabled(automationEditActive_);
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
                if (isActive && !visible && (stroke_ || selectionStroke_)) {
                    layerError_ = "Finish the current stroke before hiding the active layer.";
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
            if (!automationEditActive_ && ImGui::BeginDragDropSource()) {
                const std::string payload(layer.GetName());
                ImGui::SetDragDropPayload("OSWALD_LAYER", payload.c_str(), payload.size() + 1);
                ImGui::TextUnformatted(payload.c_str());
                ImGui::EndDragDropSource();
            }
            if (!automationEditActive_ && ImGui::BeginDragDropTarget()) {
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
            if (!automationEditActive_ && ImGui::IsWindowHovered() &&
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
        ImGui::EndDisabled();
    }

    if (automationEditActive_) {
        ImGui::End();
        SyncLayerStack(grid, renderer);
        return;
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
        if (!colorMapDirectory_.empty()) {
            renderer.SetLayerStack(std::move(renderLayers));
        }
        renderer.SetLayerVisible(grid.HasActiveLayer() && grid.GetActiveLayer().IsVisible());
    } catch (const std::exception& error) {
        renderer.ClearLayerStack();
        renderer.SetLayerVisible(grid.HasActiveLayer() && grid.GetActiveLayer().IsVisible());
        layerError_ = error.what();
    }
}

void UIManager::FinishPolygonSelection(SphericalGrid& grid, GlobeRenderer& renderer) {
    (void)renderer;
    if (polygonPoints_.size() >= 3) {
        if (computeBackendPreference_ == ComputeBackendPreference::Gpu) {
            StartGpuSelection(grid, SelectionComputeOperation::ByValue, polygonPoints_);
            SetSelectionMode(SelectionMode::None);
            return;
        }
        StartSelectionStroke(grid, polygonAdditive_, polygonPoints_);
    }
    SetSelectionMode(SelectionMode::None);
}

void UIManager::StartStamp(SphericalGrid& grid, glm::dvec3 centre) {
    if (editFuture_.valid() || stampFuture_.valid() || brushFuture_.valid() || selectionFuture_.valid() ||
        filterFuture_.valid() || gpuFuture_.valid() || gridFuture_.valid() || automationEditActive_ ||
        stroke_ || selectionStroke_ || !grid.HasActiveLayer() || !stampImage_ || stampLoadFuture_.valid()) {
        throw std::logic_error("Cannot apply a stamp while another edit or stamp load is active.");
    }
    const auto snapshot = grid.GetSnapshot();
    const auto validity = grid.GetElevationLayer().GetValidity();
    std::vector<std::uint8_t> capturedValidity(validity.begin(), validity.end());
    stampDocument_ = grid.GetDocumentId();
    stampTarget_ = grid.GetActiveLayer().GetIdentity()->value;
    stampRevision_ = grid.GetDocumentRevision();
    stampMeshRevision_ = grid.GetMeshRevision();
    auto future = std::async(std::launch::async,
        [snapshot, image = stampImage_, mask = stampMask_, settings = stampSettings_, centre,
         validity = std::move(capturedValidity)]() mutable {
            const RasterStamp stamp(*image, mask.get(), settings, centre, snapshot->GetOptions().planetRadius);
            Stroke result;
            result.original.reserve(snapshot->GetVertices().size());
            for (const auto& vertex : snapshot->GetVertices()) result.original.push_back(vertex.elevation);
            result.working = result.original;
            result.originalValidity = std::move(validity);
            result.workingValidity = result.originalValidity;
            const auto changed = stamp.Apply(*snapshot, result.working, result.originalValidity);
            for (const auto i : changed) result.workingValidity[i] = 1;
            result.changed = result.original != result.working ||
                             result.originalValidity != result.workingValidity;
            return result;
        });
    stampFuture_ = std::move(future);
    stampDiscard_ = false;
    stampAwaitRelease_ = true;
    stampError_.clear();
}

void UIManager::PollStamp(SphericalGrid& grid, GlobeRenderer& renderer) {
    if (!stampFuture_.valid() ||
        stampFuture_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    try {
        auto result = stampFuture_.get();
        if (stampDiscard_) return;
        if (grid.GetDocumentId() != stampDocument_ || grid.GetDocumentRevision() != stampRevision_ ||
            grid.GetMeshRevision() != stampMeshRevision_ || !grid.HasActiveLayer() ||
            grid.GetActiveLayer().GetIdentity()->value != stampTarget_) {
            throw std::runtime_error("Document or active layer changed while stamp preparation was running.");
        }
        if (result.changed) {
            undoStack_.Execute(std::make_unique<BrushStrokeCommand>(
                grid, renderer, std::move(result.original), std::move(result.working),
                std::move(result.originalValidity), std::move(result.workingValidity)));
        }
    } catch (const std::exception& error) {
        ReportStampError(std::string("Raster stamp failed: ") + error.what());
    }
}

void UIManager::ProcessStampInput(SphericalGrid& grid, GlobeRenderer& renderer,
                                  const glm::mat4& modelMatrix, float zoom) {
    (void)renderer;
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) stampAwaitRelease_ = false;
    if (!stampActive_) return;
    const auto& io = ImGui::GetIO();
    if (io.WantCaptureMouse || !grid.HasActiveLayer() || !stampImage_ || stampLoadFuture_.valid()) return;
    const auto projection = camera_ ? camera_->GetProjection() : ViewProjection::Orthographic;
    const auto mvp = brushMvp(io.DisplaySize, modelMatrix, zoom, projection);
    const auto centre = pickView(io.MousePos, io.DisplaySize, mvp, projection);
    if (!centre) return;
    try {
        const auto snapshot = grid.GetSnapshot();
        const RasterStamp stamp(*stampImage_, stampMask_.get(),
                                stampSettings_, *centre, snapshot->GetOptions().planetRadius);
        if (!stampFuture_.valid() && !stampAwaitRelease_ && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            StartStamp(grid, *centre);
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
        ReportStampError(error.what());
    }
}

void UIManager::StartBrushStroke(SphericalGrid& grid) {
    if (editFuture_.valid() || stroke_ || brushFuture_.valid() || selectionFuture_.valid() || stampFuture_.valid() || automationEditActive_ || filterFuture_.valid() || gpuFuture_.valid() ||
        gridFuture_.valid() || !grid.HasActiveLayer()) {
        throw std::logic_error("Cannot begin a brush stroke while another edit is active.");
    }
    const auto snapshot = grid.GetSnapshot();
    const ElevationLayer* validityLayer = &grid.GetElevationLayer();
    auto work = std::make_shared<BrushWork>();
    brushDocument_ = grid.GetDocumentId();
    brushTarget_ = grid.GetActiveLayer().GetIdentity()->value;
    brushRevision_ = grid.GetDocumentRevision();
    brushMeshRevision_ = grid.GetMeshRevision();
    auto future = std::async(std::launch::async,
        [snapshot, validityLayer, work]() mutable {
        Stroke state;
        bool captured = false;
        for (;;) {
            BrushDab dab;
            {
                std::unique_lock lock(work->mutex);
                work->ready.wait(lock, [&] { return work->finish || !work->dabs.empty(); });
                if (work->discard || (work->finish && work->dabs.empty())) break;
                dab = std::move(work->dabs.front());
                work->dabs.pop_front();
            }
            if (!captured) {
                state.original.reserve(snapshot->GetVertices().size());
                for (const auto& vertex : snapshot->GetVertices()) {
                    state.original.push_back(vertex.elevation);
                }
                state.working = state.original;
                const auto& validity = validityLayer->GetValidity();
                state.originalValidity.assign(validity.begin(), validity.end());
                state.workingValidity = state.originalValidity;
                if (state.originalValidity.size() != state.original.size()) {
                    throw std::runtime_error("Brush validity count does not match the terrain.");
                }
                {
                    std::lock_guard lock(work->mutex);
                    work->initial = state;
                }
                captured = true;
            }
            const auto start = std::chrono::steady_clock::now();
            std::vector<std::size_t> changed;
            std::optional<std::string> error;
            if (!dab.tool) throw std::logic_error("Brush dab does not have an owned tool.");
            const bool continuous = dab.tool->IsContinuous();
            dab.settings.validity = continuous ? std::span<const std::uint8_t>(state.workingValidity)
                                               : std::span<const std::uint8_t>(state.originalValidity);
            dab.settings.writeNoData = true;
            auto& values = continuous ? state.working : state.scratch;
            if (!continuous && values.empty()) values = state.original;
            try {
                changed = dab.tool->Apply(*snapshot, dab.center, values, dab.settings, dab.elapsed);
            } catch (const std::exception& failure) {
                // BrushTool's strong exception guarantee leaves a failed dab unchanged.
                error = failure.what();
            }
            if (values.size() != state.original.size()) {
                throw std::runtime_error("Brush returned an invalid elevation count.");
            }
            std::vector<std::size_t> published;
            for (const auto index : changed) {
                if (index >= state.original.size() || !std::isfinite(values[index])) {
                    throw std::runtime_error("Brush returned an invalid dab result.");
                }
                values[index] = std::clamp(values[index], -32767.0F, 32767.0F);
                if (continuous) {
                    published.push_back(index);
                } else {
                    const float baseline = state.originalValidity[index] ? state.original[index] : 0.0F;
                    if (!state.workingValidity[index] ||
                        std::abs(values[index] - baseline) > std::abs(state.working[index] - baseline)) {
                        state.working[index] = values[index];
                        published.push_back(index);
                    }
                    values[index] = state.original[index];
                }
            }
            for (const auto index : published) state.workingValidity[index] = 1;
            const auto milliseconds = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - start).count();
            std::unordered_map<std::size_t, float> pending;
            // Move the mailbox in constant time; merge outside the lock so a
            // large footprint never makes the UI wait for per-vertex work.
            {
                std::lock_guard lock(work->mutex);
                pending.swap(work->preview);
            }
            for (const auto index : published) pending[index] = state.working[index];
            {
                std::lock_guard lock(work->mutex);
                pending.swap(work->preview);
                if (error) work->error = std::move(error);
                work->applyMilliseconds += milliseconds;
                work->changedCount += published.size();
            }
        }
        for (const auto value : state.working) {
            if (!std::isfinite(value) || value < -32767.0F || value > 32767.0F) {
                throw std::runtime_error("Brush returned an invalid elevation.");
            }
        }
        state.changed = state.original != state.working || state.originalValidity != state.workingValidity;
        return state;
    });
    brushFinishing_ = brushDiscard_ = false;
    brushBacklogError_.clear();
    brushError_.clear();
    stroke_ = Stroke{};
    brushWork_ = std::move(work);
    brushFuture_ = std::move(future);
}

void UIManager::QueueBrushDab(const BrushTool& tool, BrushSettings settings,
                             glm::dvec3 center, double elapsed) {
    if (!brushWork_ || brushFinishing_) return;
    auto owned = tool.Clone();
    if (!owned) throw std::logic_error("Brush did not provide an owned copy.");
    settings.validity = {};
    {
        std::lock_guard lock(brushWork_->mutex);
        if (brushWork_->dabs.size() >= maxPendingBrushDabs) {
            brushBacklogError_ = "Brush input exceeded the pending-dab limit; finishing accepted dabs. Release to start a new stroke.";
            brushError_ = brushBacklogError_;
            brushWork_->finish = true;
            brushFinishing_ = brushAwaitRelease_ = true;
        } else {
            brushWork_->dabs.push_back({std::move(owned), settings, center, elapsed});
        }
    }
    brushWork_->ready.notify_one();
}

void UIManager::FinishBrushStroke(bool discard) {
    if (!brushWork_) return;
    {
        std::lock_guard lock(brushWork_->mutex);
        brushWork_->finish = true;
        brushWork_->discard |= discard;
        if (discard) brushWork_->dabs.clear();
    }
    brushFinishing_ = true;
    brushDiscard_ |= discard;
    brushWork_->ready.notify_one();
}

void UIManager::PollBrushStroke(SphericalGrid& grid, GlobeRenderer& renderer) {
    if (!brushFuture_.valid()) return;
    const auto restorePreview = [&] {
        renderer.ClearLayerValidityPreview();
        if (grid.GetDocumentId() != brushDocument_ || grid.GetMeshRevision() != brushMeshRevision_) return;
        for (const auto& layer : grid.GetLayers()) {
            if (layer->GetIdentity()->value == brushTarget_) {
                renderer.UpdateLayerElevations(*layer, layer->GetValues());
                break;
            }
        }
    };
    const bool targetMatches = grid.GetDocumentId() == brushDocument_ &&
        grid.GetDocumentRevision() == brushRevision_ && grid.GetMeshRevision() == brushMeshRevision_ &&
        grid.HasActiveLayer() && grid.GetActiveLayer().GetIdentity()->value == brushTarget_;
    if (!targetMatches) {
        brushError_ = "Brush stroke discarded: document or active layer changed.";
        if (!brushDiscard_) restorePreview();
        FinishBrushStroke(true);
    }
    std::optional<Stroke> initial;
    std::unordered_map<std::size_t, float> preview;
    double milliseconds;
    std::size_t changedCount;
    {
        std::lock_guard lock(brushWork_->mutex);
        initial.swap(brushWork_->initial);
        preview.swap(brushWork_->preview);
        if (brushWork_->error && !brushDiscard_) {
            brushError_ = brushBacklogError_.empty() ? std::move(*brushWork_->error) : brushBacklogError_;
            brushWork_->error.reset();
        }
        milliseconds = std::exchange(brushWork_->applyMilliseconds, 0);
        changedCount = std::exchange(brushWork_->changedCount, 0);
    }
    if (initial) stroke_ = std::move(*initial);
    if (latencyProfileSink) latencyProfileSink->Add(LatencyStage::BrushApply, milliseconds);
    latencyProfileCount(LatencyCounter::BrushChanged, changedCount);
    if (!brushDiscard_ && !preview.empty()) {
        latencyProfileSynchronize(LatencyStage::SyncPrior);
        const LatencyProfileScope timing(LatencyStage::BrushUpload);
        bool validityChanged = false;
        std::vector<std::size_t> changedIndices;
        changedIndices.reserve(preview.size());
        for (const auto& [index, value] : preview) {
            if (index >= stroke_->working.size() || index >= stroke_->workingValidity.size()) continue;
            stroke_->working[index] = value;
            changedIndices.push_back(index);
            validityChanged |= !stroke_->workingValidity[index];
            stroke_->workingValidity[index] = 1;
        }
        if (stroke_->working.size() == grid.GetSnapshot()->GetVertices().size()) {
            if (!changedIndices.empty()) {
                if (validityChanged) {
                    renderer.PreviewLayerValidity(grid.GetElevationLayer(), stroke_->workingValidity);
                }
                renderer.UpdateLayerElevations(grid.GetElevationLayer(), stroke_->working, changedIndices);
            }
        }
    }
    if (brushFuture_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    bool committed = false;
    try {
        auto result = brushFuture_.get();
        renderer.ClearLayerValidityPreview();
        if (!brushDiscard_ && result.changed) {
            undoStack_.Execute(std::make_unique<BrushStrokeCommand>(
                grid, renderer, std::move(result.original), std::move(result.working),
                std::move(result.originalValidity), std::move(result.workingValidity)));
            committed = true;
        }
    } catch (const std::exception& error) {
        brushError_ = std::string("Brush stroke discarded: ") + error.what();
        brushDiscard_ = true;
    }
    renderer.ClearLayerValidityPreview();
    if (!committed) restorePreview();
    brushWork_.reset();
    stroke_.reset();
}

void UIManager::ProcessBrushInput(SphericalGrid& grid, GlobeRenderer& renderer,
                                  const glm::mat4& modelMatrix, float zoom) {
    auto& io = ImGui::GetIO();
    const auto projection = camera_ == nullptr ? ViewProjection::Orthographic
                                               : camera_->GetProjection();
    const double mapCenterLongitude = camera_ == nullptr ? 0.0 : camera_->GetMapCenterLongitude();
    const auto mvp = brushMvp(io.DisplaySize, modelMatrix, zoom, projection);
    const bool captured = io.WantCaptureMouse;
    PollBrushStroke(grid, renderer);
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) brushAwaitRelease_ = false;
    if (stroke_ && (!ImGui::IsMouseDown(ImGuiMouseButton_Left) || !brushTools_.IsActive())) {
        FinishBrushStroke();
    }

    std::optional<glm::dvec3> cursorCenter;
    if (brushTools_.IsActive() && !captured) {
        {
            const LatencyProfileScope timing(LatencyStage::BrushPick);
            cursorCenter = pickView(io.MousePos, io.DisplaySize, mvp, projection);
        }
        if (!stroke_ && !brushAwaitRelease_ &&
            ImGui::IsMouseClicked(ImGuiMouseButton_Left) && cursorCenter) {
            try {
                StartBrushStroke(grid);
            } catch (const std::exception& error) {
                brushError_ = error.what();
            }
        }
    }

    if (stroke_ && !brushFinishing_ && brushTools_.IsActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
        !captured && cursorCenter) {
        try {
            QueueBrushDab(brushTools_.GetSelectedTool(), brushTools_.GetSettings(), *cursorCenter, io.DeltaTime);
        } catch (const std::exception& error) {
            brushBacklogError_ = brushError_ = error.what();
            FinishBrushStroke();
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

void UIManager::StartSelectionStroke(SphericalGrid& grid, bool additive,
                                      std::vector<glm::dvec3> polygon) {
    if (editFuture_.valid() || selectionFuture_.valid() || brushFuture_.valid() || stampFuture_.valid() || stroke_ || selectionStroke_ || gpuFuture_.valid() ||
        filterFuture_.valid() || gridFuture_.valid() || automationEditActive_) {
        throw std::logic_error("Cannot begin selection painting while another edit is active.");
    }
    const auto snapshot = grid.GetSnapshot();
    selectionDocument_ = grid.GetDocumentId();
    selectionTarget_ = grid.HasActiveLayer() ? grid.GetActiveLayer().GetIdentity()->value : std::string{};
    selectionRevision_ = grid.GetDocumentRevision();
    selectionMeshRevision_ = grid.GetMeshRevision();
    auto work = std::make_shared<SelectionWork>();
    const bool isPolygon = !polygon.empty();
    auto future = std::async(std::launch::async, [snapshot, additive, work, polygon = std::move(polygon)] {
        SelectionStroke state;
        state.before = selectionWeightsOf(*snapshot);
        state.wasActive = snapshot->HasSelection();
        if (!polygon.empty()) {
            state.working = SelectSphericalPolygon(*snapshot, polygon);
            if (additive && state.wasActive) {
                std::transform(state.working.begin(), state.working.end(), state.before.begin(),
                               state.working.begin(), [](float a, float b) { return std::max(a, b); });
            }
            // Completed polygons retain their one-command history semantics, even for an unchanged mask.
            state.changed = true;
            return state;
        }
        state.working = additive && state.wasActive ? state.before : std::vector<float>(state.before.size(), 0);
        {
            auto initial = state.working;
            std::lock_guard lock(work->mutex);
            work->initial = std::move(initial);
        }
        RadiusSelectionTool tool;
        for (;;) {
            SelectionDab dab;
            {
                std::unique_lock lock(work->mutex);
                work->ready.wait(lock, [&] { return work->finish || !work->dabs.empty(); });
                if (work->discard || (work->finish && work->dabs.empty())) break;
                dab = work->dabs.front();
                work->dabs.pop_front();
            }
            const auto start = std::chrono::steady_clock::now();
            const auto changed = tool.Apply(*snapshot, dab.center, state.working, dab.settings);
            const auto milliseconds = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - start).count();
            std::unordered_map<std::size_t, float> pending;
            {
                std::lock_guard lock(work->mutex);
                pending.swap(work->preview);
            }
            for (const auto i : changed) pending[i] = state.working[i];
            {
                std::lock_guard lock(work->mutex);
                pending.swap(work->preview);
                work->milliseconds += milliseconds;
                work->changedCount += changed.size();
            }
        }
        state.changed = !state.wasActive || state.before != state.working;
        return state;
    });
    selectionStroke_.emplace();
    selectionWork_ = std::move(work);
    selectionFuture_ = std::move(future);
    selectionFinishing_ = isPolygon;
    selectionDiscard_ = false;
    selectionActiveAfter_ = true;
    selectionError_.clear();
}

void UIManager::QueueSelectionDab(glm::dvec3 center, SelectionSettings settings) {
    if (!selectionWork_ || selectionFinishing_) return;
    {
        std::lock_guard lock(selectionWork_->mutex);
        if (selectionWork_->dabs.size() >= maxPendingSelectionDabs) {
            selectionError_ = "Selection input exceeded the pending-dab limit; finishing accepted dabs. Release to start again.";
            selectionWork_->finish = true;
            selectionFinishing_ = selectionAwaitRelease_ = true;
        } else {
            selectionWork_->dabs.push_back({center, settings});
        }
    }
    selectionWork_->ready.notify_one();
}

void UIManager::FinishSelectionStroke(bool discard) {
    if (!selectionWork_) return;
    {
        std::lock_guard lock(selectionWork_->mutex);
        selectionWork_->finish = true;
        selectionWork_->discard |= discard;
        if (discard) selectionWork_->dabs.clear();
    }
    selectionFinishing_ = true;
    selectionDiscard_ |= discard;
    selectionWork_->ready.notify_one();
}

void UIManager::PollSelectionStroke(SphericalGrid& grid, GlobeRenderer& renderer) {
    if (!selectionFuture_.valid()) return;
    const auto target = grid.HasActiveLayer() ? grid.GetActiveLayer().GetIdentity()->value : std::string{};
    if (grid.GetDocumentId() != selectionDocument_ || grid.GetDocumentRevision() != selectionRevision_ ||
        grid.GetMeshRevision() != selectionMeshRevision_ || target != selectionTarget_) {
        selectionError_ = "Selection stroke discarded: document or active layer changed.";
        FinishSelectionStroke(true);
    }
    std::optional<std::vector<float>> initial;
    std::unordered_map<std::size_t, float> preview;
    double milliseconds;
    std::size_t changedCount;
    {
        std::lock_guard lock(selectionWork_->mutex);
        initial.swap(selectionWork_->initial);
        preview.swap(selectionWork_->preview);
        milliseconds = std::exchange(selectionWork_->milliseconds, 0);
        changedCount = std::exchange(selectionWork_->changedCount, 0);
    }
    if (latencyProfileSink) latencyProfileSink->Add(LatencyStage::SelectionApply, milliseconds);
    latencyProfileCount(LatencyCounter::SelectionChanged, changedCount);
    if (!selectionDiscard_ && (initial || !preview.empty())) {
        latencyProfileSynchronize(LatencyStage::SyncPrior);
        std::vector<std::size_t> changed;
        changed.reserve(preview.size());
        {
            const LatencyProfileScope timing(LatencyStage::SelectionVertices);
            if (initial) selectionStroke_->working = std::move(*initial);
            for (const auto& [i, weight] : preview) {
                selectionStroke_->working[i] = weight;
                changed.push_back(i);
            }
        }
        const LatencyProfileScope timing(LatencyStage::SelectionUpload);
        renderer.UpdateSelectionWeights(selectionStroke_->working, selectionActiveAfter_,
            initial ? std::span<const std::size_t>{} : std::span<const std::size_t>(changed));
    }
    if (selectionFuture_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    bool committed = false;
    try {
        auto result = selectionFuture_.get();
        if (!selectionDiscard_ && (result.changed || result.wasActive != selectionActiveAfter_)) {
            undoStack_.Execute(std::make_unique<SelectionCommand>(
                grid, renderer, std::move(result.before), result.wasActive, std::move(result.working),
                selectionActiveAfter_));
            committed = true;
        }
    } catch (const std::exception& error) {
        selectionError_ = std::string("Selection stroke discarded: ") + error.what();
    }
    selectionStroke_.reset();
    selectionWork_.reset();
    if (!committed) renderer.UpdateSelection(grid.GetSnapshot()->GetVertices(), grid.GetSnapshot()->HasSelection());
    if (!selectionError_.empty() && selectionMode_ == SelectionMode::None) {
        projectError_ = selectionError_;
        projectErrorOpen_ = true;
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

    PollSelectionStroke(grid, renderer);
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) selectionAwaitRelease_ = false;
    if (selectionStroke_ && (!ImGui::IsMouseDown(ImGuiMouseButton_Left) || !radiusMode)) FinishSelectionStroke();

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
            if (selectionFuture_.valid()) return;
            polygonPoints_.clear();
            const auto snapshot = grid.GetSnapshot();
            if (snapshot->HasSelection()) {
                try {
                    StartSelectionStroke(grid, false);
                    selectionActiveAfter_ = false;
                    FinishSelectionStroke();
                } catch (const std::exception& error) {
                    selectionError_ = error.what();
                }
            } else {
                renderer.UpdateSelection(snapshot->GetVertices(), false);
            }
            return;
        }
    }

    if (radiusMode && !selectionStroke_ && !selectionAwaitRelease_ && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
        !captured && cursorCenter) {
        try {
            StartSelectionStroke(grid, io.KeyShift);
        } catch (const std::exception& error) {
            selectionError_ = error.what();
        }
    }

    if (radiusMode && selectionStroke_ && !selectionFinishing_ && ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
        !captured && cursorCenter) {
        try {
            QueueSelectionDab(*cursorCenter, selectionSettings_);
        } catch (const std::exception& error) {
            selectionError_ = error.what();
            FinishSelectionStroke(true);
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
            !projectDirectory_.empty() ? std::filesystem::path(projectDirectory_) :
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

void UIManager::StartCpuRasterImport(SphericalGrid& grid, const std::filesystem::path& path) {
    if (!grid.HasActiveLayer()) throw std::logic_error("Activate an elevation layer before importing.");
    auto snapshot = grid.GetSnapshot();
    const auto& validity = grid.GetElevationLayer().GetValidity();
    auto beforeValidity = std::vector<std::uint8_t>(validity.begin(), validity.end());
    auto previousRaster = raster_;
    auto previousPath = loadedRasterPath_;

    StartEditJob(grid, "Raster import",
        [this, snapshot = std::move(snapshot), beforeValidity = std::move(beforeValidity),
         previousRaster = std::move(previousRaster), previousPath = std::move(previousPath), path]() mutable
        -> EditCompletion {
            auto loaded = std::make_shared<ElevationRaster>(ElevationRaster::Load(path));
            auto importedElevations = loaded->SampleElevations(*snapshot);
            auto importedValidity = loaded->SampleValidity(*snapshot);
            std::vector<float> previousElevations;
            previousElevations.reserve(snapshot->GetVertices().size());
            for (const auto& vertex : snapshot->GetVertices()) {
                previousElevations.push_back(vertex.elevation);
            }
            if (importedElevations.size() != previousElevations.size() ||
                importedValidity.size() != previousElevations.size()) {
                throw std::runtime_error("Raster import returned invalid raster elevation or validity size.");
            }
            for (float elevation : importedElevations) {
                if (!std::isfinite(elevation) || elevation < -32767 || elevation > 32767) {
                    throw std::runtime_error("Raster import returned invalid elevations.");
                }
            }
            return [this, previousElevations = std::move(previousElevations),
                    importedElevations = std::move(importedElevations),
                    beforeValidity = std::move(beforeValidity),
                    importedValidity = std::move(importedValidity),
                    previousRaster = std::move(previousRaster), previousPath = std::move(previousPath),
                    loaded, path](SphericalGrid& target, GlobeRenderer& renderer) mutable {
                undoStack_.Execute(std::make_unique<RasterImportCommand>(
                    *this, target, renderer, std::move(previousElevations),
                    std::move(importedElevations), std::move(beforeValidity),
                    std::move(importedValidity), previousRaster, previousPath, loaded, path));
            };
        });
}

void UIManager::StartGpuRasterImport(SphericalGrid& grid, const std::filesystem::path& path) {
    if (!grid.HasActiveLayer()) throw std::logic_error("Activate an elevation layer before importing.");
    auto snapshot = grid.GetSnapshot();
    const auto mask = grid.GetElevationLayer().GetValidity();
    std::vector<std::uint8_t> beforeValidity(mask.begin(), mask.end());
    const auto shaders = ApplicationShadersDirectory() / "compute";
    StartGpuOperation(grid, "Raster import",
        [this, snapshot, beforeValidity = std::move(beforeValidity), previousRaster = raster_,
         previousPath = loadedRasterPath_, path, shaders](ComputeContext& compute) -> GpuCompletion {
            auto loaded = std::make_shared<ElevationRaster>(ElevationRaster::Load(path));
            auto after = loaded->SampleElevations(*snapshot, compute, shaders);
            auto afterValidity = loaded->SampleValidity(*snapshot);
            std::vector<float> before;
            for (const auto& vertex : snapshot->GetVertices()) before.push_back(vertex.elevation);
            if (after.size() != before.size() || afterValidity.size() != before.size() ||
                std::any_of(after.begin(), after.end(), [](float value) {
                    return !std::isfinite(value) || value < -32767 || value > 32767;
                })) throw std::runtime_error("GPU returned invalid raster elevations.");
            return [this, before = std::move(before), after = std::move(after),
                    beforeValidity = std::move(beforeValidity), afterValidity = std::move(afterValidity),
                    previousRaster, previousPath, loaded, path]
                   (SphericalGrid& target, GlobeRenderer& renderer) mutable {
                undoStack_.Execute(std::make_unique<RasterImportCommand>(
                    *this, target, renderer, std::move(before), std::move(after),
                    std::move(beforeValidity), std::move(afterValidity), previousRaster,
                    previousPath, loaded, path));
            };
        }, GpuErrorTarget::Raster);
}

void UIManager::StartGpuExport(SphericalGrid& grid, const std::filesystem::path& path) {
    const bool layerOnly = projectAction_ == ProjectAction::ExportLayer;
    const bool image = projectAction_ == ProjectAction::ExportImage;
    auto input = ElevationRaster::CaptureExport(grid, layerOnly);
    std::optional<ColorMap> colorMap, selectionMap;
    if (image || (layerOnly && exportLayerColor_)) {
        colorMap = GetColorMap(std::string(grid.GetActiveLayer().GetColorMap()));
    }
    if (image && exportSelectionHighlight_) {
        selectionMap = GetColorMap(std::string(grid.GetActiveLayer().GetSelectionColorMap()));
    }
    const auto shaders = ApplicationShadersDirectory() / "compute";
    StartGpuOperation(grid, "Raster export",
        [input = std::move(input), path, shaders, colorMap = std::move(colorMap),
         selectionMap = std::move(selectionMap), layerOnly, width = exportWidth_,
         sampleType = !image && !layerOnly ? static_cast<ElevationRaster::TiffSampleType>(exportTiffSampleType_)
                                          : ElevationRaster::TiffSampleType::Grayscale8,
         bitDepth = layerOnly && !exportLayerColor_ ? static_cast<ElevationRaster::LayerBitDepth>(exportLayerBitDepth_)
                                                   : ElevationRaster::LayerBitDepth::Grayscale8]
        (ComputeContext& compute) mutable -> GpuCompletion {
            ElevationRaster::ExportPrepared(path, std::move(input), width, width / 2, sampleType,
                colorMap ? &*colorMap : nullptr, selectionMap ? &*selectionMap : nullptr,
                &compute, shaders, layerOnly, bitDepth);
            return {};
        }, GpuErrorTarget::Project, true);
}

void UIManager::PerformProjectAction(SphericalGrid& grid, GlobeRenderer& renderer,
                                     const std::filesystem::path& path) {
    if (computeBackendPreference_ == ComputeBackendPreference::Gpu &&
        (projectAction_ == ProjectAction::Export || projectAction_ == ProjectAction::ExportImage ||
         projectAction_ == ProjectAction::ExportLayer)) {
        StartGpuExport(grid, path);
        return;
    }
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
        ElevationRaster::Export(path, grid, exportWidth_, exportWidth_ / 2,
            static_cast<ElevationRaster::TiffSampleType>(exportTiffSampleType_));
    } else if (projectAction_ == ProjectAction::ExportImage) {
        const auto& layer = grid.GetActiveLayer();
        const auto& map = GetColorMap(std::string(layer.GetColorMap()));
        const auto* selectionMap = exportSelectionHighlight_ ?
            &GetColorMap(std::string(layer.GetSelectionColorMap())) : nullptr;
        ElevationRaster::ExportImage(path, grid, map, selectionMap,
                                     exportWidth_, exportWidth_ / 2);
    } else if (projectAction_ == ProjectAction::ExportLayer) {
        const auto* map = exportLayerColor_
            ? &GetColorMap(std::string(grid.GetActiveLayer().GetColorMap())) : nullptr;
        ElevationRaster::ExportLayer(path, grid, map, exportWidth_, exportWidth_ / 2,
                                     nullptr, {}, exportLayerColor_ ?
                                     ElevationRaster::LayerBitDepth::Grayscale8 :
                                     static_cast<ElevationRaster::LayerBitDepth>(exportLayerBitDepth_));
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
        if (splashAction_ == SplashAction::OpenProject) {
            CompleteSplashAction();
        }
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
                grid.SetPlanetParameters(request.options.planetRadius,
                                         request.options.semiMajorAxis,
                                         request.options.eccentricityRatio,
                                         request.options.obliquityDegrees);
                renderer.UploadGrid(*grid.GetSnapshot());
                previousOptions_ = options_;
            }
            if (splashAction_ == SplashAction::Planet) {
                if (selectedStartupChoice_ == StartupChoice::NewProjectFromMap) {
                    splashAction_ = SplashAction::OpenRaster;
                    rasterOpen_ = true;
                    rasterDialogTarget_ = RasterDialogTarget::Global;
                } else {
                    CompleteSplashAction();
                }
            }
            return true;
        });

    if (projectPickerOpen_ && !ImGui::IsPopupOpen("Project File")) {
        ifd::FileDialog::Instance().Close();
        projectPickerOpen_ = false;
    }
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
        ImGui::InputText("Folder", &projectDirectory_);
        ImGui::SameLine();
        bool perform = false;
        bool fileNameChanged = false;
        constexpr const char* pickerKey = "OswaldProjectFilePicker";
        bool pickerOpen = projectPickerOpen_;
        bool startingPicker = false;
        try {
            auto& picker = ifd::FileDialog::Instance();
            if (ImGui::Button("Browse...")) {
                if (!picker.CreateTexture || !picker.DeleteTexture) {
                    throw std::runtime_error("File browser texture callbacks are not initialized.");
                }
                const auto directory = projectDirectory_.empty() ? std::filesystem::current_path() :
                    std::filesystem::absolute(projectDirectory_);
                if (!std::filesystem::is_directory(directory)) {
                    throw std::invalid_argument("The selected folder does not exist or is not a directory.");
                }
                const char* filter = scriptFile ? "Brush scripts (*.toml){.toml},.*" :
                    !exporting ? "Oswald projects (*.oswald){.oswald},.*" :
                    exportFormat_ == 0 ? "PNG (*.png){.png},BMP (*.bmp){.bmp},TGA (*.tga){.tga},TIFF (*.tif;*.tiff){.tif,.tiff},.*" :
                    exportFormat_ == 1 ? "BMP (*.bmp){.bmp},PNG (*.png){.png},TGA (*.tga){.tga},TIFF (*.tif;*.tiff){.tif,.tiff},.*" :
                    exportFormat_ == 2 ? "TGA (*.tga){.tga},PNG (*.png){.png},BMP (*.bmp){.bmp},TIFF (*.tif;*.tiff){.tif,.tiff},.*" :
                                         "TIFF (*.tif;*.tiff){.tif,.tiff},PNG (*.png){.png},BMP (*.bmp){.bmp},TGA (*.tga){.tga},.*";
                // Open requires an existing file; Save accepts a new name and does not
                // confirm replacement in this version. The project dialog confirms all outputs.
                startingPicker = true;
                const bool started = opening ?
                    picker.Open(pickerKey, "Choose file", filter, false, directory.string()) :
                    picker.Save(pickerKey, "Choose file", filter, directory.string());
                startingPicker = false;
                if (!started) {
                    throw std::runtime_error("Another file browser is already open.");
                }
                pickerOpen = true;
                projectPickerOpen_ = true;
                projectError_.clear();
            }
            // Render the nested popup from its parent scope on every frame.
            if (projectPickerOpen_ && picker.IsDone(pickerKey)) {
                if (picker.HasResult()) {
                    const auto path = picker.GetResult();
                    projectDirectory_ = path.parent_path().string();
                    projectFileName_ = path.filename().string();
                    fileNameChanged = true;
                    projectError_.clear();
                }
                picker.Close();
                projectPickerOpen_ = false;
                // ImFileDialog::Close clears its state but does not close the ImGui popup.
                if (ImGui::IsPopupOpen("###OswaldProjectFilePicker")) {
                    ImGui::ClosePopupToLevel(ImGui::GetCurrentContext()->BeginPopupStack.Size, true);
                }
            }
        } catch (const std::exception& error) {
            if (startingPicker) ifd::FileDialog::Instance().Close();
            projectError_ = error.what();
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
                    path = std::filesystem::path(projectDirectory_) / path;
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
        if (ImGui::Button("Cancel") || (!overwriteOpen && !pickerOpen && ImGui::IsKeyPressed(ImGuiKey_Escape))) {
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
    projectBusy = projectBusy || editFuture_.valid();
    const bool canEditSelection = grid.HasActiveLayer() &&
                                  snapshot->HasSelection() && !projectBusy;
    ImGui::BeginDisabled(!canEditSelection);
    if (ImGui::MenuItem("Cut")) {
        EndPaste(true);
        try {
            StartClipboard(grid, ClipboardOperation::Cut);
        } catch (const std::exception& error) {
            ReportEditError(std::string("Cut failed: ") + error.what());
        }
    }
    if (ImGui::MenuItem("Copy")) {
        EndPaste(true);
        try {
            StartClipboard(grid, ClipboardOperation::Copy);
        } catch (const std::exception& error) {
            ReportEditError(std::string("Copy failed: ") + error.what());
        }
    }
    if (ImGui::MenuItem("Clear")) {
        EndPaste(true);
        try {
            StartClipboard(grid, ClipboardOperation::Clear);
        } catch (const std::exception& error) {
            ReportEditError(std::string("Clear failed: ") + error.what());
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
                         snapshot->HasSelection() && !editFuture_.valid() && !stroke_ && !selectionStroke_)) {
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
                ReportEditError(std::string("Flip selection failed: ") + error.what());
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

bool UIManager::IsManagedMacroActive() const {
    return macroActive_;
}

void UIManager::RenderAutomationDataValue() {
    const auto prompt = automationHost_ ? automationHost_->PendingDataValue() : std::nullopt;
    if (!dataValuePromptToken_ && prompt) {
        dataValuePromptToken_ = prompt->token;
        dataValuePromptValue_ = 0;
        inputIntegerValue_ = static_cast<std::int64_t>(std::clamp(0.0, prompt->minimum, prompt->maximum));
        inputFloatValue_ = std::clamp(0.0, prompt->minimum, prompt->maximum);
        inputSelected_.assign(prompt->options.size(), 0);
        if (!prompt->multiple && !inputSelected_.empty()) inputSelected_[0] = 1;
        inputError_.clear();
        inputComboOpen_ = false;
        ImGui::OpenPopup("Macro input");
    }
    if (ImGui::BeginPopupModal("Macro input", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        if (!prompt || prompt->token != dataValuePromptToken_) {
            ImGui::CloseCurrentPopup();
            dataValuePromptToken_.reset();
        } else {
            using automation::InputKind;
            const bool childPopupOpen = inputComboOpen_ ||
                ImGui::GetCurrentContext()->OpenPopupStack.Size > ImGui::GetCurrentContext()->BeginPopupStack.Size;
            inputComboOpen_ = false;
            if (prompt->kind == InputKind::DataValue) {
                ImGui::TextUnformatted("Select an elevation or data value.");
                ImGuiSliderFlags flags = ImGuiSliderFlags_AlwaysClamp;
                if (prompt->logarithmic) flags |= ImGuiSliderFlags_Logarithmic;
                ImGui::SliderInt("Value", &dataValuePromptValue_, -32767, 32767, "%d", flags);
            } else if (prompt->kind == InputKind::FloatSlider) {
                if (prompt->minimum != prompt->maximum) {
                    const long double scale = std::max(std::abs(static_cast<long double>(prompt->minimum)),
                                                       std::abs(static_cast<long double>(prompt->maximum))) * 1e-6L;
                    const auto transform = [scale, logarithmic = prompt->logarithmic](long double value) {
                        return logarithmic ? std::copysign(std::log1p(std::abs(value) / scale), value) : value;
                    };
                    const long double lower = transform(prompt->minimum);
                    const long double upper = transform(prompt->maximum);
                    double fraction = static_cast<double>((transform(inputFloatValue_) - lower) / (upper - lower));
                    const double zero = 0, one = 1;
                    if (ImGui::SliderScalar("Value", ImGuiDataType_Double, &fraction,
                                            &zero, &one, "", ImGuiSliderFlags_AlwaysClamp |
                                                              ImGuiSliderFlags_NoRoundToFormat)) {
                        if (fraction <= 0) inputFloatValue_ = prompt->minimum;
                        else if (fraction >= 1) inputFloatValue_ = prompt->maximum;
                        else {
                            const long double mapped = lower + (upper - lower) * fraction;
                            inputFloatValue_ = std::clamp(static_cast<double>(prompt->logarithmic
                                ? std::copysign(scale * std::expm1(std::abs(mapped)), mapped) : mapped),
                                prompt->minimum, prompt->maximum);
                        }
                    }
                    ImGui::Text("Selected: %.17g", inputFloatValue_);
                } else {
                    double fraction = 0;
                    const double zero = 0, one = 1;
                    ImGui::BeginDisabled();
                    ImGui::SliderScalar("Value", ImGuiDataType_Double, &fraction, &zero, &one, "");
                    ImGui::EndDisabled();
                    ImGui::Text("Selected: %.17g", inputFloatValue_);
                }
            } else if (prompt->kind == InputKind::IntegerSlider) {
                const auto minimum = static_cast<std::int64_t>(prompt->minimum);
                const auto maximum = static_cast<std::int64_t>(prompt->maximum);
                ImGuiSliderFlags flags = ImGuiSliderFlags_AlwaysClamp;
                if (prompt->logarithmic) flags |= ImGuiSliderFlags_Logarithmic;
                ImGui::SliderScalar("Value", ImGuiDataType_S64, &inputIntegerValue_,
                                    &minimum, &maximum, "%lld", flags);
            } else if (prompt->kind == InputKind::IntegerSpin) {
                const std::int64_t step = 1;
                ImGui::InputScalar("Value", ImGuiDataType_S64, &inputIntegerValue_, &step, nullptr, "%lld");
                inputIntegerValue_ = std::clamp(inputIntegerValue_,
                    static_cast<std::int64_t>(prompt->minimum), static_cast<std::int64_t>(prompt->maximum));
            } else {
                std::string preview;
                for (std::size_t i = 0; i < inputSelected_.size(); ++i) {
                    if (inputSelected_[i]) {
                        if (!preview.empty()) preview += ", ";
                        preview += prompt->options[i].label;
                    }
                }
                if (preview.empty()) preview = "(none)";
                if (ImGui::BeginCombo("Selection", preview.c_str())) {
                    inputComboOpen_ = true;
                    for (std::size_t i = 0; i < prompt->options.size(); ++i) {
                        ImGui::PushID(static_cast<int>(i));
                        const bool selected = inputSelected_[i] != 0;
                        if (ImGui::Selectable("##option", selected,
                                prompt->multiple ? ImGuiSelectableFlags_DontClosePopups : ImGuiSelectableFlags_None)) {
                            if (!prompt->multiple) std::fill(inputSelected_.begin(), inputSelected_.end(), 0);
                            inputSelected_[i] = prompt->multiple ? !selected : 1;
                        }
                        ImGui::GetWindowDrawList()->AddText(ImGui::GetItemRectMin(),
                            ImGui::GetColorU32(ImGuiCol_Text), prompt->options[i].label.c_str());
                        ImGui::PopID();
                    }
                    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
                    ImGui::EndCombo();
                }
            }
            if (!inputError_.empty()) ImGui::TextWrapped("%s", inputError_.c_str());
            const bool accepted = ImGui::Button("OK");
            ImGui::SameLine();
            const bool cancelled = ImGui::Button("Cancel") ||
                                   (!childPopupOpen && ImGui::IsKeyPressed(ImGuiKey_Escape));
            if (accepted) {
                automation::InputValue value;
                if (prompt->kind == InputKind::DataValue) value = std::int64_t(dataValuePromptValue_);
                else if (prompt->kind == InputKind::FloatSlider) value = inputFloatValue_;
                else if (prompt->kind == InputKind::IntegerSlider || prompt->kind == InputKind::IntegerSpin)
                    value = inputIntegerValue_;
                else {
                    std::vector<std::string> selected;
                    for (std::size_t i = 0; i < inputSelected_.size(); ++i)
                        if (inputSelected_[i]) selected.push_back(prompt->options[i].value);
                    value = std::move(selected);
                }
                try {
                    automationHost_->CompleteInput(prompt->token, std::move(value));
                    ImGui::CloseCurrentPopup();
                    dataValuePromptToken_.reset();
                } catch (const std::invalid_argument& error) {
                    inputError_ = error.what();
                }
            } else if (cancelled) {
                automationHost_->CompleteInput(prompt->token, std::nullopt);
                ImGui::CloseCurrentPopup();
                dataValuePromptToken_.reset();
            }
        }
        ImGui::EndPopup();
    }
}

void UIManager::PollManagedMacro() {
    if (!managedRunner_) return;
    managedRunner_->Pump();
    const auto snapshot = managedRunner_->Snapshot();

    if (macroProcess_ != MacroProcess::Macro) {
        macroOutput_ = snapshot.stdoutText;
        if (!snapshot.stderrText.empty()) {
            if (!macroOutput_.empty()) macroOutput_ += "\n";
            macroOutput_ += snapshot.stderrText;
        }
        if (managedRunner_->Running()) return;
        const auto process = macroProcess_;
        macroActive_ = false;
        managedRunner_.reset();
        if (!snapshot.startupError.empty() || !snapshot.exitCode || *snapshot.exitCode != 0) {
            macroExitSummary_ = process == MacroProcess::Check ? "Python client check failed"
                : process == MacroProcess::Install || process == MacroProcess::Package
                    ? "Python package installation failed"
                    : process == MacroProcess::Create ? "Python environment creation failed"
                    : process == MacroProcess::SaveEnvironment ? "Python environment validation failed"
                                                      : "Python environment discovery failed";
            macroError_ = !snapshot.startupError.empty() ? snapshot.startupError
                : snapshot.exitCode ? macroExitSummary_ + " (exit code " + std::to_string(*snapshot.exitCode) + ")."
                                    : macroExitSummary_ + " (process did not exit normally).";
            macroInstallOffered_ = process == MacroProcess::Install ||
                (snapshot.exitCode && *snapshot.exitCode == 10);
            macroCurrentOperation_ = "Setup needed";
            return;
        }
        if (process == MacroProcess::SaveEnvironment) {
            SavePythonEnvironment();
            macroCurrentOperation_ = "Idle";
            return;
        }
        if (process == MacroProcess::Discover) {
            pythonEnvironments_.clear();
            pythonCreators_.clear();
            std::istringstream lines(snapshot.stdoutText);
            std::string line;
            while (std::getline(lines, line)) {
                if (line.starts_with("E\t")) pythonEnvironments_.push_back(line.substr(2));
                else if (line.starts_with("P\t")) pythonCreators_.push_back(line.substr(2));
            }
            if (pythonCreatorPath_.empty() && !pythonCreators_.empty()) pythonCreatorPath_ = pythonCreators_.front();
            macroExitSummary_ = "Python environment discovery completed.";
            macroOutput_ = snapshot.stderrText;
            macroCurrentOperation_ = "Idle";
            return;
        }
        if (process == MacroProcess::Create) {
            macroInterpreterPath_ = (std::filesystem::absolute(pythonNewEnvironmentPath_) / "bin/python").string();
            macroExitSummary_ = "Environment created. Save the Python environment setting to use it.";
            macroCurrentOperation_ = "Idle";
            return;
        }
        if (process == MacroProcess::Package) {
            macroExitSummary_ = "Package installation completed.";
            macroCurrentOperation_ = "Idle";
            return;
        }
        if (process == MacroProcess::Install) {
            macroRunAfterCheck_ = false;
            StartMacroSetup(false);
        } else if (macroRunAfterCheck_) {
            macroRunAfterCheck_ = false;
            LaunchManagedMacro();
        } else {
            macroInstallOffered_ = false;
            macroError_.clear();
            macroExitSummary_ = "Python client is ready. Run the macro to continue.";
            macroCurrentOperation_ = "Idle";
        }
        return;
    }

    if (snapshot.state == automation::ManagedRunnerState::Starting) {
        macroActive_ = true;
        macroCurrentOperation_ = "Starting managed Python process";
    } else if (snapshot.state == automation::ManagedRunnerState::Running) {
        macroActive_ = true;
        macroCurrentOperation_ = "Running trusted macro";
    } else if (snapshot.state == automation::ManagedRunnerState::Stopping) {
        macroActive_ = true;
        macroCurrentOperation_ = "Stopping managed Python process";
    } else {
        macroActive_ = false;
    }

    macroOutput_ = snapshot.stdoutText;
    if (!snapshot.stderrText.empty()) {
        if (!macroOutput_.empty()) macroOutput_ += "\n";
        macroOutput_ += snapshot.stderrText;
    }
    if (!snapshot.startupError.empty()) {
        macroError_ = snapshot.startupError;
        macroExitSummary_ = "Startup or runner failure";
    } else if (snapshot.exitCode) {
        macroExitSummary_ = "Python process exited with code " + std::to_string(*snapshot.exitCode);
        macroError_.clear();
        if (*snapshot.exitCode != 0) {
            macroError_ = macroExitSummary_;
        }
    } else if (snapshot.state == automation::ManagedRunnerState::Failed) {
        macroExitSummary_ = "Managed Python runner failed";
    }

    if (snapshot.state == automation::ManagedRunnerState::Exited ||
        snapshot.state == automation::ManagedRunnerState::Failed) {
        macroCurrentOperation_ = "Macro finished";
        if (automationHost_ && automationHost_->Running()) automationHost_->Stop();
    }
}

void UIManager::SavePythonEnvironment() {
    try {
        if (macroInterpreterPath_.empty() || macroInterpreterPath_.find('\n') != std::string::npos ||
            !std::filesystem::path(macroInterpreterPath_).is_absolute()) {
            throw std::invalid_argument("Enter an absolute Python environment interpreter path.");
        }
        const auto path = pythonSettingsPath();
        std::filesystem::create_directories(path.parent_path());
        const auto pattern = path.string() + ".tmp.XXXXXX";
        std::vector<char> temporary(pattern.begin(), pattern.end());
        temporary.push_back('\0');
        const int fd = mkstemp(temporary.data());
        if (fd < 0) throw std::system_error(errno, std::generic_category(), "Create Python setting");
        const auto content = macroInterpreterPath_ + '\n';
        std::size_t written = 0;
        int error = 0;
        while (written < content.size()) {
            const auto count = write(fd, content.data() + written, content.size() - written);
            if (count < 0 && errno == EINTR) continue;
            if (count <= 0) {
                error = count < 0 ? errno : EIO;
                break;
            }
            written += static_cast<std::size_t>(count);
        }
        if (close(fd) != 0 && !error) error = errno;
        if (!error && rename(temporary.data(), path.c_str()) != 0) error = errno;
        if (error) {
            unlink(temporary.data());
            throw std::system_error(error, std::generic_category(), "Save Python setting");
        }
        pythonSettingsError_.clear();
        macroExitSummary_ = "Python environment setting saved.";
    } catch (const std::exception& error) {
        pythonSettingsError_ = error.what();
    }
}

void UIManager::StartEnvironmentAction(const std::string& action) {
    try {
        if (macroActive_) throw std::runtime_error("A Python process is already running.");
        const auto helper = ApplicationPythonDirectory() / "managed_setup.py";
        std::filesystem::path interpreter;
        std::string argument;
        if (action == "discover") {
            interpreter = findPythonBootstrap();
        } else if (action == "create") {
            if (pythonCreatorPath_.empty() || pythonNewEnvironmentPath_.empty())
                throw std::invalid_argument("Select a Python interpreter and enter a new environment path.");
            interpreter = pythonCreatorPath_;
            argument = pythonNewEnvironmentPath_;
        } else if (action == "inspect") {
            if (macroInterpreterPath_.empty())
                throw std::invalid_argument("Select a Python environment to save.");
            interpreter = macroInterpreterPath_;
        } else {
            if (macroInterpreterPath_.empty() || pythonPackage_.empty() || pythonPackage_.front() == '-')
                throw std::invalid_argument("Select an environment and enter a package requirement.");
            interpreter = macroInterpreterPath_;
            argument = pythonPackage_;
        }
        if (!interpreter.is_absolute() || !std::filesystem::is_regular_file(interpreter))
            throw std::invalid_argument("The selected Python interpreter is unavailable.");
        macroProcess_ = action == "discover" ? MacroProcess::Discover
            : action == "create" ? MacroProcess::Create
            : action == "inspect" ? MacroProcess::SaveEnvironment : MacroProcess::Package;
        std::vector<std::string> arguments{action};
        if (action != "discover" && action != "inspect") arguments.push_back(argument);
        managedRunner_ = std::make_unique<automation::ManagedRunner>(
            interpreter, helper, automation::ManagedRunner::defaultOutputLimit,
            automation::ManagedRunner::defaultOutputLimit, std::move(arguments));
        macroError_.clear();
        macroExitSummary_.clear();
        macroOutput_.clear();
        const auto snapshot = managedRunner_->StartWithoutCredentials();
        macroActive_ = true;
        macroCurrentOperation_ = action == "discover" ? "Finding Python environments"
            : action == "create" ? "Creating Python environment"
            : action == "inspect" ? "Validating Python environment" : "Installing Python package";
        if (snapshot.state == automation::ManagedRunnerState::Failed) PollManagedMacro();
    } catch (const std::exception& error) {
        macroError_ = error.what();
        macroExitSummary_ = "Python environment action failed.";
        macroActive_ = false;
    }
}

bool UIManager::RenderPathInput(const char* label, std::string& value, bool directory,
                                bool allowNewDirectory, int flags,
                                const char* extensionFilter, float trailingItemWidth) {
    // Reap sessions already closed by the end-of-frame hook, or by an earlier
    // popup closure in this frame, before another path input can use the picker.
    auto& popupStack = ImGui::GetCurrentContext()->OpenPopupStack;
    for (auto& entry : pathPickers_) {
        auto& state = entry.second;
        if (!state.active) continue;
        const bool stillOpen = std::any_of(popupStack.begin(), popupStack.end(),
            [&](const ImGuiPopupData& popup) { return popup.PopupId == state.popupId; });
        if (!state.lease->active || !stillOpen) {
            if (state.lease->pickerOpen) {
                ifd::FileDialog::Instance().Close();
                state.lease->pickerOpen = false;
            }
            state.lease->active = false;
            state = PathPickerState{};
        }
    }

    const auto id = ImGui::GetID(label);
    auto& state = pathPickers_[id];
    ImGui::PushID(label);
    ImGui::TextUnformatted(label);
    ImGui::SetNextItemWidth(std::max(
        80.0F, ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeightWithSpacing() -
                   trailingItemWidth - (trailingItemWidth > 0.0F
                                            ? ImGui::GetStyle().ItemSpacing.x
                                            : 0.0F)));
    bool changed = ImGui::InputText("##path", &value, flags);
    ImGui::SameLine();
    if (ImGui::Button("...")) {
        state = PathPickerState{};
        try {
            auto& picker = ifd::FileDialog::Instance();
            if (!picker.CreateTexture || !picker.DeleteTexture)
                throw std::runtime_error("File browser texture callbacks are not initialized.");
            std::filesystem::path initial = value.empty()
                ? std::filesystem::current_path() : std::filesystem::absolute(value);
            if (directory && allowNewDirectory && !std::filesystem::exists(initial))
                state.newDirectory = initial.filename().string();
            if (!std::filesystem::is_directory(initial)) initial = initial.parent_path();
            while (!initial.empty() && !std::filesystem::is_directory(initial)) {
                const auto parent = initial.parent_path();
                if (parent == initial) break;
                initial = parent;
            }
            state.folder = std::filesystem::canonical(
                initial.empty() ? std::filesystem::current_path() : initial);
            // ImFileDialog otherwise suppresses errors while listing a folder.
            (void)std::filesystem::directory_iterator(state.folder);
            state.key = "OswaldPathPicker_" +
                std::to_string(reinterpret_cast<std::uintptr_t>(this)) + "_" + std::to_string(id);
            state.popupId = ImGui::GetID("Select path");
            state.active = true;
            state.openPicker = true;
            state.lease = std::make_shared<PathPickerLease>();
            state.lease->popupId = state.popupId;
            ImGui::OpenPopup("Select path");

            // The input's parent may close or stop rendering entirely. The
            // lease does not reference UIManager, so it remains safe if the
            // manager is destroyed before ImGui ends the frame.
            struct HookData {
                std::shared_ptr<PathPickerLease> lease;
                ImGuiID frameHook = 0;
                ImGuiID shutdownHook = 0;
            };
            auto* hookData = new HookData{state.lease};
            ImGuiContextHook hook;
            hook.UserData = hookData;
            hook.Callback = [](ImGuiContext* context, ImGuiContextHook* currentHook) {
                auto* data = static_cast<HookData*>(currentHook->UserData);
                auto& lease = *data->lease;
                int popupIndex = -1;
                for (int i = 0; i < context->OpenPopupStack.Size; ++i) {
                    if (context->OpenPopupStack[i].PopupId == lease.popupId) {
                        popupIndex = i;
                        break;
                    }
                }
                const bool shutdown = currentHook->Type == ImGuiContextHookType_Shutdown;
                const bool submitted = popupIndex >= 0 &&
                    context->OpenPopupStack[popupIndex].Window &&
                    context->OpenPopupStack[popupIndex].Window->LastFrameActive == context->FrameCount;
                if (!lease.active || shutdown || !submitted) {
                    if (lease.pickerOpen) {
                        ifd::FileDialog::Instance().Close();
                        lease.pickerOpen = false;
                    }
                    if (!shutdown && lease.active && popupIndex >= 0)
                        ImGui::ClosePopupToLevel(popupIndex, true);
                    lease.active = false;
                    ImGui::RemoveContextHook(context, data->frameHook);
                    ImGui::RemoveContextHook(context, data->shutdownHook);
                    delete data;
                }
            };
            hook.Type = ImGuiContextHookType_EndFramePost;
            hookData->frameHook = ImGui::AddContextHook(ImGui::GetCurrentContext(), &hook);
            hook.Type = ImGuiContextHookType_Shutdown;
            hookData->shutdownHook = ImGui::AddContextHook(ImGui::GetCurrentContext(), &hook);
        } catch (const std::exception& error) {
            state.error = error.what();
        }
    }
    if (!state.active && !state.error.empty()) ImGui::TextWrapped("%s", state.error.c_str());
    if (state.active && ImGui::BeginPopupModal("Select path", nullptr,
                                               ImGuiWindowFlags_AlwaysAutoResize)) {
        auto& picker = ifd::FileDialog::Instance();
        const std::string pickerTitle = "Choose path###" + state.key;
        bool close = false;
        bool accept = false;

        ImGui::TextWrapped("Folder: %s", state.folder.string().c_str());
        if (directory && allowNewDirectory)
            ImGui::InputText("New folder name (optional)", &state.newDirectory);
        if (!state.error.empty()) ImGui::TextWrapped("%s", state.error.c_str());
        if (ImGui::Button("Browse...")) state.openPicker = true;
        if (directory && allowNewDirectory) {
            ImGui::SameLine();
            if (ImGui::Button("Select folder")) accept = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) close = true;

        if (state.openPicker) {
            state.openPicker = false;
            bool opening = true;
            try {
                // Use the all-files filter: upstream filtering is case-sensitive;
                // validation below preserves our case-insensitive extension rule.
                const bool started = picker.Open(state.key, "Choose path",
                                                 directory ? "" : "Files,.*", false,
                                                 state.folder.string());
                opening = false;
                if (!started) throw std::runtime_error("Another file browser is already open.");
                state.pickerOpen = true;
                state.lease->pickerOpen = true;
                state.error.clear();
            } catch (const std::exception& error) {
                // Open reserves the key before it reads the starting directory.
                if (opening) picker.Close();
                state.error = error.what();
            }
        }

        // IsDone both renders and polls the dialog, so it must run under the
        // same parent popup and ID stack as its first call on every frame.
        if (state.pickerOpen && picker.IsDone(state.key)) {
            const bool hasResult = picker.HasResult();
            std::filesystem::path selected;
            if (hasResult) selected = picker.GetResult().lexically_normal();
            picker.Close();
            state.pickerOpen = false;
            state.lease->pickerOpen = false;
            // Close() only resets ImFileDialog; the ImGui popup is separate.
            if (ImGui::IsPopupOpen(pickerTitle.c_str()))
                ImGui::ClosePopupToLevel(ImGui::GetCurrentContext()->BeginPopupStack.Size, true);
            if (!hasResult) {
                close = true;
            } else {
                try {
                    if (directory) {
                        if (!std::filesystem::is_directory(selected))
                            throw std::runtime_error("Select a folder.");
                        if (selected.filename().empty() && selected != selected.root_path())
                            selected = selected.parent_path();
                        state.folder = selected;
                        if (!allowNewDirectory) accept = true;
                    } else {
                        if (!std::filesystem::is_regular_file(selected))
                            throw std::runtime_error("Select a file.");
                        if (extensionFilter && !hasFileExtension(selected, extensionFilter))
                            throw std::runtime_error(std::string("Select a ") + extensionFilter + " file.");
                        value = selected.string();
                        changed = true;
                        close = true;
                    }
                    state.error.clear();
                } catch (const std::exception& error) {
                    state.error = error.what();
                }
            }
        }
        if (accept) {
            try {
                auto selected = state.folder;
                if (!std::filesystem::is_directory(selected))
                    throw std::runtime_error("Select a folder.");
                if (allowNewDirectory && !state.newDirectory.empty()) {
                    const std::filesystem::path name(state.newDirectory);
                    if (name.has_parent_path() || name == "." || name == "..")
                        throw std::invalid_argument("Enter a folder name without a path.");
                    selected /= name;
                }
                value = selected.string();
                changed = true;
                close = true;
            } catch (const std::exception& error) {
                state.error = error.what();
            }
        }
        if (close) {
            if (state.pickerOpen) {
                picker.Close();
                state.lease->pickerOpen = false;
                if (ImGui::IsPopupOpen(pickerTitle.c_str()))
                    ImGui::ClosePopupToLevel(ImGui::GetCurrentContext()->BeginPopupStack.Size, true);
            }
            state.lease->active = false;
            state = PathPickerState{};
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopID();
    return changed;
}

void UIManager::RenderPythonEnvironmentSettings() {
    if (!pythonDiscoveryAttempted_ && !macroActive_) {
        pythonDiscoveryAttempted_ = true;
        StartEnvironmentAction("discover");
    }
    ImGui::BeginDisabled(macroActive_);
    if (ImGui::Button("Find Python environments")) StartEnvironmentAction("discover");
    const std::string previousInterpreter = macroInterpreterPath_;
    if (ImGui::BeginCombo("Writable environments", macroInterpreterPath_.empty()
                          ? "Select an environment" : macroInterpreterPath_.c_str())) {
        for (const auto& interpreter : pythonEnvironments_) {
            if (ImGui::Selectable(interpreter.c_str(), interpreter == macroInterpreterPath_))
                macroInterpreterPath_ = interpreter;
        }
        ImGui::EndCombo();
    }
    RenderPathInput("Environment Python path", macroInterpreterPath_, false, false, 0,
                    nullptr, ImGui::CalcTextSize("Save Python setting").x +
                                 ImGui::GetStyle().FramePadding.x * 2.0F);
    ImGui::SameLine();
    if (ImGui::Button("Save Python setting")) StartEnvironmentAction("inspect");
    if (previousInterpreter != macroInterpreterPath_) {
        macroInstallOffered_ = false;
        macroInstallCommand_.clear();
        macroError_.clear();
        macroExitSummary_.clear();
        macroOutput_.clear();
    }
    if (!pythonSettingsError_.empty()) ImGui::TextWrapped("%s", pythonSettingsError_.c_str());
    if (ImGui::BeginCombo("Python for new environment", pythonCreatorPath_.empty()
                          ? "Find interpreters first" : pythonCreatorPath_.c_str())) {
        for (const auto& interpreter : pythonCreators_) {
            if (ImGui::Selectable(interpreter.c_str(), interpreter == pythonCreatorPath_))
                pythonCreatorPath_ = interpreter;
        }
        ImGui::EndCombo();
    }
    RenderPathInput("New environment path", pythonNewEnvironmentPath_, true, true);
    if (ImGui::Button("Create environment")) StartEnvironmentAction("create");
    ImGui::InputText("Package requirement", &pythonPackage_);
    if (ImGui::Button("Install package")) StartEnvironmentAction("package");
    ImGui::EndDisabled();
}

void UIManager::StartManagedMacro() {
    macroError_.clear();
    macroOutput_.clear();
    macroExitSummary_.clear();
    macroCurrentOperation_.clear();

    if (!automationHost_) {
        macroError_ = "The automation host is not available.";
        return;
    }
    if (macroActive_) {
        macroError_ = "A managed macro is already running.";
        return;
    }
    if (automationEditActive_ || editFuture_.valid() || gpuFuture_.valid() ||
        filterFuture_.valid() || selectionFuture_.valid() || stampFuture_.valid() ||
        stroke_.has_value() || selectionStroke_.has_value()) {
        macroError_ = "Finish or discard the current document operation before running a macro.";
        return;
    }

    try {
        if (macroScriptPath_.empty()) {
            throw std::invalid_argument("Select a trusted Python macro file.");
        }

        if (macroInterpreterPath_.empty()) {
            throw std::invalid_argument("Select an explicit Python interpreter executable.");
        }
        std::filesystem::path interpreter = std::filesystem::absolute(macroInterpreterPath_);
        std::filesystem::path script = std::filesystem::absolute(macroScriptPath_);
        if (!std::filesystem::is_regular_file(interpreter)) {
            throw std::invalid_argument("Select an explicit Python interpreter executable.");
        }
        if (!std::filesystem::is_regular_file(script)) {
            throw std::invalid_argument("The macro script must be a regular file.");
        }

        macroRunAfterCheck_ = true;
        StartMacroSetup(false);
    } catch (const std::exception& error) {
        macroError_ = std::string("Could not start macro: ") + error.what();
        macroExitSummary_ = "Startup failure";
        macroActive_ = false;
    }
}

void UIManager::StartMacroSetup(bool install) {
    try {
        const auto interpreter = std::filesystem::absolute(macroInterpreterPath_);
        const auto script = std::filesystem::absolute(macroScriptPath_);
        const auto package = ApplicationPythonDirectory();
        const auto helper = package / "managed_setup.py";
        if (!std::filesystem::is_regular_file(interpreter)) {
            throw std::invalid_argument("Select an explicit Python interpreter executable.");
        }
        if (!std::filesystem::is_regular_file(helper) ||
            !std::filesystem::is_regular_file(package / "pyproject.toml")) {
            throw std::runtime_error("The bundled Python client or setup helper is missing.");
        }
        macroInstallCommand_ = shellQuote(interpreter.string()) + " " + shellQuote(helper.string()) +
                               " install " + shellQuote(package.string());
        macroError_.clear();
        macroOutput_.clear();
        macroExitSummary_.clear();
        macroInstallOffered_ = false;
        macroProcess_ = install ? MacroProcess::Install : MacroProcess::Check;
        managedRunner_ = std::make_unique<automation::ManagedRunner>(
            interpreter, helper, automation::ManagedRunner::defaultOutputLimit,
            automation::ManagedRunner::defaultOutputLimit,
            std::vector<std::string>{install ? "install" : "check",
                                     install ? package.string() : script.string()});
        const auto snapshot = managedRunner_->StartWithoutCredentials();
        macroActive_ = true;
        macroCurrentOperation_ = install ? "Installing Python client" : "Checking Python client";
        if (snapshot.state == automation::ManagedRunnerState::Failed) PollManagedMacro();
    } catch (const std::exception& error) {
        macroActive_ = false;
        macroInstallOffered_ = install;
        macroError_ = std::string("Could not start Python setup: ") + error.what();
        macroExitSummary_ = "Setup failure";
    }
}

void UIManager::LaunchManagedMacro() {
    try {
        if (!automationHost_ || automationEditActive_ || editFuture_.valid() || gpuFuture_.valid() ||
            filterFuture_.valid() || selectionFuture_.valid() || stampFuture_.valid() ||
            stroke_.has_value() || selectionStroke_.has_value()) {
            throw std::runtime_error("The automation host is unavailable or a document operation is active.");
        }
        const auto interpreter = std::filesystem::absolute(macroInterpreterPath_);
        const auto script = std::filesystem::absolute(macroScriptPath_);
        if (!std::filesystem::is_regular_file(interpreter) || !std::filesystem::is_regular_file(script)) {
            throw std::runtime_error("The selected interpreter or macro script is no longer available.");
        }
        automation::CredentialPipe pipe = automationHost_->Start(
            "oswald-managed-macro", automation::Permission::Writer);
        macroProcess_ = MacroProcess::Macro;
        managedRunner_ = std::make_unique<automation::ManagedRunner>(interpreter, script);
        const auto snapshot = managedRunner_->Start(std::move(pipe));
        if (snapshot.state == automation::ManagedRunnerState::Failed) {
            if (automationHost_->Running()) automationHost_->Stop();
            macroError_ = snapshot.startupError.empty()
                ? "Could not start the managed Python process." : snapshot.startupError;
            macroExitSummary_ = "Startup failure";
            managedRunner_.reset();
            macroActive_ = false;
            return;
        }
        macroActive_ = true;
        macroCurrentOperation_ = "Starting managed Python process";
    } catch (const std::exception& error) {
        if (automationHost_ && automationHost_->Running()) automationHost_->Stop();
        macroError_ = std::string("Could not start macro: ") + error.what();
        macroExitSummary_ = "Startup failure";
        macroActive_ = false;
    }
}

void UIManager::StopManagedMacro() {
    if (macroProcess_ == MacroProcess::Macro && automationHost_ && automationHost_->Running()) automationHost_->Stop();
    if (managedRunner_) managedRunner_->Stop();
    managedRunner_.reset();
    macroActive_ = false;
    macroRunAfterCheck_ = false;
    macroCurrentOperation_ = "Macro stopped";
    if (macroExitSummary_.empty()) macroExitSummary_ = "Stopped by user";
}

bool UIManager::LoadMacroEditorFile(const std::filesystem::path& path) {
    try {
        std::ifstream input(path, std::ios::binary);
        if (!input) throw std::runtime_error("Cannot open script: " + path.string());
        std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        if (input.bad()) throw std::runtime_error("Cannot read script: " + path.string());
        if (text.find('\0') != std::string::npos) throw std::runtime_error("The script contains a NUL byte.");
        const bool crlf = text.find("\r\n") != std::string::npos;
        std::string normalized;
        normalized.reserve(text.size());
        for (std::size_t i = 0; i < text.size(); ++i) {
            if (text[i] == '\r') {
                if (i + 1 >= text.size() || text[i + 1] != '\n')
                    throw std::runtime_error("The script contains unsupported carriage returns.");
                continue;
            }
            if (text[i] == '\n' && crlf && (i == 0 || text[i - 1] != '\r'))
                throw std::runtime_error("The script has mixed line endings.");
            normalized += text[i];
        }
        macroEditor_->SetText(normalized);
        macroEditorSavedText_ = normalized;
        macroEditorCrLf_ = crlf;
        macroEditorPath_ = std::filesystem::absolute(path).string();
        macroEditorDiskPath_ = macroEditorPath_;
        macroEditorDiskText_ = text;
        macroScriptPath_ = macroEditorPath_;
        macroEditorError_.clear();
        return true;
    } catch (const std::exception& error) {
        macroEditorError_ = error.what();
        return false;
    }
}

bool UIManager::SaveMacroEditor(bool force, bool replace) {
    if (!macroEditor_) return true;
    const auto text = editorText(*macroEditor_);
    if (!force && text == macroEditorSavedText_) return true;
    if (macroEditorPath_.empty()) {
        macroEditorSaveAs_ = true;
        macroEditorPathDialog_ = true;
        macroEditorDialogPath_.clear();
        return false;
    }
    try {
        const auto path = std::filesystem::absolute(macroEditorPath_);
        if (std::filesystem::is_symlink(path))
            throw std::runtime_error("Cannot save through a symbolic link; use Save As.");
        if (std::filesystem::exists(path)) {
            if (path.string() != macroEditorDiskPath_ && !replace)
                throw std::runtime_error("The destination already exists. Open it first or choose another name.");
            if (path.string() == macroEditorDiskPath_) {
                std::ifstream current(path, std::ios::binary);
                if (!current) throw std::runtime_error("Cannot read the script before saving.");
                const std::string disk((std::istreambuf_iterator<char>(current)), std::istreambuf_iterator<char>());
                if (current.bad()) throw std::runtime_error("Cannot read the script before saving.");
                if (disk != macroEditorDiskText_)
                    throw std::runtime_error("The script changed on disk. Use Save As to preserve your edits.");
            }
        } else if (path.string() == macroEditorDiskPath_) {
            throw std::runtime_error("The script was removed from disk. Use Save As to preserve your edits.");
        }
        const auto pattern = (path.parent_path() / (path.filename().string() + ".tmp.XXXXXX")).string();
        std::vector<char> temporary(pattern.begin(), pattern.end());
        temporary.push_back('\0');
        const int fd = mkstemp(temporary.data());
        if (fd < 0) throw std::system_error(errno, std::generic_category(), "Create script file");
        int error = 0;
        struct stat info{};
        if (stat(path.c_str(), &info) == 0 && fchmod(fd, info.st_mode & 0777) != 0) error = errno;
        std::string output;
        if (macroEditorCrLf_) {
            output.reserve(text.size());
            for (const char ch : text) {
                if (ch == '\n') output += '\r';
                output += ch;
            }
        } else output = text;
        std::size_t written = 0;
        while (!error && written < output.size()) {
            const auto count = write(fd, output.data() + written, output.size() - written);
            if (count < 0 && errno == EINTR) continue;
            if (count <= 0) { error = count < 0 ? errno : EIO; break; }
            written += static_cast<std::size_t>(count);
        }
        if (close(fd) != 0 && !error) error = errno;
        if (!error && rename(temporary.data(), path.c_str()) != 0) error = errno;
        if (error) {
            unlink(temporary.data());
            throw std::system_error(error, std::generic_category(), "Save script");
        }
        macroEditorSavedText_ = text;
        macroEditorDiskText_ = output;
        macroScriptPath_ = path.string();
        macroEditorPath_ = macroScriptPath_;
        macroEditorDiskPath_ = macroEditorPath_;
        macroEditorError_.clear();
        return true;
    } catch (const std::exception& error) {
        macroEditorError_ = error.what();
        return false;
    }
}

void UIManager::OpenMacroEditor() {
    if (macroEditorOpen_) return;
    macroEditor_ = std::make_unique<TextEditor>();
    macroEditor_->SetLanguageDefinition(pythonLanguage());
    macroEditor_->SetShowWhitespaces(false);
    macroEditor_->SetPalette(pythonEditorPalette(pythonColorScheme_));
    macroEditorPath_.clear();
    macroEditorSavedText_.clear();
    macroEditorDiskPath_.clear();
    macroEditorDiskText_.clear();
    macroEditorCrLf_ = false;
    macroEditorError_.clear();
    macroEditorOpen_ = true;
    if (!macroScriptPath_.empty() && !LoadMacroEditorFile(macroScriptPath_)) return;
}

bool UIManager::CloseMacroEditor() {
    if (!macroEditorOpen_) return true;
    if (!SaveMacroEditor()) {
        if (macroEditorPathDialog_) macroEditorCloseAfterSave_ = true;
        return false;
    }
    macroEditorOpen_ = false;
    return true;
}

void UIManager::RunMacroEditor() {
    if (SaveMacroEditor() && !macroEditorPath_.empty()) StartManagedMacro();
    else if (macroEditorPathDialog_) macroEditorRunAfterSave_ = true;
    else if (macroEditorPath_.empty()) {
        macroEditorSaveAs_ = true;
        macroEditorPathDialog_ = true;
        macroEditorRunAfterSave_ = true;
    }
}

void UIManager::RenderMacroEditor() {
    if (!macroEditorOpen_) return;
    ImGui::SetNextWindowSize(ImVec2(900, 600), ImGuiCond_FirstUseEver);
    bool open = true;
    if (ImGui::Begin("Python Script Editor", &open, ImGuiWindowFlags_MenuBar)) {
        if (ImGui::BeginMenuBar()) {
            if (ImGui::BeginMenu("File")) {
                if (ImGui::MenuItem("Open...")) {
                    macroEditorOpenAfterSave_ = true;
                    if (SaveMacroEditor()) {
                        macroEditorOpenAfterSave_ = false;
                        macroEditorSaveAs_ = false;
                        macroEditorDialogPath_ = macroEditorPath_;
                        macroEditorPathDialog_ = true;
                    } else if (!macroEditorPathDialog_) macroEditorOpenAfterSave_ = false;
                }
                if (ImGui::MenuItem("Save")) SaveMacroEditor();
                if (ImGui::MenuItem("Save As...")) {
                    macroEditorSaveAs_ = true;
                    macroEditorDialogPath_ = macroEditorPath_;
                    macroEditorPathDialog_ = true;
                }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Edit")) {
                if (ImGui::MenuItem("Undo", "Ctrl+Z", false, macroEditor_->CanUndo())) macroEditor_->Undo();
                if (ImGui::MenuItem("Redo", "Ctrl+Y", false, macroEditor_->CanRedo())) macroEditor_->Redo();
                ImGui::Separator();
                if (ImGui::MenuItem("Cut", "Ctrl+X")) macroEditor_->Cut();
                if (ImGui::MenuItem("Copy", "Ctrl+C")) macroEditor_->Copy();
                if (ImGui::MenuItem("Paste", "Ctrl+V")) macroEditor_->Paste();
                if (ImGui::MenuItem("Select All", "Ctrl+A")) macroEditor_->SelectAll();
                ImGui::EndMenu();
            }
            if (ImGui::MenuItem("Run", nullptr, false, !macroActive_)) {
                RunMacroEditor();
            }
            ImGui::EndMenuBar();
        }
        ImGui::TextWrapped("%s%s", macroEditorPath_.empty() ? "Untitled" : macroEditorPath_.c_str(),
                           editorText(*macroEditor_) != macroEditorSavedText_ ? " *" : "");
        if (!macroEditorError_.empty()) ImGui::TextWrapped("%s", macroEditorError_.c_str());
        if (!macroError_.empty()) ImGui::TextWrapped("%s", macroError_.c_str());
        if (!macroCurrentOperation_.empty()) ImGui::TextWrapped("%s", macroCurrentOperation_.c_str());
        if (!macroOutput_.empty()) {
            ImGui::BeginChild("Python output", ImVec2(0, 100), true);
            ImGui::TextUnformatted(macroOutput_.c_str());
            ImGui::EndChild();
        }
        if (macroActive_ && ImGui::Button("Stop")) StopManagedMacro();
        auto& fonts = ImGui::GetIO().Fonts->Fonts;
        const auto fontIndex = std::min(pythonFontIndex_, static_cast<int>(fonts.Size) - 1);
        ImFont* font = fonts.Size > 0 ? fonts[fontIndex] : nullptr;
        if (font) {
            ImGui::PushFont(font);
            ImGui::SetWindowFontScale(static_cast<float>(pythonFontSize_) / font->FontSize);
        }
        macroEditor_->Render("Python code");
        if (font) {
            ImGui::SetWindowFontScale(1.0F);
            ImGui::PopFont();
        }
    }
    if (!open) CloseMacroEditor();
    if (macroEditorPathDialog_) {
        ImGui::OpenPopup("Script file");
        macroEditorPathDialog_ = false;
    }
    if (ImGui::BeginPopupModal("Script file")) {
        RenderPathInput(macroEditorSaveAs_ ? "Save path" : "Open path",
                        macroEditorDialogPath_, false, false, 0,
                        macroEditorSaveAs_ ? nullptr : ".py");
        bool saveRequested = false;
        bool replace = false;
        if (ImGui::Button(macroEditorSaveAs_ ? "Save" : "Open")) {
            if (macroEditorDialogPath_.empty()) {
                macroEditorError_ = "Select a script file.";
            } else if (macroEditorSaveAs_) {
                std::error_code error;
                const auto path = std::filesystem::absolute(macroEditorDialogPath_, error);
                if (error) macroEditorError_ = error.message();
                else if (std::filesystem::exists(path, error) && path.string() != macroEditorDiskPath_) {
                    ImGui::OpenPopup("Replace existing script?");
                } else if (error) {
                    macroEditorError_ = error.message();
                } else {
                    saveRequested = true;
                }
            } else if (!macroEditorSaveAs_ &&
                       !hasFileExtension(macroEditorDialogPath_, ".py")) {
                macroEditorError_ = "Select a .py file.";
            } else if (LoadMacroEditorFile(macroEditorDialogPath_)) {
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            macroEditorCloseAfterSave_ = macroEditorRunAfterSave_ = macroEditorOpenAfterSave_ = false;
            ImGui::CloseCurrentPopup();
        }
        if (!macroEditorError_.empty()) ImGui::TextWrapped("%s", macroEditorError_.c_str());
        if (ImGui::BeginPopupModal("Replace existing script?")) {
            ImGui::TextWrapped("Replace %s?", macroEditorDialogPath_.c_str());
            if (ImGui::Button("Replace")) {
                saveRequested = true;
                replace = true;
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        if (saveRequested) {
            const auto oldPath = macroEditorPath_;
            macroEditorPath_ = macroEditorDialogPath_;
            if (SaveMacroEditor(true, replace)) {
                ImGui::CloseCurrentPopup();
                if (macroEditorCloseAfterSave_) { macroEditorOpen_ = false; macroEditorCloseAfterSave_ = false; }
                if (macroEditorRunAfterSave_) { macroEditorRunAfterSave_ = false; StartManagedMacro(); }
                if (macroEditorOpenAfterSave_) {
                    macroEditorOpenAfterSave_ = false;
                    macroEditorSaveAs_ = false;
                    macroEditorDialogPath_ = macroEditorPath_;
                    macroEditorPathDialog_ = true;
                }
            } else {
                macroEditorPath_ = oldPath;
            }
        }
        ImGui::EndPopup();
    }
    ImGui::End();
}

void UIManager::RenderMacroDialog() {
    if (!macroDialogOpen_) return;
    ImGui::SetNextWindowSize(ImVec2(620.0F, 420.0F), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Managed Python Macro", &macroDialogOpen_)) {
        ImGui::End();
        return;
    }

    ImGui::TextUnformatted("Trusted script execution. The application never runs a script automatically when opening a project.");
    ImGui::Separator();
    if (ImGui::Button("Python environment...")) {
        settingsOpen_ = true;
        settingsSelectPythonTab_ = true;
        errorMessage_.clear();
    }
    ImGui::BeginDisabled(macroActive_);
    ImGui::BeginDisabled(macroEditorOpen_);
    const bool scriptChanged = RenderPathInput("Macro script", macroScriptPath_, false,
                                               false, 0, ".py",
                                               ImGui::CalcTextSize("Edit").x +
                                                   ImGui::GetStyle().FramePadding.x * 2.0F);
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Edit")) OpenMacroEditor();
    if (scriptChanged) {
        macroInstallOffered_ = false;
        macroInstallCommand_.clear();
        macroError_.clear();
        macroExitSummary_.clear();
        macroOutput_.clear();
    }
    ImGui::EndDisabled();

    ImGui::BeginDisabled(macroActive_);
    if (ImGui::Button("Run macro")) {
        if (macroEditorOpen_) RunMacroEditor();
        else StartManagedMacro();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!macroActive_);
    if (ImGui::Button("Stop")) StopManagedMacro();
    ImGui::EndDisabled();

    if (macroInstallOffered_ && !macroActive_) {
        ImGui::TextWrapped("Install the bundled Oswald client in the selected Python environment, or copy the command into a terminal.");
        if (ImGui::Button("Install Oswald client")) StartMacroSetup(true);
        ImGui::SameLine();
        if (ImGui::Button("Copy install command")) ImGui::SetClipboardText(macroInstallCommand_.c_str());
        ImGui::TextWrapped("%s", macroInstallCommand_.c_str());
    }

    ImGui::Separator();
    ImGui::TextUnformatted("Current operation:");
    ImGui::SameLine();
    ImGui::TextWrapped("%s", macroCurrentOperation_.empty() ? "Idle" : macroCurrentOperation_.c_str());
    if (macroActive_) {
        ImGui::ProgressBar(-1.0F, ImVec2(-1.0F, 0.0F), "running");
    }
    if (!macroExitSummary_.empty()) ImGui::TextWrapped("%s", macroExitSummary_.c_str());
    if (!macroError_.empty()) {
        ImGui::TextColored(ImVec4(1.0F, 0.35F, 0.35F, 1.0F), "Error:");
        ImGui::TextWrapped("%s", macroError_.c_str());
    }
    if (!macroOutput_.empty()) {
        ImGui::SeparatorText("Captured stdout/stderr");
        ImGui::BeginChild("MacroOutput", ImVec2(0.0F, 160.0F), true);
        ImGui::TextUnformatted(macroOutput_.c_str());
        ImGui::EndChild();
    }
    if (macroActive_ && macroProcess_ != MacroProcess::Macro &&
        ImGui::Button("Stop Python setup")) StopManagedMacro();
    ImGui::End();
}

bool UIManager::TryBeginAutomationEdit() {
    if (std::this_thread::get_id() != uiThread_) {
        throw std::logic_error("Automation UI gate must be acquired on the UI thread.");
    }
    const auto* context = ImGui::GetCurrentContext();
    if (!context || context->WithinFrameScope) {
        throw std::logic_error("Automation UI gate must be acquired between ImGui frames.");
    }
    if (automationEditActive_ || editFuture_.valid() || gpuFuture_.valid() || filterFuture_.valid() || selectionFuture_.valid() || stampFuture_.valid() ||
        gridFuture_.valid() || stroke_ || selectionStroke_ ||
        pasteActive_ || !polygonPoints_.empty() || nameEditLayer_ || glacialPreviewBefore_ ||
        context->ActiveId != 0 || !context->OpenPopupStack.empty() ||
        projectDialogOpen_ || planetDialog_.IsOpen() || projectErrorOpen_ || rasterOpen_ ||
        settingsOpen_ || layerDialogOpen_ || deleteLayerDialogOpen_ || layerPropertiesOpen_ ||
        valueSelectionOpen_ || fillFilterOpen_ || valueMappingOpen_ || inciseFlowOpen_ || precipitonOpen_ ||
        saveExtentOpen_ || manageExtentsOpen_ || deleteExtentOpen_ ||
        thermalWeatheringOpen_ || glacialErosionOpen_ || cratonicGroovingOpen_ ||
        cratonicScourOpen_ || absoluteMagnitudeNoiseOpen_ || optimiseGridOpen_ ||
        legendErrorOpen_ || meshErrorOpen_ || fillBasinsErrorOpen_ || gridProgressOpen_) {
        return false;
    }
    automationEditActive_ = true;
    return true;
}

void UIManager::EndAutomationEdit() {
    if (std::this_thread::get_id() != uiThread_) {
        throw std::logic_error("Automation UI gate must be released on the UI thread.");
    }
    const auto* context = ImGui::GetCurrentContext();
    if (!context || context->WithinFrameScope) {
        throw std::logic_error("Automation UI gate must be released between ImGui frames.");
    }
    if (!automationEditActive_) throw std::logic_error("Automation UI gate is not active.");
    automationEditActive_ = false;
}

bool UIManager::Render(SphericalGrid& grid, GlobeRenderer& renderer,
                       const glm::mat4& modelMatrix, float zoom) {
    if (applicationAboutOpen_) {
        RenderSplashBackground();
        RenderAboutPanel();
        return false;
    }
    if (splashOpen_ && splashOptionsVisible_) {
        RenderSplashPanel();
        if (startupChoice_ == StartupChoice::Waiting) return false;
        const auto choice = startupChoice_;
        startupChoice_ = StartupChoice::Waiting;
        if (choice == StartupChoice::CloseOswald) return true;
        StartStartupAction(choice, grid, renderer);
        return false;
    }
    PollManagedMacro();
    RenderAutomationDataValue();
    renderer.SetEquirectangular(camera_ != nullptr &&
                                camera_->GetProjection() == ViewProjection::Equirectangular);
    PollEditJob(grid, renderer);
    if (editTextureFuture_.valid() || editBufferTextureDirty_) UpdateEditBufferTexture();
    if (editFuture_.valid()) {
        ImGui::Begin("Preparing clipboard / paste", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
        ImGui::Text("%s: %s", editJobName_.c_str(), editDiscard_ ? "discarding when finished" : "working");
        ImGui::TextUnformatted("Editing is paused. Navigation remains available.");
        if (!editDiscard_ && (ImGui::Button("Discard clipboard / paste") ||
                             ImGui::IsKeyPressed(ImGuiKey_Escape))) {
            editDiscard_ = true;
            EndPaste(true, false);
        }
        ImGui::End();
        RenderHoverReadout(grid, modelMatrix, zoom);
        return false;
    }
    PollStampLoad();
    if (stampTextureFuture_.valid()) UpdateStampTexture();
    PollStamp(grid, renderer);
    if (stampFuture_.valid()) {
        ImGui::BeginDisabled();
        RenderStampPanel(grid);
        ImGui::EndDisabled();
        ProcessStampInput(grid, renderer, modelMatrix, zoom);
        RenderHoverReadout(grid, modelMatrix, zoom);
        ImGui::Begin("Applying raster stamp", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
        ImGui::TextUnformatted(stampDiscard_ ? "Discarding when calculation finishes..." :
                                             "Preparing raster stamp. Navigation remains available.");
        if (!stampDiscard_ && ImGui::Button("Discard raster stamp")) stampDiscard_ = true;
        ImGui::End();
        return false;
    }
    PollGpuOperation(grid, renderer);
    if (gpuFuture_.valid()) {
        RenderGpuProgress();
        RenderHoverReadout(grid, modelMatrix, zoom);
        return false;
    }
    if (selectionFuture_.valid()) {
        RenderSelectionPanel();
        ProcessSelectionInput(grid, renderer, modelMatrix, zoom);
        RenderHoverReadout(grid, modelMatrix, zoom);
        if (selectionFuture_.valid() && selectionFinishing_) {
            ImGui::Begin("Finishing selection stroke", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
            ImGui::TextUnformatted(selectionDiscard_ ? "Discarding when calculation finishes..." :
                                                    "Finishing accepted selection dabs...");
            if (!selectionError_.empty()) ImGui::TextWrapped("%s", selectionError_.c_str());
            if (!selectionDiscard_ && ImGui::Button("Discard selection stroke")) FinishSelectionStroke(true);
            ImGui::End();
        }
        return false;
    }
    if (brushFuture_.valid()) {
        RenderBrushPanel(grid, renderer);
        RenderLayerPanel(grid, renderer);
        ProcessBrushInput(grid, renderer, modelMatrix, zoom);
        RenderHoverReadout(grid, modelMatrix, zoom);
        if (brushFuture_.valid() && brushFinishing_) {
            ImGui::Begin("Finishing brush stroke", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
            ImGui::TextUnformatted(brushDiscard_ ? "Discarding when calculation finishes..." :
                                                "Finishing accepted dabs...");
            if (!brushBacklogError_.empty()) ImGui::TextWrapped("%s", brushBacklogError_.c_str());
            if (!brushDiscard_ && ImGui::Button("Discard stroke")) FinishBrushStroke(true);
            ImGui::End();
        }
        return false;
    }
    PollFilter(grid, renderer);
    if (filterFuture_.valid()) {
        if (filterPreview_) RenderGlacialErosionDialog(grid, renderer);
        else RenderFilterProgress();
        return false;
    }
    if (valueMappingOpen_) {
        RenderValueMappingDialog(grid, renderer);
        RenderHoverReadout(grid, modelMatrix, zoom);
        return false;
    }
    renderer.SetWireframeEnabled(viewportWireframe_);
    renderer.SetGraticuleEnabled(viewportGraticule_);
    renderer.SetHillShadingEnabled(viewportHillShading_);
    renderer.SetHillShadingParameters(hillSunDirectionDegrees_,
                                      hillSunElevationDegrees_, hillShadingIntensity_);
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
    const bool projectBusy = automationEditActive_ || macroActive_ || stroke_.has_value() ||
                             selectionStroke_.has_value() || pasteActive_;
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
    if (!automationEditActive_ && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId) &&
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
        bool hillShading = viewportHillShading_;
        if (ImGui::Checkbox("Hill shading", &hillShading)) {
            viewportHillShading_ = hillShading;
            renderer.SetHillShadingEnabled(viewportHillShading_);
        }
        bool nearestVertexColors = viewportNearestVertexColors_;
        if (ImGui::Checkbox("Nearest vertex colours", &nearestVertexColors)) {
            viewportNearestVertexColors_ = nearestVertexColors;
            renderer.SetNearestVertexColors(viewportNearestVertexColors_);
        }

        ImGui::End();
    }

    ProcessGraticuleLabels(modelMatrix, zoom);
    ProcessDistanceMeasure(grid, modelMatrix, zoom);
    RenderHoverReadout(grid, modelMatrix, zoom);

    if (ImGui::BeginMainMenuBar()) {
        if (ImGui::BeginMenu("File", !automationEditActive_)) {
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
        if (ImGui::BeginMenu("Automation", !automationEditActive_ && !macroActive_)) {
            if (ImGui::MenuItem("Managed Python Macro...")) {
                macroDialogOpen_ = true;
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Help")) {
            if (ImGui::MenuItem("About ...")) {
                applicationAboutOpen_ = true;
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Edit", !automationEditActive_)) {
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
        if (ImGui::BeginMenu("Select", !automationEditActive_)) {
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
                valueSelectionError_.clear();
                valueSelectionOpen_ = true;
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Clear Selection")) {
                if (computeBackendPreference_ == ComputeBackendPreference::Gpu) {
                    StartGpuSelection(grid, SelectionComputeOperation::Clear);
                } else {
                    OperationsService operations(grid, renderer, undoStack_);
                    operations.ClearSelection();
                }
            }
            if (ImGui::MenuItem("Invert Selection")) {
                if (computeBackendPreference_ == ComputeBackendPreference::Gpu) {
                    StartGpuSelection(grid, SelectionComputeOperation::Invert);
                } else {
                    const auto snapshot = grid.GetSnapshot();
                    auto before = selectionWeightsOf(*snapshot);
                    auto after = before;
                    if (snapshot->HasSelection()) {
                        std::transform(after.begin(), after.end(), after.begin(),
                                       [](float weight) { return 1.0F - weight; });
                    } else {
                        std::fill(after.begin(), after.end(), 1.0F);
                    }
                    undoStack_.Execute(std::make_unique<SelectionCommand>(
                        grid, renderer, std::move(before), snapshot->HasSelection(),
                        std::move(after), true));
                }
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Save selection as extent", nullptr, false,
                                grid.GetSnapshot()->HasSelection())) {
                saveExtentName_.clear();
                extentError_.clear();
                saveExtentOpen_ = true;
            }
            const auto& extents = grid.GetNamedExtents();
            if (ImGui::BeginMenu("Select extent", !extents.empty())) {
                for (std::size_t i = 0; i < extents.size(); ++i) {
                    if (ImGui::MenuItem(extents[i].name.c_str())) {
                        try {
                            const auto snapshot = grid.GetSnapshot();
                            auto before = selectionWeightsOf(*snapshot);
                            auto after = grid.GetNamedExtentWeights(i);
                            if (!snapshot->HasSelection() || before != after) {
                                SetSelectionMode(SelectionMode::None);
                                undoStack_.Execute(std::make_unique<SelectionCommand>(
                                    grid, renderer, std::move(before), snapshot->HasSelection(),
                                    std::move(after), true));
                            }
                            valueSelectionError_.clear();
                        } catch (const std::exception& error) {
                            extentError_ = error.what();
                        }
                    }
                }
                ImGui::EndMenu();
            }
            if (ImGui::MenuItem("Manage extents...")) {
                extentError_.clear();
                manageExtentsOpen_ = true;
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Brushes", !automationEditActive_)) {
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
        if (ImGui::BeginMenu("Filter", !automationEditActive_)) {
            if (ImGui::MenuItem("Map values...", nullptr, false, grid.HasActiveLayer() && !projectBusy)) {
                valueMappingEditor_ = std::make_unique<ValueMappingEditor>();
                valueMappingError_.clear();
                valueMappingOpen_ = true;
            }
            if (ImGui::MenuItem("Fill...")) {
                const auto& filter = dynamic_cast<const FillFilter&>(
                    filters_.GetFilter("Fill"));
                pendingFillSettings_ = filter.GetSettings();
                fillFilterError_.clear();
                fillFilterOpen_ = true;
            }
            if (ImGui::BeginMenu("Erosion", grid.HasActiveLayer() && !projectBusy)) {
                if (ImGui::MenuItem("Deterrace")) {
                    try {
                        ApplyTerrainFilter(filters_.GetFilter("Deterrace"), grid, renderer);
                    } catch (const std::exception& error) {
                        projectError_ = error.what();
                        projectErrorOpen_ = true;
                    }
                }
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
        if (ImGui::BeginMenu("Mesh", !automationEditActive_)) {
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
            if (ImGui::MenuItem("Colourmap editor...")) {
                try {
                    OpenColorMapEditor(colorMapName_);
                } catch (const std::exception& error) {
                    legendError_ = error.what();
                    legendErrorOpen_ = true;
                }
            }
            if (ImGui::MenuItem("Density map", nullptr, densityMapEnabled_)) {
                densityMapEnabled_ = !densityMapEnabled_;
                renderer.SetDensityEnabled(densityMapEnabled_);
            }
            if (ImGui::MenuItem("Distance measure", nullptr, distanceMeasureEnabled_)) {
                distanceMeasureEnabled_ = !distanceMeasureEnabled_;
                if (distanceMeasureEnabled_) {
                    distanceMeasurePreviousBrushActive_ = brushTools_.IsActive();
                    brushTools_.SetActive(false);
                    distanceMeasureAnchor_.reset();
                } else {
                    brushTools_.SetActive(distanceMeasurePreviousBrushActive_);
                    distanceMeasureAnchor_.reset();
                }
            }

            if (densityMapEnabled_) {
                float densityOpacityPercent = densityMapOpacity_ * 100.0F;
                if (ImGui::SliderFloat("Density opacity", &densityOpacityPercent, 0.0F, 100.0F,
                                       "%.0f%%")) {
                    densityMapOpacity_ = std::clamp(densityOpacityPercent / 100.0F, 0.0F, 1.0F);
                    renderer.SetDensityOpacity(densityMapOpacity_);
                }
            }
            ImGui::BeginDisabled(automationEditActive_ || !grid.HasActiveLayer());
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
                ImGui::Separator();
                if (ImGui::MenuItem("Colourmap editor...")) {
                    try {
                        OpenColorMapEditor(colorMapName_);
                    } catch (const std::exception& error) {
                        legendError_ = error.what();
                        legendErrorOpen_ = true;
                    }
                }
                ImGui::EndMenu();
            }
            ImGui::EndDisabled();
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Layer", !automationEditActive_)) {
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
        if (automationEditActive_) {
            ImGui::SameLine();
            ImGui::TextDisabled("Automation edit in progress");
        }
        ImGui::EndMainMenuBar();
    }
    if (applicationAboutOpen_) {
        RenderSplashBackground();
        RenderAboutPanel();
        return false;
    }
    if (editFuture_.valid() || gpuFuture_.valid()) return requestExit;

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
        if (!reopenRasterError_) NavigateRasterDirectory(rasterBrowser_.GetDirectory());
        rasterPickerRequested_ = !reopenRasterError_ && errorMessage_.empty();
        reopenRasterError_ = false;
        ImGui::OpenPopup("Open Raster");
        rasterOpen_ = false;
    }
    constexpr const char* rasterPickerKey = "OswaldRasterFilePicker";
    constexpr const char* rasterPickerPopup = "###OswaldRasterFilePicker";
    auto& rasterPicker = ifd::FileDialog::Instance();
    // The parent can be closed externally; only release the singleton if this
    // dialog acquired it.
    if (rasterPickerOpen_ && !ImGui::IsPopupOpen("Open Raster")) {
        rasterPicker.Close();
        rasterPickerOpen_ = false;
        rasterPickerRequested_ = false;
    }
    if (ImGui::BeginPopupModal("Open Raster", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextWrapped("Supported images: PNG, JPEG, BMP, TGA, TIFF, PSD, GIF, HDR, PIC, "
                           "binary PPM/PGM/PNM. %s",
                           rasterDialogTarget_ == RasterDialogTarget::Global ?
                           "Select an equirectangular raster." : "Select a stamp image.");
        if (!errorMessage_.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0F, 0.35F, 0.3F, 1.0F));
            ImGui::TextWrapped("%s", errorMessage_.c_str());
            ImGui::PopStyleColor();
        }
        if (!selectedRasterPath_.empty()) {
            ImGui::TextWrapped("Selected: %s", selectedRasterPath_.filename().string().c_str());
        }
        if (ImGui::Button("Browse...")) rasterPickerRequested_ = true;
        ImGui::SameLine();
        bool closeRaster = ImGui::Button("Cancel") ||
            (!rasterPickerOpen_ && ImGui::IsKeyPressed(ImGuiKey_Escape));

        if (rasterPickerRequested_ && !rasterPickerOpen_ && !closeRaster) {
            rasterPickerRequested_ = false;
            bool opening = false;
            try {
                if (!rasterPicker.CreateTexture || !rasterPicker.DeleteTexture)
                    throw std::runtime_error("File browser texture callbacks are not initialized.");
                const auto directory = rasterBrowser_.GetDirectory().empty() ?
                    std::filesystem::current_path() : rasterBrowser_.GetDirectory();
                // ImFileDialog suppresses directory listing errors internally.
                (void)std::filesystem::directory_iterator(directory);
                opening = true;
                // The upstream extension filter is case-sensitive, so validate
                // the selection ourselves after showing all files.
                const bool started = rasterPicker.Open(rasterPickerKey, "Choose raster",
                                                       "Files,.*", false, directory.string());
                opening = false;
                if (!started) throw std::runtime_error("Another file browser is already open.");
                rasterPickerOpen_ = true;
                errorMessage_.clear();
            } catch (const std::exception& error) {
                // Open can reserve the singleton before reading its directory.
                if (opening) rasterPicker.Close();
                errorMessage_ = error.what();
            }
        }

        // IsDone renders the child popup and must be called from the same
        // parent popup and ID stack every frame.
        if (rasterPickerOpen_ && rasterPicker.IsDone(rasterPickerKey)) {
            const bool hasResult = rasterPicker.HasResult();
            std::filesystem::path path;
            if (hasResult) path = rasterPicker.GetResult().lexically_normal();
            rasterPicker.Close();
            rasterPickerOpen_ = false;
            if (ImGui::IsPopupOpen(rasterPickerPopup)) {
                ImGui::ClosePopupToLevel(ImGui::GetCurrentContext()->BeginPopupStack.Size, true);
            }
            if (!hasResult) {
                closeRaster = true;
            } else {
                try {
                    rasterBrowser_.Navigate(path.parent_path());
                    selectedRasterPath_ = path;
                    selectedRasterIsDirectory_ = false;
                    if (!std::filesystem::is_regular_file(path))
                        throw std::runtime_error("Select a raster file.");
                    if (!RasterFileBrowser::IsSupportedFile(path))
                        throw std::runtime_error("Select a supported raster image.");
                    if (rasterDialogTarget_ != RasterDialogTarget::Global) {
                        LoadStampImage(rasterDialogTarget_ == RasterDialogTarget::StampMask, path, true);
                        if (!stampError_.empty()) throw std::runtime_error(stampError_);
                    } else if (computeBackendPreference_ == ComputeBackendPreference::Gpu) {
                        StartGpuRasterImport(grid, path);
                    } else {
                        StartCpuRasterImport(grid, path);
                    }
                    errorMessage_.clear();
                    if (splashAction_ == SplashAction::OpenRaster) {
                        CompleteSplashAction();
                    }
                    closeRaster = true;
                } catch (const std::exception& error) {
                    errorMessage_ = error.what();
                }
            }
        }
        if (closeRaster) {
            if (rasterPickerOpen_) {
                rasterPicker.Close();
                rasterPickerOpen_ = false;
                if (ImGui::IsPopupOpen(rasterPickerPopup)) {
                    ImGui::ClosePopupToLevel(ImGui::GetCurrentContext()->BeginPopupStack.Size, true);
                }
            }
            rasterPickerRequested_ = false;
            errorMessage_.clear();
            ImGui::CloseCurrentPopup();
            if (splashActionPending_ && splashAction_ == SplashAction::OpenRaster) {
                ResetSplash();
            }
        }
        ImGui::EndPopup();
    }
    if (gpuFuture_.valid()) return requestExit;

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
        pendingPythonColorScheme_ = pythonColorScheme_;
        pendingPythonFontIndex_ = pythonFontIndex_;
        pendingPythonFontSize_ = pythonFontSize_;
        pendingComputeBackend_ = computeBackendPreference_;
        pendingHillSunDirectionDegrees_ = hillSunDirectionDegrees_;
        pendingHillSunElevationDegrees_ = hillSunElevationDegrees_;
        pendingHillShadingIntensity_ = hillShadingIntensity_;
        pendingGraticuleColor_ = graticuleColor_;
        pendingHighlightedGraticuleColor_ = highlightedGraticuleColor_;
        pendingGraticuleSettings_ = graticuleSettings_;
        pendingWireframeColor_ = wireframeColor_;
        pendingWireframeSelectedColor_ = wireframeSelectedColor_;
        ImGui::OpenPopup("Settings");
        settingsOpen_ = false;
    }
    if (ImGui::BeginPopupModal("Settings", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        if (ImGui::BeginTabBar("SettingsTabs")) {
            if (ImGui::BeginTabItem("Application")) {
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
                ImGui::TextWrapped("GPU filters, value/polygon selection, and raster import/export run on background contexts. Brushes and radius selection use the CPU.");
                ImGui::ColorEdit3("Wireframe colour (unselected)",
                                  glm::value_ptr(pendingWireframeColor_));
                ImGui::ColorEdit3("Wireframe colour (selected)",
                                  glm::value_ptr(pendingWireframeSelectedColor_));
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Graticule")) {
                // graticule controls are in the Graticule settings tab
                ImGui::ColorEdit3("Graticule colour", glm::value_ptr(pendingGraticuleColor_));
                ImGui::ColorEdit3("Highlighted graticule colour",
                                  glm::value_ptr(pendingHighlightedGraticuleColor_));
                RenderGraticuleLabelSettings();

                auto& major = pendingGraticuleSettings_.major;
                ImGui::SeparatorText("Major divisions");
                ImGui::ColorEdit3("Major colour", glm::value_ptr(major.color));
                ImGui::SliderInt("Major weight", &major.weight, 1, 10);
                int majorStyle = static_cast<int>(major.style);
                if (ImGui::Combo("Major style", &majorStyle,
                                 "Solid\0Double\0Dashed\0Dotted\0")) {
                    major.style = static_cast<GraticuleLineStyle>(majorStyle);
                }
                ImGui::SeparatorText("Minor divisions");
                ImGui::Checkbox("Enable minor divisions", &pendingGraticuleSettings_.minorEnabled);
                auto& minor = pendingGraticuleSettings_.minor;
                ImGui::BeginDisabled(!pendingGraticuleSettings_.minorEnabled);
                ImGui::ColorEdit3("Minor colour", glm::value_ptr(minor.color));
                ImGui::SliderInt("Minor weight", &minor.weight, 1, 10);
                int minorStyle = static_cast<int>(minor.style);
                if (ImGui::Combo("Minor style", &minorStyle,
                                 "Solid\0Double\0Dashed\0Dotted\0")) {
                    minor.style = static_cast<GraticuleLineStyle>(minorStyle);
                }
                ImGui::EndDisabled();

                ImGui::SeparatorText("Tropics");
                ImGui::Checkbox("Enable tropics", &pendingGraticuleSettings_.tropics.enabled);
                ImGui::BeginDisabled(!pendingGraticuleSettings_.tropics.enabled);
                ImGui::ColorEdit3("Tropic colour", glm::value_ptr(pendingGraticuleSettings_.tropics.color));
                ImGui::SliderInt("Tropic weight", &pendingGraticuleSettings_.tropics.weight, 1, 10);
                int tropicStyle = static_cast<int>(pendingGraticuleSettings_.tropics.style);
                if (ImGui::Combo("Tropic style", &tropicStyle, "Solid\0Double\0Dashed\0Dotted\0")) {
                    pendingGraticuleSettings_.tropics.style = static_cast<GraticuleLineStyle>(tropicStyle);
                }
                ImGui::EndDisabled();

                ImGui::SeparatorText("Arctic / Antarctic circles");
                ImGui::Checkbox("Enable polar circles", &pendingGraticuleSettings_.polarCircles.enabled);
                ImGui::BeginDisabled(!pendingGraticuleSettings_.polarCircles.enabled);
                ImGui::ColorEdit3("Polar-circle colour", glm::value_ptr(pendingGraticuleSettings_.polarCircles.color));
                ImGui::SliderInt("Polar-circle weight", &pendingGraticuleSettings_.polarCircles.weight, 1, 10);
                int polarStyle = static_cast<int>(pendingGraticuleSettings_.polarCircles.style);
                if (ImGui::Combo("Polar-circle style", &polarStyle, "Solid\0Double\0Dashed\0Dotted\0")) {
                    pendingGraticuleSettings_.polarCircles.style = static_cast<GraticuleLineStyle>(polarStyle);
                }
                ImGui::EndDisabled();

                ImGui::SeparatorText("Adaptive density");
                ImGui::SliderInt("Major division density", &pendingGraticuleSettings_.density,
                                 0, 100, "%d%%");
                ImGui::TextDisabled("Major intervals: 15d / 5d / 2.5d / 1d / 30m / 15m / 5m / 2.5m / 1m");
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Hill Shading")) {
                ImGui::SliderFloat("Sun direction", &pendingHillSunDirectionDegrees_,
                                   -180.0F, 180.0F, "%.0f deg");
                ImGui::SliderFloat("Sun elevation", &pendingHillSunElevationDegrees_,
                                   0.0F, 90.0F, "%.0f deg");
                ImGui::SliderFloat("Sun intensity", &pendingHillShadingIntensity_,
                                   0.0F, 1.0F, "%.2f");
                ImGui::TextWrapped("Sun direction and elevation are fixed relative to the current globe view.");
                ImGui::EndTabItem();
            }
            const auto pythonTabFlags = settingsSelectPythonTab_
                ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None;
            if (ImGui::BeginTabItem("Python", nullptr, pythonTabFlags)) {
                settingsSelectPythonTab_ = false;
                int colorScheme = pendingPythonColorScheme_;
                if (ImGui::Combo("Colour scheme", &colorScheme,
                                 "Dark\0Light\0Retro Blue\0")) {
                    pendingPythonColorScheme_ = colorScheme;
                }
                auto& fonts = ImGui::GetIO().Fonts->Fonts;
                if (fonts.Size > 0) {
                    pendingPythonFontIndex_ = std::clamp(pendingPythonFontIndex_, 0,
                                                         static_cast<int>(fonts.Size) - 1);
                    const auto selectedFont = pythonFontName(fonts[pendingPythonFontIndex_]);
                    if (ImGui::BeginCombo("Font typeface", selectedFont.c_str())) {
                        for (int i = 0; i < fonts.Size; ++i) {
                            const auto name = pythonFontName(fonts[i]);
                            if (ImGui::Selectable(name.c_str(), i == pendingPythonFontIndex_)) {
                                pendingPythonFontIndex_ = i;
                            }
                        }
                        ImGui::EndCombo();
                    }
                }
                ImGui::SliderInt("Font size", &pendingPythonFontSize_, 8, 32, "%d px");
                ImGui::SeparatorText("Python environment");
                RenderPythonEnvironmentSettings();
                if (!macroCurrentOperation_.empty()) ImGui::TextWrapped("%s", macroCurrentOperation_.c_str());
                if (!macroExitSummary_.empty()) ImGui::TextWrapped("%s", macroExitSummary_.c_str());
                if (!macroError_.empty()) ImGui::TextWrapped("%s", macroError_.c_str());
                if (!macroOutput_.empty()) {
                    ImGui::BeginChild("SettingsPythonOutput", ImVec2(0, 100), true);
                    ImGui::TextUnformatted(macroOutput_.c_str());
                    ImGui::EndChild();
                }
                ImGui::EndTabItem();
            } else {
                settingsSelectPythonTab_ = false;
            }
            ImGui::EndTabBar();
        }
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
                pythonColorScheme_ = pendingPythonColorScheme_;
                pythonFontIndex_ = pendingPythonFontIndex_;
                pythonFontSize_ = pendingPythonFontSize_;
                if (macroEditor_) macroEditor_->SetPalette(pythonEditorPalette(pythonColorScheme_));
                computeBackendPreference_ = pendingComputeBackend_;
                hillSunDirectionDegrees_ = pendingHillSunDirectionDegrees_;
                hillSunElevationDegrees_ = pendingHillSunElevationDegrees_;
                hillShadingIntensity_ = pendingHillShadingIntensity_;
                renderer.SetHillShadingParameters(hillSunDirectionDegrees_,
                                                  hillSunElevationDegrees_,
                                                  hillShadingIntensity_);
                pendingGraticuleSettings_.minor.enabled = pendingGraticuleSettings_.minorEnabled;
                graticuleSettings_ = pendingGraticuleSettings_;
                renderer.SetGraticuleSettings(graticuleSettings_);
                renderer.SetGraticuleColors(graticuleSettings_.major.color,
                                            graticuleSettings_.major.color);
                renderer.SetWireframeColors(pendingWireframeColor_,
                                            pendingWireframeSelectedColor_);
                wireframeColor_ = pendingWireframeColor_;
                wireframeSelectedColor_ = pendingWireframeSelectedColor_;
                graticuleColor_ = graticuleSettings_.major.color;
                highlightedGraticuleColor_ = graticuleSettings_.major.color;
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
    if (splashActionPending_ && splashAction_ == SplashAction::Planet &&
        !ImGui::IsPopupOpen("Planet")) {
        ResetSplash();
    } else if (splashActionPending_ && splashAction_ == SplashAction::OpenProject &&
               !ImGui::IsPopupOpen("Project File")) {
        ResetSplash();
    }
    RenderColorMapEditor(grid, renderer);
    RenderMacroDialog();
    RenderMacroEditor();
    if (gpuFuture_.valid()) return requestExit;
    if (gridFuture_.valid()) {
        RenderGridProgressDialog();
        return requestExit;
    }
    const bool projectModal = ImGui::IsPopupOpen("Project File") ||
        ImGui::IsPopupOpen("Planet") || ImGui::IsPopupOpen("Project Error");
    const bool colourMapEditorModal = ImGui::IsPopupOpen("Colourmap Editor") ||
        colorMapEditorOpen_;
    const bool valueSelectionDialog = valueSelectionOpen_ || ImGui::IsPopupOpen("Select By Value");
    RenderValueSelectionDialog(grid, renderer);
    RenderNamedExtents(grid, renderer);
    const bool fillFilterDialog = fillFilterOpen_ || ImGui::IsPopupOpen("Fill Filter");
    RenderFillFilterDialog(grid, renderer);
    if (valueMappingOpen_) {
        RenderValueMappingDialog(grid, renderer);
        return requestExit;
    }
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
    if (editFuture_.valid() || filterFuture_.valid() || gpuFuture_.valid()) return requestExit;
    RenderGridProgressDialog();
    if (!automationEditActive_ && pasteActive_ && ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        EndPaste(true, false);
    } else if (!automationEditActive_ && ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        transformMode_ = TransformMode::None;
    }
    if (!ImGui::IsPopupOpen("Open Raster") && !ImGui::IsPopupOpen("Settings") &&
        !valueSelectionDialog && !fillFilterDialog && !fillBasinsDialog &&
        !inciseFlowDialog && !precipitonDialog && !thermalWeatheringDialog &&
        !glacialErosionDialog && !cratonicGroovingDialog && !cratonicScourDialog &&
        !noiseDialog && !optimiseDialog && !projectModal && !colourMapEditorModal) {
        if (!pasteActive_) {
            ImGui::BeginDisabled(automationEditActive_);
            RenderBrushPanel(grid, renderer);
            RenderStampPanel(grid);
            RenderSelectionPanel();
            ImGui::EndDisabled();
        }
    }
    if (brushFuture_.valid()) return requestExit;
    const auto& contextIo = ImGui::GetIO();
    if (!automationEditActive_ && !contextIo.WantCaptureMouse && !stroke_ && !selectionStroke_ &&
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
    if (editFuture_.valid()) return requestExit;
    if (!distanceMeasureEnabled_ && !automationEditActive_ &&
        !ImGui::IsPopupOpen("Open Raster") &&
        !valueSelectionDialog && !fillFilterDialog && !fillBasinsDialog &&
        !inciseFlowDialog && !precipitonDialog && !thermalWeatheringDialog &&
        !glacialErosionDialog && !cratonicGroovingDialog && !cratonicScourDialog &&
        !noiseDialog && !optimiseDialog && !projectModal && !colourMapEditorModal) {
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

    return requestExit;
}

void UIManager::RenderGraticuleLabelSettings() {
    auto& major = pendingGraticuleSettings_.major;
    auto& minor = pendingGraticuleSettings_.minor;
    int labelDisplay = major.labelsEnabled ? (minor.labelsEnabled ? 1 : 0) : 2;
    if (ImGui::Combo("Label display", &labelDisplay,
                     "Major divisions only\0Major and minor divisions\0None\0")) {
        major.labelsEnabled = labelDisplay != 2;
        minor.labelsEnabled = labelDisplay == 1;
    }
    if (!pendingGraticuleSettings_.minorEnabled && labelDisplay == 1) {
        ImGui::TextDisabled("Minor labels appear when minor divisions are enabled.");
    }
}

void UIManager::ProcessGraticuleLabels(const glm::mat4& modelMatrix, float zoom) {
    if (!graticuleSettings_.major.labelsEnabled &&
        (!graticuleSettings_.minorEnabled || !graticuleSettings_.minor.labelsEnabled)) return;

    const auto& io = ImGui::GetIO();
    const auto projection = camera_ == nullptr ? ViewProjection::Orthographic
                                               : camera_->GetProjection();
    const double mapCenterLongitude = camera_ == nullptr ? 0.0
                                                         : camera_->GetMapCenterLongitude();
    const glm::mat4 mvp = brushMvp(io.DisplaySize, modelMatrix, zoom, projection);
    // The globe is rendered before ImGui; keep its labels behind all UI windows.
    auto* drawList = ImGui::GetBackgroundDrawList();

    static constexpr std::array<double, 9> intervals{
        15.0, 5.0, 2.5, 1.0,
        0.5, 0.25, 1.0 / 12.0, 1.0 / 24.0, 1.0 / 60.0};
    const float majorDegrees = GlobeRenderer::ChooseMajorGraticuleSpacingDegrees(
        180.0F / zoom, graticuleSettings_.density);
    double minorDegrees = majorDegrees;
    for (std::size_t i = 0; i + 1 < intervals.size(); ++i) {
        if (std::abs(intervals[i] - majorDegrees) < 1e-6) {
            minorDegrees = intervals[i + 1];
            break;
        }
    }

    const auto formatCoordinate = [](double value, double spacing, bool latitude) {
        char text[64];
        value = std::abs(value) < spacing * 0.25 ? 0.0 : value;
        if (latitude) {
            std::snprintf(text, sizeof(text), "%.1f°%s",
                          std::abs(value), value > 0 ? "N" : value < 0 ? "S" : "");
        } else {
            std::snprintf(text, sizeof(text), "%.1f°%s",
                          std::abs(value), value > 0 ? "E" : value < 0 ? "W" : "");
        }
        std::string result(text);
        if (std::abs(spacing - std::round(spacing)) < 1e-6) {
            std::snprintf(text, sizeof(text), "%.0f°%s",
                          std::abs(value), latitude
                              ? (value > 0 ? "N" : value < 0 ? "S" : "")
                              : (value > 0 ? "E" : value < 0 ? "W" : ""));
            result = text;
        } else if (spacing < 1.0) {
            const double minutes = std::abs(value) * 60.0;
            if (std::abs(minutes - std::round(minutes)) < 1e-6) {
                std::snprintf(text, sizeof(text), "%.0f′%s", std::round(minutes),
                              latitude
                                  ? (value > 0 ? "N" : value < 0 ? "S" : "")
                                  : (value > 0 ? "E" : value < 0 ? "W" : ""));
            } else {
                std::snprintf(text, sizeof(text), "%.1f′%s", minutes,
                              latitude
                                  ? (value > 0 ? "N" : value < 0 ? "S" : "")
                                  : (value > 0 ? "E" : value < 0 ? "W" : ""));
            }
            result = text;
        }
        return result;
    };

    const auto drawLabel = [&](const ImVec2& point, const std::string& text,
                               const glm::vec3& color) {
        if (!isInsideViewport(point, io.DisplaySize)) return;
        const ImVec2 textSize = ImGui::CalcTextSize(text.c_str());
        drawList->AddText(ImVec2(point.x - textSize.x * 0.5F,
                                 point.y - textSize.y * 0.5F),
                          IM_COL32(static_cast<int>(color.r * 255),
                                   static_cast<int>(color.g * 255),
                                   static_cast<int>(color.b * 255), 255), text.c_str());
    };

    const auto drawLevel = [&](double spacing, const GraticuleLineSettings& settings) {
        if (!settings.labelsEnabled) return;

        for (double lat = -90.0; lat <= 90.0 + 1e-6; lat += spacing) {
            lat = std::clamp(lat, -90.0, 90.0);
            ImVec2 best{};
            bool found = false;
            double bestDistance = std::numeric_limits<double>::infinity();
            for (double lon = -180.0; lon <= 180.0 + 1e-6; lon += 5.0) {
                lon = std::clamp(lon, -180.0, 180.0);
                const double lonRad = glm::radians(lon);
                const double latRad = glm::radians(lat);
                const glm::dvec3 point(std::cos(latRad) * std::sin(lonRad),
                                       -std::cos(latRad) * std::cos(lonRad),
                                       std::sin(latRad));
                ImVec2 screen{};
                bool visible = false;
                if (projectPoint(point, modelMatrix, mvp, io.DisplaySize, screen,
                                 visible, projection, mapCenterLongitude) && visible) {
                    const double dx = screen.x - io.DisplaySize.x * 0.5F;
                    const double dy = screen.y - io.DisplaySize.y * 0.5F;
                    const double distance = dx * dx + dy * dy;
                    if (distance < bestDistance) {
                        bestDistance = distance;
                        best = screen;
                        found = true;
                    }
                }
                if (lon >= 180.0) break;
            }
            if (found) drawLabel(best, formatCoordinate(lat, spacing, true), settings.color);
        }

        for (double lon = -180.0; lon < 180.0; lon += spacing) {
            lon = std::remainder(lon, 360.0);
            ImVec2 best{};
            bool found = false;
            double bestDistance = std::numeric_limits<double>::infinity();
            for (double lat = -90.0; lat <= 90.0 + 1e-6; lat += 5.0) {
                lat = std::clamp(lat, -90.0, 90.0);
                const double lonRad = glm::radians(lon);
                const double latRad = glm::radians(lat);
                const glm::dvec3 point(std::cos(latRad) * std::sin(lonRad),
                                       -std::cos(latRad) * std::cos(lonRad),
                                       std::sin(latRad));
                ImVec2 screen{};
                bool visible = false;
                if (projectPoint(point, modelMatrix, mvp, io.DisplaySize, screen,
                                 visible, projection, mapCenterLongitude) && visible) {
                    const double dx = screen.x - io.DisplaySize.x * 0.5F;
                    const double dy = screen.y - io.DisplaySize.y * 0.5F;
                    const double distance = dx * dx + dy * dy;
                    if (distance < bestDistance) {
                        bestDistance = distance;
                        best = screen;
                        found = true;
                    }
                }
                if (lat >= 90.0) break;
            }
            if (found) drawLabel(best, formatCoordinate(lon, spacing, false), settings.color);
        }
    };

    drawLevel(static_cast<double>(majorDegrees), graticuleSettings_.major);
    if (graticuleSettings_.minorEnabled) {
        drawLevel(minorDegrees, graticuleSettings_.minor);
    }
}

void UIManager::ProcessDistanceMeasure(const SphericalGrid& grid,
                                       const glm::mat4& modelMatrix, float zoom) {
    if (!distanceMeasureEnabled_) return;
    const auto& io = ImGui::GetIO();
    const auto projection = camera_ == nullptr ? ViewProjection::Orthographic
                                               : camera_->GetProjection();
    const double mapCenterLongitude = camera_ == nullptr ? 0.0
                                                         : camera_->GetMapCenterLongitude();
    const auto mvp = brushMvp(io.DisplaySize, modelMatrix, zoom, projection);
    const auto hover = inspectHoverPoint(io.MousePos, io.DisplaySize, modelMatrix, zoom, projection);

    if (hover && isInsideViewport(io.MousePos, io.DisplaySize) && !io.WantCaptureMouse) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Arrow);
        static GLFWcursor* crosshair = nullptr;
        if (crosshair == nullptr) crosshair = glfwCreateStandardCursor(GLFW_CROSSHAIR_CURSOR);
        if (crosshair != nullptr) glfwSetCursor(glfwGetCurrentContext(), crosshair);

        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            const glm::dvec3 clicked = glm::normalize(*hover);
            if (io.KeyShift && distanceMeasureAnchor_) {
                const glm::dvec3 anchor = glm::normalize(*distanceMeasureAnchor_);
                if (glm::dot(anchor, clicked) < 1.0 - 1e-10) {
                    distanceMeasureSegments_.emplace_back(anchor, clicked);
                }
                distanceMeasureAnchor_ = clicked;
            } else {
                distanceMeasureSegments_.clear();
                distanceMeasureAnchor_ = clicked;
            }
        }
    } else {
        glfwSetCursor(glfwGetCurrentContext(), nullptr);
    }
    if (!hover || !distanceMeasureAnchor_) return;

    const glm::dvec3 anchor = glm::normalize(*distanceMeasureAnchor_);
    const glm::dvec3 target = glm::normalize(*hover);
    auto* drawList = ImGui::GetForegroundDrawList();

    const auto azimuthDegrees = [](const glm::dvec3& from, const glm::dvec3& to) {
        const glm::dvec3 origin = glm::normalize(from);
        const glm::dvec3 destination = glm::normalize(to);
        glm::dvec3 east = glm::cross(glm::dvec3(0.0, 0.0, 1.0), origin);
        if (glm::length(east) < 1e-10) east = glm::dvec3(1.0, 0.0, 0.0);
        else east = glm::normalize(east);
        const glm::dvec3 north = glm::normalize(glm::cross(origin, east));
        double bearing = glm::degrees(std::atan2(glm::dot(destination, east),
                                                  glm::dot(destination, north)));
        if (bearing < 0.0) bearing += 360.0;
        return bearing;
    };

    const auto drawSegment = [&](const glm::dvec3& segmentAnchor,
                                 const glm::dvec3& segmentTarget,
                                 bool drawLabel) {
        const glm::dvec3 segmentA = glm::normalize(segmentAnchor);
        const glm::dvec3 segmentB = glm::normalize(segmentTarget);
        const double segmentAngle = std::acos(std::clamp(glm::dot(segmentA, segmentB), -1.0, 1.0));
        if (segmentAngle <= 1e-10) return;
        const double segmentSin = std::sin(segmentAngle);
        ImVec2 segmentPrevious{};
        bool segmentPreviousVisible = false;
        constexpr int segmentArcSteps = 128;
        for (int i = 0; i <= segmentArcSteps; ++i) {
            const double t = static_cast<double>(i) / segmentArcSteps;
            glm::dvec3 point = (segmentSin > 1e-8)
                ? (std::sin((1.0 - t) * segmentAngle) / segmentSin) * segmentA
                  + (std::sin(t * segmentAngle) / segmentSin) * segmentB
                : segmentA;
            point = glm::normalize(point);
            ImVec2 screen{};
            bool visible = false;
            if (projectPoint(point, modelMatrix, mvp, io.DisplaySize, screen, visible,
                             projection, mapCenterLongitude) && visible) {
                if (segmentPreviousVisible)
                    drawList->AddLine(segmentPrevious, screen,
                                      IM_COL32(255, 220, 80, 240), 2.0F);
                segmentPrevious = screen;
                segmentPreviousVisible = true;
            } else {
                segmentPreviousVisible = false;
            }
        }

        if (!drawLabel) return;
        glm::dvec3 midpoint = (segmentSin > 1e-8)
            ? (std::sin((1.0 - 0.5) * segmentAngle) / segmentSin) * segmentA
              + (std::sin(0.5 * segmentAngle) / segmentSin) * segmentB
            : segmentA;
        midpoint = glm::normalize(midpoint);
        ImVec2 midpointScreen{};
        bool midpointVisible = false;
        if (projectPoint(midpoint, modelMatrix, mvp, io.DisplaySize, midpointScreen,
                         midpointVisible, projection, mapCenterLongitude) && midpointVisible) {
            const double distanceKm = grid.GetSnapshot()->GetOptions().planetRadius * segmentAngle;
            const double distanceMiles = distanceKm / 1.609344;
            char text[128];
            const double azimuth = azimuthDegrees(segmentA, segmentB);
            std::snprintf(text, sizeof(text), "%.1f mi | %.1f km | %.1f deg", distanceMiles, distanceKm, azimuth);
            const ImVec2 textSize = ImGui::CalcTextSize(text);
            const ImVec2 padding(6.0F, 3.0F);
            drawList->AddRectFilled(
                ImVec2(midpointScreen.x - textSize.x * 0.5F - padding.x,
                       midpointScreen.y - textSize.y * 0.5F - padding.y),
                ImVec2(midpointScreen.x + textSize.x * 0.5F + padding.x,
                       midpointScreen.y + textSize.y * 0.5F + padding.y),
                IM_COL32(20, 24, 28, 220), 4.0F);
            drawList->AddText(ImVec2(midpointScreen.x - textSize.x * 0.5F,
                                     midpointScreen.y - textSize.y * 0.5F),
                              IM_COL32(255, 255, 255, 255), text);
        }
    };

    for (const auto& segment : distanceMeasureSegments_) {
        drawSegment(segment.first, segment.second, true);
    }
    drawSegment(anchor, target, true);
}

void UIManager::RenderHoverReadout(const SphericalGrid& grid, const glm::mat4& modelMatrix, float zoom) {
    if (!hoverReadoutEnabled_) return;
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
            const bool strokePreviewReady = stroke_ &&
                stroke_->original.size() == snapshot->GetVertices().size();
            const auto elevation = [&] {
                const LatencyProfileScope timing(LatencyStage::HoverComposite);
                return grid.FindActiveCompositedElevation(nearestIndex,
                    strokePreviewReady ? std::span<const float>(stroke_->working) : std::span<const float>{},
                    strokePreviewReady ? std::span<const std::uint8_t>(stroke_->workingValidity)
                                       : std::span<const std::uint8_t>{});
            }();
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
}