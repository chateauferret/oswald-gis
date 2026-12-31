#include "UIManager.hpp"
#include "ApplicationConfig.hpp"
#include "FileDialogTextures.hpp"
#include "AutomationHost.hpp"
#include "BrushScriptFile.hpp"
#include "MemoryStatusBar.hpp"
#include "ProjectFile.hpp"
#include "ScrollInput.hpp"

#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_impl_opengl3.h>
#include <ImFileDialog.h>
#include <TextEditor.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <limits>
#include <memory>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>
#include <sys/wait.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

class UIManagerTestAccess {
public:
    static void loadColorMapEditor(UIManager& ui, const std::string& name) {
        ui.LoadColorMapEditor(name);
    }
    static ImGradientHDRState& gradientState(UIManager& ui) { return ui.colorMapGradientState_; }
    static bool saveColorMapEditor(UIManager& ui, SphericalGrid& grid, GlobeRenderer& renderer) {
        return ui.SaveColorMapEditor(grid, renderer);
    }
    static const std::string& legendError(const UIManager& ui) { return ui.legendError_; }
    static void configureMacro(UIManager& ui, const std::filesystem::path& interpreter,
                               const std::filesystem::path& script) {
        ui.macroInterpreterPath_ = interpreter.string();
        ui.macroScriptPath_ = script.string();
    }
    static void startMacroSetup(UIManager& ui, bool install) { ui.StartMacroSetup(install); }
    static void environmentAction(UIManager& ui, const std::string& action) { ui.StartEnvironmentAction(action); }
    static const std::string& macroInterpreter(const UIManager& ui) { return ui.macroInterpreterPath_; }
    static void pollMacro(UIManager& ui) { ui.PollManagedMacro(); }
    static bool macroInstallOffered(const UIManager& ui) { return ui.macroInstallOffered_; }
    static const std::string& macroCommand(const UIManager& ui) { return ui.macroInstallCommand_; }
    static const std::string& macroOutput(const UIManager& ui) { return ui.macroOutput_; }
    static const std::string& macroSummary(const UIManager& ui) { return ui.macroExitSummary_; }
    static void renderPythonSettings(UIManager& ui) {
        ui.pythonDiscoveryAttempted_ = true;
        ui.RenderPythonEnvironmentSettings();
    }
    static bool pathInput(UIManager& ui, std::string& path, bool directory, bool allowNew,
                          const char* extension = nullptr) {
        return ui.RenderPathInput("Path", path, directory, allowNew, 0, extension);
    }
    static const std::string& projectFileName(const UIManager& ui) { return ui.projectFileName_; }
    static const std::string& projectDirectory(const UIManager& ui) { return ui.projectDirectory_; }
    static void openMacroEditor(UIManager& ui) { ui.OpenMacroEditor(); }
    static TextEditor& macroEditor(UIManager& ui) { return *ui.macroEditor_; }
    static void renderMacroEditor(UIManager& ui) { ui.RenderMacroEditor(); }
    static void renderDataValue(UIManager& ui) { ui.RenderAutomationDataValue(); }
    static GraticuleSettings& graticule(UIManager& ui) { return ui.graticuleSettings_; }
    static GraticuleSettings& pendingGraticule(UIManager& ui) { return ui.pendingGraticuleSettings_; }
    static void renderGraticuleLabelSettings(UIManager& ui) { ui.RenderGraticuleLabelSettings(); }
    static void renderGraticuleLabels(UIManager& ui) {
        ui.ProcessGraticuleLabels(glm::mat4(1.0F), 1.0F);
    }
    static int dataValue(const UIManager& ui) { return ui.dataValuePromptValue_; }
    static bool saveMacroEditor(UIManager& ui, bool force = false, bool replace = false) {
        return ui.SaveMacroEditor(force, replace);
    }
    static void runMacroEditor(UIManager& ui) { ui.RunMacroEditor(); }
    static bool loadMacroEditor(UIManager& ui, const std::filesystem::path& path) {
        return ui.LoadMacroEditorFile(path);
    }
    static void setEditorPath(UIManager& ui, const std::filesystem::path& path) {
        ui.macroEditorPath_ = path.string();
    }
    static bool editorOpen(const UIManager& ui) { return ui.macroEditorOpen_; }
    static bool editorPathDialog(const UIManager& ui) { return ui.macroEditorPathDialog_; }
    static const std::string& editorError(const UIManager& ui) { return ui.macroEditorError_; }
    static const std::string& macroError(const UIManager& ui) { return ui.macroError_; }
    static BrushSettings& brush(UIManager& ui) { return ui.brushTools_.GetSettings(); }
    static SelectionSettings& selection(UIManager& ui) { return ui.selectionSettings_; }
    static StampSettings& stamp(UIManager& ui) { return ui.stampSettings_; }
    static double scale(const UIManager& ui) { return ui.stampScale_; }
    static bool pasteActive(const UIManager& ui) { return ui.pasteActive_; }
    static int transformMode(const UIManager& ui) { return static_cast<int>(ui.transformMode_); }
    static double transformScale(const UIManager& ui) { return ui.pasteScale_; }
    static double transformRotation(const UIManager& ui) { return ui.pasteRotation_; }
    static glm::dvec3 transformCentre(const UIManager& ui) { return ui.pasteCentre_; }
    static bool flipLongitude(const UIManager& ui) { return ui.pasteFlipLongitude_; }
    static bool flipLatitude(const UIManager& ui) { return ui.pasteFlipLatitude_; }
    static GLuint editBufferTexture(const UIManager& ui) { return ui.editBufferTexture_; }
    static bool editBusy(const UIManager& ui) { return ui.editFuture_.valid(); }
    static void pollEdit(UIManager& ui, SphericalGrid& grid, GlobeRenderer& renderer) {
        ui.PollEditJob(grid, renderer);
    }
    static const std::string& editError(const UIManager& ui) { return ui.editBufferError_; }
    static auto clipboard(const UIManager& ui) { return ui.editBuffer_; }
    static void startClipboard(UIManager& ui, SphericalGrid& grid, int operation) {
        ui.StartClipboard(grid, static_cast<UIManager::ClipboardOperation>(operation));
    }
    static void beginPaste(UIManager& ui) { ui.BeginPaste(); }
    static void endPaste(UIManager& ui, bool keep = false) { ui.EndPaste(true, keep); }
    static void beginTransform(UIManager& ui, SphericalGrid& grid, bool copy, bool advanced = true) {
        ui.transformMode_ = advanced ? UIManager::TransformMode::Move : UIManager::TransformMode::None;
        ui.BeginSelectionTransform(grid, copy);
    }
    static void pastePointer(UIManager& ui) { ui.pastePointerDown_ = true; }
    static void pasteSettings(UIManager& ui, double scale, double rotation, glm::dvec3 centre,
                              bool flipLongitude, bool flipLatitude) {
        ui.pasteScale_ = scale;
        ui.pasteRotation_ = rotation;
        ui.pasteCentre_ = centre;
        ui.pasteFlipLongitude_ = flipLongitude;
        ui.pasteFlipLatitude_ = flipLatitude;
    }
    static void placePaste(UIManager& ui, SphericalGrid& grid, glm::dvec3 centre = {0, -1, 0}) {
        ui.StartPasteCommit(grid, centre);
    }
    static void discardEdit(UIManager& ui) { ui.editDiscard_ = true; ui.EndPaste(true, false); }
    static void holdEdit(UIManager& ui, std::shared_future<void> released, std::promise<void>& entered) {
        holdFuture(ui.editFuture_, released, entered);
    }
    static void heldEdit(UIManager& ui, SphericalGrid& grid, std::function<void()> prepare,
                         std::function<void()> commit) {
        ui.StartEditJob(grid, "Held edit test", [prepare, commit]() -> UIManager::EditCompletion {
            prepare();
            return [commit](SphericalGrid&, GlobeRenderer&) { commit(); };
        });
    }
    static void holdEditTexture(UIManager& ui, std::shared_future<void> released, std::promise<void>& entered) {
        holdFuture(ui.editTextureFuture_, released, entered);
    }
    static void updateEditTexture(UIManager& ui) { ui.UpdateEditBufferTexture(); }
    static void awaitEdit(UIManager& ui, SphericalGrid& grid, GlobeRenderer& renderer) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (ui.editFuture_.valid() || ui.editTextureFuture_.valid() || ui.editBufferTextureDirty_) {
            if (std::chrono::steady_clock::now() >= deadline) {
                throw std::runtime_error("Clipboard / paste worker did not finish.");
            }
            ui.PollEditJob(grid, renderer);
            ui.UpdateEditBufferTexture();
            if (ui.editFuture_.valid() || ui.editTextureFuture_.valid()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }
    }
    static bool brushActive(const UIManager& ui) { return ui.brushTools_.IsActive(); }
    static ScriptedBrushTool& scriptedBrush(UIManager& ui) {
        return dynamic_cast<ScriptedBrushTool&>(ui.brushTools_.GetSelectedTool());
    }
    static void setBrushActive(UIManager& ui, bool active) {
        ui.brushTools_.SetActive(active);
    }
    static void renderBrush(UIManager& ui, SphericalGrid& grid, GlobeRenderer& renderer) {
        ui.RenderBrushPanel(grid, renderer);
    }
    static void renderSelection(UIManager& ui) { ui.RenderSelectionPanel(); }
    static void renderStamp(UIManager& ui, const SphericalGrid& grid) { ui.RenderStampPanel(grid); }
    static void renderEditActions(UIManager& ui, SphericalGrid& grid, GlobeRenderer& renderer) {
        ui.RenderEditActions(grid, renderer, false);
    }
    static void fillSelection(UIManager& ui, SphericalGrid& grid, GlobeRenderer& renderer) {
        ui.FillSelection(grid, renderer);
        awaitBrush(ui, grid, renderer);
    }
    static void awaitBrush(UIManager& ui, SphericalGrid& grid, GlobeRenderer& renderer) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (ui.brushFuture_.valid()) {
            if (std::chrono::steady_clock::now() >= deadline) {
                throw std::runtime_error("Background brush did not finish.");
            }
            ui.PollBrushStroke(grid, renderer);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    static bool brushFinishing(const UIManager& ui) { return ui.brushFuture_.valid() && ui.brushFinishing_; }
    static bool selectionFinishing(const UIManager& ui) {
        return ui.selectionFuture_.valid() && ui.selectionFinishing_;
    }
    static void startSelection(UIManager& ui, SphericalGrid& grid, bool additive = false,
                                std::vector<glm::dvec3> polygon = {}, bool clear = false) {
        ui.StartSelectionStroke(grid, additive, std::move(polygon));
        ui.SetSelectionMode(UIManager::SelectionMode::Radius);
        if (clear) {
            ui.selectionActiveAfter_ = false;
            ui.FinishSelectionStroke();
        }
    }
    static void queueSelection(UIManager& ui, glm::dvec3 center, SelectionSettings settings) {
        ui.QueueSelectionDab(center, settings);
    }
    static void finishSelection(UIManager& ui, bool discard = false) { ui.FinishSelectionStroke(discard); }
    static void pollSelection(UIManager& ui, SphericalGrid& grid, GlobeRenderer& renderer) {
        ui.PollSelectionStroke(grid, renderer);
    }
    static bool selectionBusy(const UIManager& ui) { return ui.selectionFuture_.valid(); }
    static const std::string& selectionError(const UIManager& ui) { return ui.selectionError_; }
    static const std::vector<float>& selectionPreview(const UIManager& ui) { return ui.selectionStroke_->working; }
    static void checkSelectionQueue(UIManager& ui) {
        ui.selectionWork_ = std::make_shared<UIManager::SelectionWork>();
        const auto limit = UIManager::maxPendingSelectionDabs;
        for (std::size_t i = 0; i < limit; ++i) {
            SelectionSettings settings;
            settings.radius = 1 + i;
            ui.QueueSelectionDab({0, -1, 0}, settings);
        }
        checkQueue(ui.selectionWork_->dabs.size() == limit, "Queue rejected accepted selection dabs.");
        ui.QueueSelectionDab({0, -1, 0}, {});
        checkQueue(ui.selectionFinishing_ && ui.selectionAwaitRelease_ && ui.selectionWork_->finish &&
                   ui.selectionWork_->dabs.size() == limit &&
                   ui.selectionError_.find("pending-dab limit") != std::string::npos,
                   "Selection queue did not stop input and warn at the bound.");
        for (std::size_t i = 0; i < limit; ++i) {
            checkQueue(ui.selectionWork_->dabs[i].settings.radius == 1 + i,
                       "Selection queue lost order or captured settings.");
        }
        ui.QueueSelectionDab({0, -1, 0}, {});
        checkQueue(ui.selectionWork_->dabs.size() == limit, "Finishing queue accepted more selection input.");
        ui.FinishSelectionStroke(true);
        checkQueue(ui.selectionWork_->discard && ui.selectionWork_->dabs.empty(),
                   "Discard did not drop queued selection dabs.");
        ui.selectionWork_.reset();
    }
    static void checkQueue(bool condition, const char* message) {
        if (!condition) throw std::runtime_error(message);
    }
    static void awaitSelection(UIManager& ui, SphericalGrid& grid, GlobeRenderer& renderer) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (ui.selectionFuture_.valid()) {
            if (std::chrono::steady_clock::now() >= deadline) {
                throw std::runtime_error("Background selection did not finish.");
            }
            ui.PollSelectionStroke(grid, renderer);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    static bool brushBusy(const UIManager& ui) { return ui.brushFuture_.valid(); }
    static void startBrush(UIManager& ui, SphericalGrid& grid) { ui.StartBrushStroke(grid); }
    static void queueDab(UIManager& ui, const BrushTool& tool, BrushSettings settings, double elapsed) {
        ui.QueueBrushDab(tool, settings, {0.0, -1.0, 0.0}, elapsed);
    }
    static void finishBrush(UIManager& ui, bool discard = false) { ui.FinishBrushStroke(discard); }
    static const std::string& brushError(const UIManager& ui) { return ui.brushError_; }
    static float brushPreview(const UIManager& ui, std::size_t index = 0) {
        if (!ui.stroke_ || ui.stroke_->working.empty()) return 0.0F;
        return ui.stroke_->working.at(index);
    }
    static std::size_t brushQueueLimit() { return UIManager::maxPendingBrushDabs; }
    static void pollBrush(UIManager& ui, SphericalGrid& grid, GlobeRenderer& renderer) {
        ui.PollBrushStroke(grid, renderer);
    }
    static void applyFilter(UIManager& ui, const Filter& filter, SphericalGrid& grid,
                            GlobeRenderer& renderer) {
        ui.ApplyTerrainFilter(filter, grid, renderer);
        awaitFilter(ui, grid, renderer);
    }
    static void awaitFilter(UIManager& ui, SphericalGrid& grid, GlobeRenderer& renderer) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (ui.filterFuture_.valid()) {
            if (std::chrono::steady_clock::now() >= deadline) {
                throw std::runtime_error("Background filter did not finish.");
            }
            ui.PollFilter(grid, renderer);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    static void startFilter(UIManager& ui, const Filter& filter, SphericalGrid& grid,
                            GlobeRenderer& renderer) { ui.ApplyTerrainFilter(filter, grid, renderer); }
    static bool filterBusy(const UIManager& ui) { return ui.filterFuture_.valid(); }
    static void openValueMapping(UIManager& ui) { ui.valueMappingOpen_ = true; }
    static bool valueMappingOpen(const UIManager& ui) { return ui.valueMappingOpen_; }
    static bool gpuBusy(const UIManager& ui) { return ui.gpuFuture_.valid(); }
    static void gpuSelection(UIManager& ui, SphericalGrid& grid, SelectionComputeOperation operation,
                             double lower = 0, double upper = 0, float feather = 0,
                             std::vector<glm::dvec3> polygon = {}, bool additive = false) {
        ui.selectionLowerBound_ = lower;
        ui.selectionUpperBound_ = upper;
        ui.selectionFeatherPercent_ = feather;
        ui.polygonAdditive_ = additive;
        ui.StartGpuSelection(grid, operation, std::move(polygon));
    }
    static void gpuImport(UIManager& ui, SphericalGrid& grid, const std::filesystem::path& path) {
        ui.StartGpuRasterImport(grid, path);
    }
    static void cpuImport(UIManager& ui, SphericalGrid& grid, const std::filesystem::path& path) {
        ui.StartCpuRasterImport(grid, path);
    }
    static void gpuExport(UIManager& ui, SphericalGrid& grid, const std::filesystem::path& path,
                          int kind, int sample = 2, bool color = false, bool selection = false) {
        ui.projectAction_ = kind == 0 ? UIManager::ProjectAction::Export :
                            kind == 1 ? UIManager::ProjectAction::ExportImage : UIManager::ProjectAction::ExportLayer;
        ui.exportWidth_ = 64;
        ui.exportTiffSampleType_ = sample;
        ui.exportLayerBitDepth_ = sample == 1 ? 1 : 0;
        ui.exportLayerColor_ = color;
        ui.exportSelectionHighlight_ = selection;
        ui.StartGpuExport(grid, path);
    }
    static void heldGpu(UIManager& ui, SphericalGrid& grid, std::function<void(ComputeContext&)> work,
                         std::function<void()> commit) {
        ui.StartGpuOperation(grid, "Held GPU test",
            [work = std::move(work), commit = std::move(commit)](ComputeContext& compute) -> UIManager::GpuCompletion {
                work(compute);
                return [commit](SphericalGrid&, GlobeRenderer&) { commit(); };
            });
    }
    static void discardGpu(UIManager& ui) { ui.gpuDiscard_ = true; }
    static const std::string& gpuError(const UIManager& ui) { return ui.projectError_; }
    static const std::string& valueError(const UIManager& ui) { return ui.valueSelectionError_; }
    static const std::string& rasterError(const UIManager& ui) { return ui.errorMessage_; }
    static void awaitGpu(UIManager& ui, SphericalGrid& grid, GlobeRenderer& renderer) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (ui.gpuFuture_.valid()) {
            if (std::chrono::steady_clock::now() >= deadline) {
                throw std::runtime_error("Background GPU operation did not finish.");
            }
            ui.PollGpuOperation(grid, renderer);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    static void discardFilter(UIManager& ui) { ui.filterDiscard_ = true; }
    static const std::string& filterError(const UIManager& ui) { return ui.projectError_; }
    static void syncLayers(UIManager& ui, SphericalGrid& grid, GlobeRenderer& renderer) {
        ui.SyncLayerStack(grid, renderer);
    }
    static void renderLayers(UIManager& ui, SphericalGrid& grid, GlobeRenderer& renderer) {
        ui.RenderLayerPanel(grid, renderer);
    }
    static void openLayerProperties(UIManager& ui, ElevationLayer& layer) {
        ui.OpenLayerProperties(layer);
    }
    static const std::string& layerError(const UIManager& ui) { return ui.layerError_; }
    static bool layerSelected(const UIManager& ui, const std::string& name) {
        return ui.selectedLayerNames_.count(name) != 0;
    }
    static const std::string& propertiesName(const UIManager& ui) {
        return ui.propertiesLayerNameBuffer_;
    }
    static const auto& layerAnchor(const UIManager& ui) { return ui.layerSelectionAnchor_; }
    static void processBrush(UIManager& ui, SphericalGrid& grid, GlobeRenderer& renderer) {
        ui.ProcessBrushInput(grid, renderer, glm::mat4(1.0F), 1.0F);
    }
    static void setStamp(UIManager& ui, StampRaster image) {
        ui.stampImage_ = std::make_shared<const StampRaster>(std::move(image));
        ui.stampActive_ = true;
        ui.stampTextureDirty_ = true;
    }
    static bool stampBusy(const UIManager& ui) { return ui.stampFuture_.valid(); }
    static bool stampAssetsBusy(const UIManager& ui) {
        return ui.stampLoadFuture_.valid() || ui.stampTextureFuture_.valid();
    }
    static void setStampMask(UIManager& ui, const StampRaster& mask) {
        ui.stampMask_ = std::make_shared<const StampRaster>(mask);
        ui.stampTextureDirty_ = true;
    }
    static void closeStamp(UIManager& ui) { ui.stampActive_ = false; }
    static void loadStamp(UIManager& ui, bool mask, const std::filesystem::path& path, bool fromBrowser = false) {
        ui.LoadStampImage(mask, path, fromBrowser);
    }
    static bool stampBrowserError(const UIManager& ui) {
        return ui.rasterOpen_ && ui.reopenRasterError_ && !ui.errorMessage_.empty();
    }
    static const std::filesystem::path& rasterSelection(const UIManager& ui) { return ui.selectedRasterPath_; }
    static void updateStampTexture(UIManager& ui, bool dirty = false) {
        ui.stampTextureDirty_ |= dirty;
        ui.UpdateStampTexture();
    }
    static GLuint stampTexture(const UIManager& ui) { return ui.stampTexture_; }
    static bool stampLoaded(const UIManager& ui) { return ui.stampImage_ != nullptr; }
    static void startStamp(UIManager& ui, SphericalGrid& grid, glm::dvec3 centre = {0, -1, 0}) {
        ui.StartStamp(grid, centre);
    }
    static void pollStamp(UIManager& ui, SphericalGrid& grid, GlobeRenderer& renderer) {
        ui.PollStamp(grid, renderer);
    }
    static void discardStamp(UIManager& ui) { ui.stampDiscard_ = true; }
    static const std::string& stampError(const UIManager& ui) { return ui.stampError_; }
    static void awaitStamp(UIManager& ui, SphericalGrid& grid, GlobeRenderer& renderer) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (ui.stampFuture_.valid()) {
            if (std::chrono::steady_clock::now() >= deadline) throw std::runtime_error("Background stamp did not finish.");
            ui.PollStamp(grid, renderer);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    static void awaitStampAssets(UIManager& ui) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (stampAssetsBusy(ui) || ui.stampTextureDirty_) {
            if (std::chrono::steady_clock::now() >= deadline) throw std::runtime_error("Stamp assets did not finish.");
            ui.PollStampLoad();
            ui.UpdateStampTexture();
            if (stampAssetsBusy(ui)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    template <typename T>
    static void holdFuture(std::future<T>& future, std::shared_future<void> released, std::promise<void>& entered) {
        future = std::async(std::launch::async,
            [prepared = std::move(future), released, &entered]() mutable {
                entered.set_value();
                released.wait();
                return prepared.get();
            });
    }
    static void holdStamp(UIManager& ui, std::shared_future<void> released, std::promise<void>& entered) {
        holdFuture(ui.stampFuture_, released, entered);
    }
    static void holdStampAsset(UIManager& ui, bool load, std::shared_future<void> released, std::promise<void>& entered) {
        if (load) holdFuture(ui.stampLoadFuture_, released, entered);
        else holdFuture(ui.stampTextureFuture_, released, entered);
    }
    static void processStamp(UIManager& ui, SphericalGrid& grid, GlobeRenderer& renderer) {
        ui.ProcessStampInput(grid, renderer, glm::mat4(1.0F), 1.0F);
    }
    static UndoStack& history(UIManager& ui) { return ui.undoStack_; }
    static void setPendingFill(UIManager& ui, bool value) { ui.fillFilterOpen_ = value; }
    static void setPendingLayer(UIManager& ui, bool value) { ui.layerDialogOpen_ = value; }
    static void setNameEdit(UIManager& ui, ElevationLayer* layer) { ui.nameEditLayer_ = layer; }
    static void setStroke(UIManager& ui, bool active) {
        if (active) ui.stroke_.emplace();
        else ui.stroke_.reset();
    }
    static void setBackend(UIManager& ui, ComputeBackendPreference backend) {
        ui.computeBackendPreference_ = backend;
    }
};

namespace {

void check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void check(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

struct GlfwSession {
    GlfwSession() {
        glfwSetErrorCallback([](int, const char* message) {
            std::cerr << "GLFW: " << message << '\n';
        });
        check(glfwInit(), "UI test requires a working display and GLFW.");
    }
    ~GlfwSession() { glfwTerminate(); }
};

struct ImGuiSession {
    ImGuiSession() {
        ImGui::CreateContext();
        auto& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        io.DisplaySize = ImVec2(1280.0F, 800.0F);
        io.DeltaTime = 1.0F / 60.0F;
        unsigned char* pixels = nullptr;
        int width = 0;
        int height = 0;
        io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    }
    ~ImGuiSession() { ImGui::DestroyContext(); }
};

void testGraticuleLabelLayering() {
    const ImGuiSession imgui;
    UIManager ui(GridOptions{1000, 0.0, 43});
    auto& settings = UIManagerTestAccess::graticule(ui);
    // Let ImGui finish the popup's initial hidden sizing frame.
    ImGui::NewFrame();
    ImGui::OpenPopup("Covering dialog");
    ImGui::SetNextWindowPos(ImVec2(300, 200));
    ImGui::SetNextWindowSize(ImVec2(500, 300));
    if (ImGui::BeginPopupModal("Covering dialog")) ImGui::EndPopup();
    ImGui::Render();
    const auto frame = [&](bool major, bool minor) {
        settings.major.labelsEnabled = major;
        settings.minorEnabled = minor;
        settings.minor.labelsEnabled = minor;
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
        ImGui::Begin("Covering panel");
        ImGui::TextUnformatted("Panel above globe labels");
        auto* panel = ImGui::GetWindowDrawList();
        ImGui::End();
        ImGui::OpenPopup("Covering dialog");
        ImGui::SetNextWindowPos(ImVec2(300, 200));
        ImGui::SetNextWindowSize(ImVec2(500, 300));
        check(ImGui::BeginPopupModal("Covering dialog"), "Covering dialog did not open.");
        ImGui::TextUnformatted("Dialog above globe labels");
        auto* dialog = ImGui::GetWindowDrawList();
        ImGui::EndPopup();
        // Labels are submitted after the panel, as in the main UI render path.
        UIManagerTestAccess::renderGraticuleLabels(ui);
        auto* background = ImGui::GetBackgroundDrawList();
        auto* foreground = ImGui::GetForegroundDrawList();
        check((background->VtxBuffer.Size > 0) == (major || minor),
              "Graticule labels were not drawn to the background as configured.");
          const auto color = major ? settings.major.color : settings.minor.color;
          const ImU32 textColor = IM_COL32(static_cast<int>(color.r * 255),
                                 static_cast<int>(color.g * 255),
                                 static_cast<int>(color.b * 255), 255);
          for (const auto& vertex : background->VtxBuffer) {
            check(vertex.col == textColor, "Graticule labels have a visible background.");
          }
        check(foreground->VtxBuffer.empty(), "Graticule labels were drawn above the UI.");
        ImGui::Render();
        const auto* data = ImGui::GetDrawData();
        int backgroundIndex = -1;
        int panelIndex = -1;
        int dialogIndex = -1;
        for (int i = 0; i < data->CmdListsCount; ++i) {
            if (data->CmdLists[i] == background) backgroundIndex = i;
            if (data->CmdLists[i] == panel) panelIndex = i;
            if (data->CmdLists[i] == dialog) dialogIndex = i;
        }
        check(panelIndex >= 0, "Covering panel was not rendered.");
        check(dialogIndex >= 0, "Covering dialog was not rendered.");
        if (major || minor) {
            check(backgroundIndex >= 0 && backgroundIndex < panelIndex && backgroundIndex < dialogIndex,
                  "Graticule labels were rendered in front of the panel or dialog.");
        }
    };
    frame(true, false);
    frame(false, true);
    frame(false, false);
}

void testGraticuleLabelSettings() {
    const ImGuiSession imgui;
    UIManager ui(GridOptions{1000, 0.0, 43});
    auto& pending = UIManagerTestAccess::pendingGraticule(ui);
    auto& active = UIManagerTestAccess::graticule(ui);
    auto& io = ImGui::GetIO();
    const auto frame = [&] {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(20, 20));
        ImGui::SetNextWindowSize(ImVec2(500, 300));
        ImGui::Begin("Graticule settings test");
        UIManagerTestAccess::renderGraticuleLabelSettings(ui);
        ImGui::End();
        ImGui::Render();
    };
    const auto locate = [&](ImGuiWindow* window, ImGuiID id) {
        for (float y = window->InnerRect.Min.y + 3; y < window->InnerRect.Max.y; y += 4) {
            for (float x = window->InnerRect.Min.x + 4; x < window->InnerRect.Max.x; x += 8) {
                io.AddMousePosEvent(x, y);
                frame();
                if (ImGui::GetCurrentContext()->HoveredId == id) return ImVec2(x, y);
            }
        }
        throw std::runtime_error(std::string("Graticule label choice was not interactive in ") +
                     window->Name + " (" + std::to_string(id) + ").");
    };
    const auto click = [&](ImVec2 point) {
        io.AddMousePosEvent(point.x, point.y);
        frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
    };
    frame();
    frame();
    auto* window = ImGui::FindWindowByName("Graticule settings test");
    check(window && window->Active, "Graticule settings window did not open.");
    const auto choose = [&](int index, const char* option) {
        click(locate(window, window->GetID("Label display")));
        auto* popup = ImGui::FindWindowByName("##Combo_00");
        check(popup && popup->Active, "Graticule label combo did not open.");
        const auto itemScope = ImHashData(&index, sizeof(index), popup->ID);
        click(locate(popup, ImHashStr(option, 0, itemScope)));
    };
    const auto labelVertices = [&] {
        active = pending;
        ImGui::NewFrame();
        UIManagerTestAccess::renderGraticuleLabels(ui);
        const int count = ImGui::GetBackgroundDrawList()->VtxBuffer.Size;
        ImGui::Render();
        return count;
    };

    choose(0, "Major divisions only");
    check(pending.major.labelsEnabled && !pending.minor.labelsEnabled,
          "Major-only choice did not update label settings.");
    const int majorVertices = labelVertices();
    check(majorVertices > 0, "Major-only choice did not draw labels.");
    choose(1, "Major and minor divisions");
    check(pending.major.labelsEnabled && pending.minor.labelsEnabled,
          "Major and minor choice did not update label settings.");
    check(labelVertices() > majorVertices, "Major and minor choice did not draw additional labels.");
    pending.minorEnabled = false;
    check(labelVertices() == majorVertices, "Disabled minor divisions still drew minor labels.");
    check(pending.minor.labelsEnabled, "Disabling minor divisions lost the label choice.");
    choose(2, "None");
    check(!pending.major.labelsEnabled && !pending.minor.labelsEnabled && labelVertices() == 0,
          "None choice did not hide all labels.");
    choose(1, "Major and minor divisions");
    check(pending.major.labelsEnabled && pending.minor.labelsEnabled && labelVertices() == majorVertices,
          "The label choice could not be changed while minor divisions were disabled.");
    pending.minorEnabled = true;
    check(labelVertices() > majorVertices, "Re-enabling minor divisions did not restore minor labels.");
}

// The upstream dialog needs textures even when there is no renderer or GL context.
struct MockFileDialogTextures {
    ifd::FileDialog& dialog = ifd::FileDialog::Instance();
    decltype(dialog.CreateTexture) create = dialog.CreateTexture;
    decltype(dialog.DeleteTexture) destroy = dialog.DeleteTexture;

    MockFileDialogTextures() {
        dialog.SetZoom(1.0F);
        dialog.CreateTexture = [](uint8_t*, int, int, char) -> void* { return new unsigned char; };
        dialog.DeleteTexture = [](void* texture) { delete static_cast<unsigned char*>(texture); };
    }
    ~MockFileDialogTextures() {
        dialog.Close();
        dialog.CreateTexture = std::move(create);
        dialog.DeleteTexture = std::move(destroy);
    }
};

struct FileDialogInteraction {
    std::function<void()> frame;

    ImGuiWindow* top() const {
        const auto& stack = ImGui::GetCurrentContext()->OpenPopupStack;
        check(!stack.empty() && stack.back().Window, "Expected file dialog popup is missing.");
        return stack.back().Window;
    }
    ImVec2 find(ImGuiWindow* window, ImGuiID id, bool row = false) const {
        // Auto-sized popups can move and resize on the frames after opening or
        // after their error text changes; search their settled geometry.
        frame();
        frame();
        check(window && window->Active, "Expected dialog window is not active.");
        const auto rect = window->InnerRect;
        // Selectables span the content table; normal controls may be on either side.
        const std::array<float, 13> xs{rect.Min.x + (row ? 70.0F : 12.0F),
            rect.Min.x + 40.0F, rect.Min.x + 70.0F, rect.Min.x + 100.0F,
            rect.Min.x + rect.GetWidth() * 0.2F, rect.Min.x + rect.GetWidth() * 0.35F,
            rect.Min.x + rect.GetWidth() * 0.5F, rect.Min.x + rect.GetWidth() * 0.65F,
            rect.Min.x + rect.GetWidth() * 0.75F, rect.Min.x + rect.GetWidth() * 0.85F,
            rect.Max.x - 95.0F, rect.Max.x - 55.0F, rect.Max.x - 12.0F};
        for (float x : xs) {
            if (x <= rect.Min.x || x >= rect.Max.x) continue;
            for (float y = rect.Min.y + 2.0F; y < rect.Max.y; y += 4.0F) {
                ImGui::GetIO().AddMousePosEvent(x, y);
                frame();
                if (ImGui::GetCurrentContext()->HoveredId == id) return ImVec2(x, y);
            }
        }
        const auto current = window->InnerRect;
        throw std::runtime_error("Could not locate file dialog control " + std::to_string(id) +
                     " in " + window->Name + " initial=" +
                     std::to_string(rect.Min.x) + "," + std::to_string(rect.Min.y) + "-" +
                     std::to_string(rect.Max.x) + "," + std::to_string(rect.Max.y) + " current=" +
                     std::to_string(current.Min.x) + "," + std::to_string(current.Min.y) + "-" +
                     std::to_string(current.Max.x) + "," + std::to_string(current.Max.y) +
                     " popup count=" + std::to_string(ImGui::GetCurrentContext()->OpenPopupStack.Size));
    }
    void click(ImVec2 point) const {
        auto& io = ImGui::GetIO();
        io.AddMousePosEvent(point.x, point.y);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
    }
    void button(ImGuiWindow* window, const char* label) const {
        click(find(window, window->GetID(label)));
    }
    ImVec2 row(int index, bool doubleClick = false) const {
        auto* popup = top();
        ImGuiWindow* content = nullptr;
        for (auto* candidate : ImGui::GetCurrentContext()->Windows) {
            if (candidate->Active && candidate->ParentWindow == popup &&
                std::string_view(candidate->Name).find("##contentContainer") != std::string_view::npos) {
                content = candidate;
                break;
            }
        }
        check(content != nullptr, "Upstream file dialog content is missing.");
        const auto tableId = content->GetID("##contentTable");
        const auto entryId = ImHashData(&index, sizeof(index), tableId);
        const auto point = find(content, ImHashStr("##file", 0, entryId), true);
        click(point);
        if (doubleClick) click(point);
        return point;
    }
    void text(ImGuiWindow* window, const char* label, const char* value) const {
        click(find(window, window->GetID(label)));
        auto& io = ImGui::GetIO();
        io.AddKeyEvent(ImGuiMod_Ctrl, true);
        io.AddKeyEvent(ImGuiKey_A, true);
        frame();
        io.AddKeyEvent(ImGuiKey_A, false);
        io.AddKeyEvent(ImGuiMod_Ctrl, false);
        frame();
        io.AddInputCharactersUTF8(value);
        frame();
    }
};

std::string renderMemoryStatusBar(MemoryStatusBar& statusBar, const UndoStack& history,
                                  const GlobeRenderer* renderer = nullptr) {
    std::string text;
    auto& io = ImGui::GetIO();
    io.ClipboardUserData = &text;
    io.SetClipboardTextFn = [](void* data, const char* value) {
        *static_cast<std::string*>(data) = value;
    };
    ImGui::NewFrame();
    ImGui::LogToClipboard();
    statusBar.Render(history, renderer);
    ImGui::Render();
    io.SetClipboardTextFn = nullptr;
    io.ClipboardUserData = nullptr;
    return text;
}

void testMemoryStatusBar() {
    const ImGuiSession imgui;
    MemoryStatusBar statusBar;
    const UndoStack history;
    const auto frame = [&](float width) {
        ImGui::GetIO().DisplaySize = ImVec2(width, 600.0F);
        const auto text = renderMemoryStatusBar(statusBar, history);
        const auto* bar = ImGui::FindWindowByName("##MemoryStatusBar");
        check(bar && bar->Active && bar->Pos.x == 0.0F && bar->Size.x == width &&
              bar->Pos.y + bar->Size.y == 600.0F,
              "Memory status bar did not span the bottom of the window.");
#ifdef __linux__
        check(text.find("CPU RAM: ") != std::string::npos &&
              text.find(" / ") != std::string::npos &&
              text.find(" MiB") != std::string::npos &&
              text.find("Oswald RAM: unavailable") == std::string::npos &&
              text.find("Oswald RAM: ") != std::string::npos,
              "Expected numeric used and total Linux RAM readings.");
#endif
        return std::pair{text, bar->Size.y};
    };

    const auto [firstText, wideHeight] = frame(800.0F);
    check(firstText.find("GPU VRAM: unavailable") != std::string::npos,
          "Expected an unavailable VRAM indication without a GL driver.");
    const auto [narrowText, narrowHeight] = frame(250.0F);
    check(narrowText.find("GPU VRAM: unavailable") != std::string::npos &&
          narrowHeight > wideHeight,
          "Expected both readouts to fit on separate lines in a narrow window.");
}

struct TemporaryDirectory {
    std::filesystem::path original = std::filesystem::current_path();
    std::filesystem::path path = std::filesystem::temp_directory_path() /
        ("oswald-dialog-test-" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));

    TemporaryDirectory() {
        std::filesystem::create_directories(path / "images");
        std::ofstream output(path / "images" / "white raster##1.PPM", std::ios::binary);
        output << "P6\n2 1\n255\n";
        for (int i = 0; i < 6; ++i) {
            output.put(static_cast<char>(255));
        }
        output.close();
        check(static_cast<bool>(output), "Could not write dialog raster fixture.");
        std::ofstream(path / "images" / "broken.png") << "not an image";
        std::ofstream(path / "images" / "unsupported.xyz") << "not supported";
        std::filesystem::current_path(path);
    }
    ~TemporaryDirectory() {
        std::error_code error;
        std::filesystem::current_path(original, error);
        if (error) {
            std::cerr << "Dialog test working directory cleanup failed: " << error.message() << '\n';
            return;
        }
        std::filesystem::remove_all(path, error);
        if (error) {
            std::cerr << "Dialog test cleanup failed: " << error.message() << '\n';
        }
    }
};

void testPythonEditor() {
    TemporaryDirectory temporary;
    const ImGuiSession imgui;
    const auto path = temporary.path / "script.py";
    const auto read = [](const std::filesystem::path& file) {
        std::ifstream input(file, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    };
    std::ofstream(path, std::ios::binary) << "print('a')\r\nprint('b')";
    UIManager ui(GridOptions{1000, 0.0, 43});
    UIManagerTestAccess::configureMacro(ui, "/usr/bin/python3", path);
    UIManagerTestAccess::openMacroEditor(ui);
    check(UIManagerTestAccess::editorOpen(ui), "Python editor did not open.");
    auto& editor = UIManagerTestAccess::macroEditor(ui);
    check(editor.GetLanguageDefinition().mName == "Python", "Python syntax mode is missing.");
    check(ui.CloseMacroEditor(), "Unchanged editor could not close.");
    check(read(path) == "print('a')\r\nprint('b')", "Closing unchanged script modified its bytes.");
    UIManagerTestAccess::openMacroEditor(ui);
    auto& reopened = UIManagerTestAccess::macroEditor(ui);
    reopened.SelectAll();
    reopened.Copy();
    reopened.Cut();
    check(reopened.GetTextLines().front().empty(), "Cut did not remove the selection.");
    reopened.Paste();
    check(reopened.GetTextLines().front() == "print('a')", "Copy and paste did not restore the selection.");
    reopened.SetText("print('changed')\nprint('b')");
    check(ui.CloseMacroEditor(), "Changed script could not be saved on close.");
    check(read(path) == "print('changed')\r\nprint('b')", "Close did not save CRLF script correctly.");

    UIManagerTestAccess::openMacroEditor(ui);
    UIManagerTestAccess::macroEditor(ui).SetText("print('run')\n");
    UIManagerTestAccess::runMacroEditor(ui);
    check(read(path) == "print('run')\r\n", "Run did not save edited script.");
    check(UIManagerTestAccess::macroError(ui).find("host is not available") != std::string::npos,
          "Run did not go through managed macro runner.");
    UIManagerTestAccess::macroEditor(ui).SetText("print('unsaved')\n");
    std::ofstream(path, std::ios::binary | std::ios::trunc) << "external changes\n";
    check(!ui.CloseMacroEditor() && UIManagerTestAccess::editorOpen(ui),
          "Editor closed despite external changes.");
    check(read(path) == "external changes\n", "External changes were overwritten.");
    check(UIManagerTestAccess::editorError(ui).find("changed on disk") != std::string::npos,
          "External modification was not reported.");
    const auto alternate = temporary.path / "saved.py";
    UIManagerTestAccess::setEditorPath(ui, alternate);
    check(UIManagerTestAccess::saveMacroEditor(ui, true), "Save As failed.");
    check(read(alternate) == "print('unsaved')\r\n", "Save As lost edits.");
    UIManagerTestAccess::setEditorPath(ui, path);
    check(!UIManagerTestAccess::saveMacroEditor(ui, true), "Save As overwrote an unrelated existing file.");
    check(read(path) == "external changes\n", "Save As changed an unrelated file.");
    check(UIManagerTestAccess::saveMacroEditor(ui, true, true), "Confirmed replacement failed.");
    check(read(path) == "print('unsaved')\r\n", "Confirmed replacement lost edits.");
    std::ofstream(path, std::ios::binary | std::ios::trunc) << "external changes\n";
    UIManagerTestAccess::setEditorPath(ui, alternate);
    check(UIManagerTestAccess::loadMacroEditor(ui, path), "Opening another script failed.");
    check(UIManagerTestAccess::macroEditor(ui).GetTextLines().front() == "external changes",
          "Open did not load selected file.");
    ImGui::NewFrame();
    UIManagerTestAccess::renderMacroEditor(ui);
    ImGui::Render();
    check(ui.CloseMacroEditor(), "Editor did not close after loading.");

    UIManager blank(GridOptions{1000, 0.0, 43});
    UIManagerTestAccess::openMacroEditor(blank);
    UIManagerTestAccess::macroEditor(blank).SetText("print('new')\n");
    check(!blank.CloseMacroEditor() && UIManagerTestAccess::editorPathDialog(blank),
          "Untitled edits did not request a save path.");
}

std::unique_ptr<GLFWwindow, decltype(&glfwDestroyWindow)> createTestWindow();

void testAutomationDataValue() {
    const GlfwSession glfw;
    const auto window = createTestWindow();
    const ImGuiSession imgui;
    SphericalGrid grid(GridOptions{1000, 0.0, 43});
    GlobeRenderer renderer(std::filesystem::path(OSWALD_RESOURCE_DIR) / "shaders");
    UndoStack history;
    OperationsService operations(grid, renderer, history);
    automation::Host host(operations, {1024ULL * 1024 * 1024, 1024ULL * 1024 * 1024},
                          [](std::string_view message) { throw std::runtime_error(std::string(message)); },
                          [] { return true; }, [] {}, "/bin/false");
    host.EnableDataValueInput();
    const auto pipe = host.Start("runner", automation::Permission::ReadOnly);
    const auto info = automation::ReadConnectionInfo(pipe.ReadFd());
    UIManager ui(GridOptions{1000, 0.0, 43});
    ui.SetAutomationHost(&host);

    struct Socket {
        int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        ~Socket() { if (fd >= 0) close(fd); }
    } client;
    check(client.fd >= 0, "Could not create input UI test socket.");
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    check(info.endpoint.size() < sizeof(address.sun_path), "Input test socket path too long.");
    std::copy(info.endpoint.begin(), info.endpoint.end(), address.sun_path);
    check(connect(client.fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0,
          "Could not connect input UI test socket.");
    auto sendFrame = [&](const std::string& text) {
        const auto frame = automation::EncodeFrame(text);
        check(send(client.fd, frame.data(), frame.size(), MSG_NOSIGNAL) ==
                  static_cast<ssize_t>(frame.size()), "Could not send input UI request.");
    };
    auto receive = [&] {
        automation::FrameDecoder decoder;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (std::chrono::steady_clock::now() < deadline) {
            host.Pump();
            std::array<std::byte, 4096> bytes{};
            const auto count = recv(client.fd, bytes.data(), bytes.size(), MSG_DONTWAIT);
            if (count > 0) {
                decoder.Feed(std::span(bytes).first(static_cast<std::size_t>(count)));
                if (const auto message = decoder.Pop()) return *message;
            }
        }
        throw std::runtime_error("Input UI response timed out.");
    };
    constexpr char digits[] = "0123456789abcdef";
    std::string credential;
    for (auto byte : info.credential) {
        const auto value = std::to_integer<unsigned>(byte);
        credential += digits[value >> 4];
        credential += digits[value & 15];
    }
    sendFrame(R"({"type":"handshake","protocol":{"major":1,"minor":0},"api":{"major":1,"minor":0},"client":"runner","credential":")" +
              credential + R"("})");
    check(receive().find("handshake_ok") != std::string::npos, "Input UI handshake failed.");
    auto requestInput = [&](const char* id, const char* method, const std::string& params) {
        sendFrame(std::string(R"({"type":"request","id":")") + id +
                  R"(","method":")" + method + R"(","params":)" + params + "}");
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!host.PendingInput() && std::chrono::steady_clock::now() < deadline) host.Pump();
        check(host.PendingInput().has_value(), "Input UI prompt was not received.");
    };
    auto request = [&](const char* id, bool logarithmic) {
        requestInput(id, "input.data_value",
                     logarithmic ? R"({"logarithmic":true})" : R"({"logarithmic":false})");
    };
    auto frame = [&] {
        ImGui::NewFrame();
        UIManagerTestAccess::renderDataValue(ui);
        ImGui::Render();
    };
    auto& io = ImGui::GetIO();
    auto findItem = [&](ImGuiID id, const ImRect& rect) {
        for (float y = rect.Min.y + 2; y < rect.Max.y; y += 4) {
            for (float x = rect.Min.x + 2; x < rect.Max.x; x += 4) {
                io.AddMousePosEvent(x, y);
                frame();
                if (ImGui::GetCurrentContext()->HoveredId == id) return ImVec2(x, y);
            }
        }
        throw std::runtime_error("Could not locate input dialog control.");
    };
    auto click = [&](ImVec2 position) {
        io.AddMousePosEvent(position.x, position.y);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
    };
    std::array<int, 2> selected{};
    for (const bool logarithmic : {false, true}) {
        request(logarithmic ? "log" : "linear", logarithmic);
        frame();
        frame();
        auto* popup = ImGui::FindWindowByName("Macro input");
        check(popup && !ImGui::GetCurrentContext()->OpenPopupStack.empty(),
              "Input dialog did not open.");
        const auto id = popup->GetID("Value");
        const auto slider = findItem(id, popup->InnerRect);
        float right = slider.x;
        for (float x = slider.x; x < popup->InnerRect.Max.x; x += 2) {
            io.AddMousePosEvent(x, slider.y);
            frame();
            if (ImGui::GetCurrentContext()->HoveredId == id) right = x;
        }
        check(right > slider.x + 20, "Input slider is too narrow.");
        if (!logarithmic) {
            click(slider);
            check(UIManagerTestAccess::dataValue(ui) == -32767,
                  "Input slider did not reach its minimum.");
            click(ImVec2(right, slider.y));
            check(UIManagerTestAccess::dataValue(ui) == 32767,
                  "Input slider did not reach its maximum.");
        }
        click(ImVec2(slider.x + (right - slider.x) * 0.25F, slider.y));
        const int chosen = UIManagerTestAccess::dataValue(ui);
        check(chosen >= -32767 && chosen < 0,
              "Input slider did not change its value.");
        selected[logarithmic ? 1 : 0] = chosen;
        const auto ok = findItem(popup->GetID("OK"), popup->InnerRect);
        click(ok);
        const auto reply = receive();
        check(reply.find("\"result\":" + std::to_string(chosen)) != std::string::npos,
              "Input dialog did not return its selected integer.");
    }
    check(selected[1] > selected[0] + 1000,
          "Logarithmic slider did not differ from linear scaling.");
    for (const auto* method : {"input.float_slider", "input.integer_slider", "input.integer_spin"}) {
        requestInput("numeric", method, std::string_view(method) == "input.integer_spin"
            ? R"({"minimum":10,"maximum":20})"
            : R"({"minimum":10,"maximum":20,"logarithmic":false})");
        frame();
        frame();
        auto* popup = ImGui::FindWindowByName("Macro input");
        check(popup != nullptr, "Numeric input dialog missing.");
        if (std::string_view(method) == "input.integer_spin") {
            const auto plus = ImHashStr("+", 0, popup->GetID("Value"));
            click(findItem(plus, popup->InnerRect));
        } else {
            const auto slider = findItem(popup->GetID("Value"), popup->InnerRect);
            click(slider);
        }
        click(findItem(popup->GetID("OK"), popup->InnerRect));
        const auto reply = receive();
        const auto expected = std::string_view(method) == "input.integer_spin" ? "\"result\":11" : "\"result\":10";
        check(reply.find(expected) != std::string::npos, "Numeric dialog returned an incorrect value.");
    }
    requestInput("tiny-log", "input.float_slider",
                 R"({"minimum":1e-100,"maximum":1e-99,"logarithmic":true})");
    frame();
    frame();
    auto* tinyPopup = ImGui::FindWindowByName("Macro input");
    const auto tinySlider = findItem(tinyPopup->GetID("Value"), tinyPopup->InnerRect);
    click(tinySlider);
    click(findItem(tinyPopup->GetID("OK"), tinyPopup->InnerRect));
    check(receive().find("\"result\":1e-100") != std::string::npos,
          "Tiny logarithmic float range did not reach its lower endpoint.");
    requestInput("extreme", "input.float_slider",
                 R"({"minimum":-1.7976931348623157e308,"maximum":1.7976931348623157e308,"logarithmic":false})");
    frame();
    frame();
    auto* extremePopup = ImGui::FindWindowByName("Macro input");
    const auto extremeId = extremePopup->GetID("Value");
    const auto extremeSlider = findItem(extremeId, extremePopup->InnerRect);
    float extremeRight = extremeSlider.x;
    for (float x = extremeSlider.x; x < extremePopup->InnerRect.Max.x; x += 2) {
        io.AddMousePosEvent(x, extremeSlider.y);
        frame();
        if (ImGui::GetCurrentContext()->HoveredId == extremeId) extremeRight = x;
    }
    click(ImVec2(extremeRight, extremeSlider.y));
    click(findItem(extremePopup->GetID("OK"), extremePopup->InnerRect));
    check(receive().find("1.7976931348623157e+308") != std::string::npos,
          "Extreme finite float range did not reach its upper endpoint.");
    requestInput("choices", "input.choice", R"({"choices":["Alpha","Beta"],"multiple":true})");
    frame();
    frame();
    auto* popup = ImGui::FindWindowByName("Macro input");
    const auto combo = findItem(popup->GetID("Selection"), popup->InnerRect);
    click(combo);
    frame();
    auto* list = ImGui::GetCurrentContext()->OpenPopupStack.back().Window;
    check(list != nullptr, "Choice combo did not open.");
    const int first = 0;
    const int second = 1;
    const auto firstId = ImHashStr("##option", 0, ImHashData(&first, sizeof(first), list->IDStack.back()));
    const auto secondId = ImHashStr("##option", 0, ImHashData(&second, sizeof(second), list->IDStack.back()));
    click(findItem(firstId, list->InnerRect));
    click(findItem(secondId, list->InnerRect));
    io.AddKeyEvent(ImGuiKey_Escape, true);
    frame();
    io.AddKeyEvent(ImGuiKey_Escape, false);
    frame();
    click(findItem(popup->GetID("OK"), popup->InnerRect));
    check(receive().find(R"("result":["Alpha","Beta"])") != std::string::npos,
          "Multi-choice dialog did not return both selected choices.");
    requestInput("layer", "input.layers", R"({"multiple":false})");
    frame();
    frame();
    popup = ImGui::FindWindowByName("Macro input");
    click(findItem(popup->GetID("OK"), popup->InnerRect));
    check(receive().find(grid.GetActiveLayer().GetIdentity()->value) != std::string::npos,
          "Layer dialog did not return the layer ID.");
    request("cancel", false);
    frame();
    io.AddKeyEvent(ImGuiKey_Escape, true);
    frame();
    io.AddKeyEvent(ImGuiKey_Escape, false);
    frame();
    check(receive().find("\"code\":\"cancelled\"") != std::string::npos,
          "Escape did not cancel the input dialog.");
    request("stop", false);
    frame();
    host.Stop();
    frame();
    check(ImGui::GetCurrentContext()->OpenPopupStack.empty(), "Stopping left the input dialog open.");
}

void testPathPicker() {
    TemporaryDirectory temporary;
    std::ofstream(temporary.path / "macro##file.PY") << "# fixture\n";
    const ImGuiSession imgui;
    const MockFileDialogTextures textures;
    UIManager ui(GridOptions{1000, 0.0, 43});
    std::string path = (temporary.path / "macro##file.PY").string();
    bool directory = false;
    bool allowNew = false;
    bool nested = false;
    bool openParent = false;
    bool renderInput = true;
    bool changed = false;
    auto frame = [&] {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(20, 20), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(600, 300), ImGuiCond_Always);
        ImGui::Begin("Path picker test");
        if (nested) {
            if (openParent) {
                ImGui::OpenPopup("Parent picker");
                openParent = false;
            }
            if (ImGui::BeginPopupModal("Parent picker")) {
                if (renderInput) changed |= UIManagerTestAccess::pathInput(ui, path, directory, allowNew, ".py");
                ImGui::EndPopup();
            }
        } else {
            if (renderInput) changed |= UIManagerTestAccess::pathInput(ui, path, directory, allowNew, ".py");
        }
        ImGui::End();
        ImGui::Render();
    };
    const FileDialogInteraction picker{frame};
    auto openPicker = [&] {
        frame();
        auto* window = ImGui::FindWindowByName(nested ? "Parent picker" : "Path picker test");
        check(window != nullptr, "Path input window is missing.");
        const auto seed = window->GetID("Path");
        const auto id = ImHashStr("...", 0, seed);
        picker.click(picker.find(window, id));
        frame();
        check(ImGui::GetCurrentContext()->OpenPopupStack.Size == (nested ? 3 : 2),
              "Path wrapper and upstream picker did not open at the expected popup levels.");
    };
    openPicker();
    picker.row(1); // images, macro##file.PY
    path.clear();
    picker.button(picker.top(), "Open");
    check(changed && path == (temporary.path / "macro##file.PY").string(),
          "File selection lost ## or rejected an uppercase extension.");

        path = (temporary.path / "images" / "unsupported.xyz").string();
        changed = false;
        openPicker();
        picker.row(1); // broken.png, unsupported.xyz, white raster##1.PPM
        picker.button(picker.top(), "Open");
        check(!changed && path == (temporary.path / "images" / "unsupported.xyz").string() &&
            ImGui::GetCurrentContext()->OpenPopupStack.Size == 1,
            "A file with the wrong extension was accepted or closed the wrapper.");
        picker.button(picker.top(), "Cancel");

    path = temporary.path.string();
    directory = true;
    changed = false;
    openPicker();
    picker.row(0); // images
    picker.button(picker.top(), "Open");
    check(changed && path == (temporary.path / "images").string(), "Folder selection did not update the path.");

    path = (temporary.path / "new-environment").string();
    allowNew = true;
    changed = false;
    openPicker();
    picker.row(0); // images
    picker.button(picker.top(), "Open");
    check(ImGui::GetCurrentContext()->OpenPopupStack.Size == 1,
          "Choosing the parent folder should leave the new-folder wrapper open.");
    picker.button(picker.top(), "Select folder");
    check(changed && path == (temporary.path / "images" / "new-environment").string(),
          "Changing the parent folder lost the proposed new directory name.");
    check(!std::filesystem::exists(path), "Path picker unexpectedly created a folder.");

    const auto beforeCancel = path;
    changed = false;
    openPicker();
    picker.button(picker.top(), "Cancel");
    check(!changed && path == beforeCancel && ImGui::GetCurrentContext()->OpenPopupStack.empty(),
          "Cancelling the upstream picker changed the path or left a popup open.");

    nested = true;
    openParent = true;
    openPicker();
    picker.button(picker.top(), "Cancel");
    check(ImGui::GetCurrentContext()->OpenPopupStack.Size == 1 && path == beforeCancel,
          "Cancelling the nested picker closed its parent or changed the path.");
    openPicker();
    renderInput = false;
    frame();
    check(ImGui::GetCurrentContext()->OpenPopupStack.Size == 1,
          "A path picker whose input stopped rendering left orphaned popups.");
    renderInput = true;
    openPicker();
    picker.button(picker.top(), "Cancel");
    check(ImGui::GetCurrentContext()->OpenPopupStack.Size == 1,
          "The singleton picker was not reusable after its input disappeared.");
}

void testMacroSetup() {
    TemporaryDirectory temporary;
    check(setenv("XDG_CONFIG_HOME", temporary.path.c_str(), 1) == 0,
          "Could not configure temporary settings directory.");
    const auto environment = temporary.path / "environment";
    const pid_t child = fork();
    check(child >= 0, "Could not start Python environment fixture.");
    if (child == 0) {
        execl("/usr/bin/python3", "/usr/bin/python3", "-m", "venv", "--without-pip",
              environment.c_str(), static_cast<char*>(nullptr));
        _exit(127);
    }
    int status = 0;
    check(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0,
          "Could not create Python environment fixture.");
    const auto python = environment / "bin/python";
    const auto macro = temporary.path / "macro.py";
    std::ofstream(macro) << "# test macro\n";
    std::filesystem::path site;
    for (const auto& entry : std::filesystem::directory_iterator(environment / "lib")) {
        const auto candidate = entry.path() / "site-packages";
        if (std::filesystem::is_directory(candidate)) site = candidate;
    }
    check(!site.empty(), "Could not locate environment site-packages.");
    std::ofstream(site / "oswald.py") << "__version__ = 'old'\ndef connect(): pass\n";
    const ImGuiSession imgui;
    UIManager ui(GridOptions{1000, 0.0, 43});
    ImGui::NewFrame();
    ImGui::Begin("Python settings test");
    UIManagerTestAccess::renderPythonSettings(ui);
    ImGui::End();
    ImGui::Render();
    UIManagerTestAccess::configureMacro(ui, python, macro);
    auto awaitSetup = [&] {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (ui.IsManagedMacroActive() && std::chrono::steady_clock::now() < deadline) {
            UIManagerTestAccess::pollMacro(ui);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        check(!ui.IsManagedMacroActive(), "Python setup did not finish.");
    };

    UIManagerTestAccess::startMacroSetup(ui, false);
    awaitSetup();
    check(UIManagerTestAccess::macroInstallOffered(ui), "Incompatible client did not offer installation.");
    check(UIManagerTestAccess::macroOutput(ui).find("incompatible") != std::string::npos,
          "Client check did not explain the error.");

    const auto failingPython = temporary.path / "python ' failing";
    std::ofstream(failingPython) << "#!/bin/sh\necho 'pip unavailable' >&2\nexit 7\n";
    std::filesystem::permissions(failingPython, std::filesystem::perms::owner_exec,
                                 std::filesystem::perm_options::add);
    UIManagerTestAccess::configureMacro(ui, failingPython, macro);
    UIManagerTestAccess::startMacroSetup(ui, true);
    awaitSetup();
    check(UIManagerTestAccess::macroInstallOffered(ui), "Failed installation did not offer retry.");
    check(UIManagerTestAccess::macroOutput(ui).find("pip unavailable") != std::string::npos,
          "Installation failure output was not displayed.");
    check(UIManagerTestAccess::macroSummary(ui).find("failed") != std::string::npos,
          "Installation failure was not reported.");
    check(UIManagerTestAccess::macroCommand(ui).find("'\\''") != std::string::npos,
          "Install command did not quote the interpreter path.");

    std::ofstream(site / "oswald.py") << "__version__ = '1.0.0'\ndef connect(): pass\n";
    UIManagerTestAccess::configureMacro(ui, python, macro);
    UIManagerTestAccess::startMacroSetup(ui, false);
    awaitSetup();
    check(!UIManagerTestAccess::macroInstallOffered(ui), "Compatible client still offered installation.");
    check(UIManagerTestAccess::macroSummary(ui).find("ready") != std::string::npos,
          "Compatible client was not reported ready.");
    UIManagerTestAccess::environmentAction(ui, "inspect");
    awaitSetup();
    check(UIManagerTestAccess::macroSummary(ui).find("saved") != std::string::npos,
          "Validated Python environment setting was not saved.");
    UIManager restored(GridOptions{1000, 0.0, 43});
    check(UIManagerTestAccess::macroInterpreter(restored) == python.string(),
          "Python environment setting was not restored.");
    UIManagerTestAccess::configureMacro(ui, "/usr/bin/python3", macro);
    UIManagerTestAccess::environmentAction(ui, "inspect");
    awaitSetup();
    UIManager restoredAfterFailure(GridOptions{1000, 0.0, 43});
    check(UIManagerTestAccess::macroInterpreter(restoredAfterFailure) == python.string(),
          "Invalid system Python replaced the saved environment.");
}

std::unique_ptr<GLFWwindow, decltype(&glfwDestroyWindow)> createTestWindow() {
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    std::unique_ptr<GLFWwindow, decltype(&glfwDestroyWindow)> window(
        glfwCreateWindow(256, 256, "Oswald dialog test", nullptr, nullptr), glfwDestroyWindow);
    check(window != nullptr, "Cannot create UI test OpenGL context.");
    glfwMakeContextCurrent(window.get());
    check(gladLoadGL(glfwGetProcAddress) != 0 && GLAD_GL_VERSION_4_5,
          "UI test requires OpenGL 4.5.");
    return window;
}

void testColorMapStopCapacity() {
    const GlfwSession glfw;
    const auto window = createTestWindow();
    const ImGuiSession imgui;
    const TemporaryDirectory temporary;
    const auto colorMaps = temporary.path / "colormaps";
    std::filesystem::create_directory(colorMaps);
    const auto shippedMaps = std::filesystem::path(OSWALD_RESOURCE_DIR) / "assets/colormaps";
    std::filesystem::copy_file(shippedMaps / "default.map", colorMaps / "default.map");
    std::filesystem::copy_file(shippedMaps / "grayscale.map", colorMaps / "grayscale.map");
    const auto writeMap = [&](const char* name, int count) {
        std::vector<glm::vec4> stops;
        for (int i = 0; i < count; ++i) {
            const float p = static_cast<float>(i) / static_cast<float>(count - 1);
            stops.emplace_back(i == count - 1 ? 32767.0F : -32767.0F + p * 65534.0F,
                               p, 1.0F - p, p * 0.5F);
        }
        ColorMap::Create(std::move(stops)).Save(colorMaps / name);
    };
    writeMap("many.map", 50);
    writeMap("maximum.map", 64);
    writeMap("too-many.map", 65);

    SphericalGrid grid({1000, 0.0, 42});
    GlobeRenderer renderer(std::filesystem::path(OSWALD_RESOURCE_DIR) / "shaders");
    renderer.UploadGrid(*grid.GetSnapshot());
    const auto translucentRed = ColorMap::Create(
        {{-32767, 1, 0, 0}, {32767, 1, 0, 0}}, {{-32767, 0.25F}, {32767, 0.25F}});
    const auto opaqueBlue = ColorMap::Create({{-32767, 0, 0, 1}, {32767, 0, 0, 1}});
    renderer.SetColorMap(translucentRed);
    renderer.SetGraticuleEnabled(false);
    renderer.SetEquirectangular(true);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    renderer.Draw(256, 256);
    std::array<unsigned char, 4> pixel{};
    glReadPixels(128, 128, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel.data());
    check(std::abs(static_cast<int>(pixel[0]) - 64) <= 2 && pixel[1] == 0 && pixel[2] == 0,
          "Transparent colour map did not blend over the globe background.");
    const auto count = grid.GetSnapshot()->GetVertices().size();
    ElevationLayer base("Base", "base.map", "base.map", std::vector<float>(count, 0));
    ElevationLayer top("Top", "top.map", "top.map", std::vector<float>(count, 0));
    renderer.SetLayerStack({GlobeRenderLayer(top, translucentRed, translucentRed),
                            GlobeRenderLayer(base, opaqueBlue, opaqueBlue)});
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    renderer.Draw(256, 256);
    glReadPixels(128, 128, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel.data());
    check(std::abs(static_cast<int>(pixel[0]) - 64) <= 2 &&
          std::abs(static_cast<int>(pixel[2]) - 191) <= 2,
          "Transparent upper colour map did not blend with the lower layer.");
    {
        ComputeContext compute;
        std::vector<float> elevations(count, 0), selection(count, 1);
        const auto sampled = compute.SampleExport(grid.GetSnapshot(), elevations, selection, 64, 32,
            &translucentRed, nullptr, std::filesystem::path(OSWALD_RESOURCE_DIR) / "shaders/compute");
        check(sampled.rgb.size() == 64 * 32 &&
              std::all_of(sampled.rgb.begin(), sampled.rgb.end(),
                  [](std::uint32_t color) { return color == 0x40ff0000u; }),
              "GPU export did not preserve colour-map opacity.");
        const auto shaderDirectory = std::filesystem::path(OSWALD_RESOURCE_DIR) / "shaders/compute";
        const auto cpuPath = temporary.path / "cpu-alpha.png";
        const auto gpuPath = temporary.path / "gpu-alpha.png";
        ElevationRaster::ExportImage(cpuPath, grid, translucentRed, nullptr, 64, 32);
        ElevationRaster::ExportImage(gpuPath, grid, translucentRed, nullptr, 64, 32,
                                     compute, shaderDirectory);
        std::ifstream cpu(cpuPath, std::ios::binary), gpu(gpuPath, std::ios::binary);
        check(cpu && gpu &&
              std::string(std::istreambuf_iterator<char>(cpu), {}) ==
                  std::string(std::istreambuf_iterator<char>(gpu), {}),
              "CPU and GPU transparent image exports differ.");
        const auto varying = ColorMap::Create(
            {{-32767, 1, 0, 0}, {10000, 0, 1, 0}, {32767, 0, 0, 1}},
            {{-20000, 0.1F}, {5000, 0.8F}, {30000, 0.4F}});
        for (std::size_t i = 0; i < count; ++i) {
            elevations[i] = -30000.0F + static_cast<float>(i % 61) * 1000.0F;
            selection[i] = static_cast<float>(i % 5) * 0.25F;
        }
        const auto selected = std::make_shared<SphericalGridSnapshot>(
            *grid.GetSnapshot(), elevations, selection, true);
        const auto varied = compute.SampleExport(selected, elevations, selection, 64, 32,
                                                  &varying, &translucentRed, shaderDirectory);
        const double pi = std::acos(-1.0);
        for (int y = 0; y < 32; ++y) {
            const double latitude = pi * (0.5 - (y + 0.5) / 32);
            for (int x = 0; x < 64; ++x) {
                const double longitude = 2 * pi * ((x + 0.5) / 64 - 0.5);
                const auto site = selected->FindNearest({std::cos(latitude) * std::cos(longitude),
                                                         std::cos(latitude) * std::sin(longitude),
                                                         std::sin(latitude)});
                const auto expected = glm::mix(translucentRed.SampleRgba(elevations[site]),
                                               varying.SampleRgba(elevations[site]), selection[site]);
                const auto actual = varied.rgb[static_cast<std::size_t>(y) * 64 + x];
                for (int channel = 0; channel < 4; ++channel) {
                    const int shift = channel == 3 ? 24 : 16 - channel * 8;
                    const int value = static_cast<int>((actual >> shift) & 255);
                    check(std::abs(value - static_cast<int>(std::lround(expected[channel] * 255))) <= 1,
                          "GPU colour or alpha interpolation differed from CPU sampling.");
                }
            }
        }
    }
    UIManager ui(grid.GetSnapshot()->GetOptions(), colorMaps);
    {
        ImGradientHDRState widget{};
        ImGradientHDRTemporaryState temporaryState;
        for (int i = 0; i < 8; ++i) {
            const float p = static_cast<float>(i) / 16.0F;
            check(widget.AddColorMarker(p, {p, p, p}, 1.0F) && widget.AddAlphaMarker(p, p),
                  "Could not initialize widget stops.");
        }
        ImVec2 origin;
        float width = 0;
        const auto frame = [&] {
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(20, 20), ImGuiCond_Always);
            ImGui::SetNextWindowSize(ImVec2(800, 200), ImGuiCond_Always);
            ImGui::Begin("Gradient capacity test");
            origin = ImGui::GetCursorScreenPos();
            width = ImGui::GetContentRegionAvail().x - 10.0F;
            ImGradientHDR(123, widget, temporaryState);
            ImGui::End();
            ImGui::Render();
        };
        frame();
        const auto click = [&](float y) {
            auto& io = ImGui::GetIO();
            io.AddMousePosEvent(origin.x + width * 0.75F, origin.y + y);
            frame();
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
            frame();
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
            frame();
        };
        click(5.0F);
        click(50.0F);
        check(widget.AlphaCount == 9 && widget.ColorCount == 9,
              "The gradient widget did not accept colour and alpha clicks beyond eight stops: " +
              std::to_string(widget.ColorCount) + " colours, " +
              std::to_string(widget.AlphaCount) + " alphas.");
    }
    UIManagerTestAccess::loadColorMapEditor(ui, "many.map");
    auto& state = UIManagerTestAccess::gradientState(ui);
    check(MarkerMax == 64 && state.ColorCount == 50 && state.AlphaCount == 2,
          "Editor did not preserve all 50 colours and independent alpha capacity.");
    for (int i = 0; i < 62; ++i) {
        const float p = static_cast<float>(i + 1) / 63.0F;
        check(state.AddAlphaMarker(p, p), "Could not add an alpha stop within the capacity.");
    }
    check(state.AlphaCount == 64 && !state.AddAlphaMarker(0.5F, 0.5F),
          "Alpha stop capacity was not enforced at 64.");
    for (int i = 0; i < 14; ++i) {
        const float p = (static_cast<float>(i) + 0.5F) / 50.0F;
        check(state.AddColorMarker(p, {p, 1.0F - p, 0.5F}, 1.0F),
              "Could not add a colour stop within the capacity.");
    }
    check(state.ColorCount == 64 && !state.AddColorMarker(0.5F, {1, 1, 1}, 1),
          "Colour stop capacity was not enforced at 64.");

    UIManagerTestAccess::loadColorMapEditor(ui, "maximum.map");
    check(state.ColorCount == 64 && state.AlphaCount == 2,
          "A maximum-size map did not load completely.");
    for (int i = 0; i < 62; ++i) {
        const float p = static_cast<float>(i + 1) / 63.0F;
        check(state.AddAlphaMarker(p, p), "Could not add an alpha marker.");
    }
    check(UIManagerTestAccess::saveColorMapEditor(ui, grid, renderer),
          "Saving a 64-stop colour map failed: " + UIManagerTestAccess::legendError(ui));
    UIManagerTestAccess::loadColorMapEditor(ui, "maximum.map");
    check(state.ColorCount == 64 && state.AlphaCount == 64,
          "Saving and reloading a maximum-size map discarded stops.");
    try {
        UIManagerTestAccess::loadColorMapEditor(ui, "too-many.map");
        throw std::runtime_error("An oversized map was accepted.");
    } catch (const std::runtime_error& error) {
        check(std::string_view(error.what()).find("at most 64") != std::string_view::npos,
              "Oversized map did not report the editor limit.");
    }
    check(state.ColorCount == 64 && state.AlphaCount == 64,
          "Rejecting an oversized map changed the current editor state.");
    const auto closeMap = ColorMap::Create({
        {-32767.0F, 0, 0, 0}, {0, 0.1F, 0.2F, 0.3F},
        {0.0001F, 0.2F, 0.3F, 0.4F}, {32767.0F, 1, 1, 1}});
    closeMap.Save(colorMaps / "close.map");
    try {
        UIManagerTestAccess::loadColorMapEditor(ui, "close.map");
        throw std::runtime_error("A map with unrepresentable stop positions was accepted.");
    } catch (const std::runtime_error& error) {
        check(std::string_view(error.what()).find("too close") != std::string_view::npos,
              "Unrepresentable stop positions were not reported.");
    }
    check(state.ColorCount == 64, "Rejecting close stops changed the current editor state.");

    UIManagerTestAccess::loadColorMapEditor(ui, "many.map");
    const auto original = ColorMap::Load(colorMaps / "many.map");
    check(UIManagerTestAccess::saveColorMapEditor(ui, grid, renderer),
          "Saving a 50-stop colour map failed: " + UIManagerTestAccess::legendError(ui));
    const auto saved = ColorMap::Load(colorMaps / "many.map");
    check(saved.GetStops().size() == 50, "Saving a colour map discarded stops.");
    for (std::size_t i = 0; i < saved.GetStops().size(); ++i) {
        for (glm::length_t j = 0; j < 4; ++j) {
            const float tolerance = j == 0 ? 0.01F : 0.00001F;
            check(std::abs(saved.GetStops()[i][j] - original.GetStops()[i][j]) < tolerance,
                  "Saving a 50-stop colour map changed a stop.");
        }
    }
    const auto alphaMap = ColorMap::Create(
        {{-32767, 1, 0, 0}, {32767, 0, 0, 1}},
        {{-20000, 0.1F}, {5000, 0.8F}, {30000, 0.4F}});
    alphaMap.Save(colorMaps / "independent.map");
    UIManagerTestAccess::loadColorMapEditor(ui, "independent.map");
    check(state.ColorCount == 2 && state.AlphaCount == 3,
          "The editor did not restore independent alpha markers.");
    check(UIManagerTestAccess::saveColorMapEditor(ui, grid, renderer),
          "Saving independent alpha markers failed: " + UIManagerTestAccess::legendError(ui));
    const auto alphaSaved = ColorMap::Load(colorMaps / "independent.map");
    check(alphaSaved.GetAlphaStops().size() == 3, "Saving discarded alpha markers.");
    for (std::size_t i = 0; i < alphaSaved.GetAlphaStops().size(); ++i) {
        check(std::abs(alphaSaved.GetAlphaStops()[i].x - alphaMap.GetAlphaStops()[i].x) < 0.01F &&
              std::abs(alphaSaved.GetAlphaStops()[i].y - alphaMap.GetAlphaStops()[i].y) < 0.00001F,
              "Saving changed an alpha marker.");
    }
    state.Alphas[1].Position = state.Alphas[0].Position;
    check(!UIManagerTestAccess::saveColorMapEditor(ui, grid, renderer),
          "Invalid alpha positions were accepted by Save.");
    check(ColorMap::Load(colorMaps / "independent.map").GetAlphaStops().size() == 3,
          "Failed alpha save overwrote the existing colour map.");
}

void testMemoryStatusBarWithDriver() {
    const GlfwSession glfw;
    const auto window = createTestWindow();
    const ImGuiSession imgui;
    GlobeRenderer renderer(std::filesystem::path(OSWALD_RESOURCE_DIR) / "shaders");
    const SphericalGridSnapshot small({1000, 0.0, 42});
    const SphericalGridSnapshot large({2000, 0.0, 42});
    renderer.UploadGrid(small);

    class ResizeCommand final : public UndoableCommand {
    public:
        ResizeCommand(GlobeRenderer& renderer, const SphericalGridSnapshot& before,
                      const SphericalGridSnapshot& after)
            : renderer_(renderer), before_(before), after_(after) {}
        void redo() override { renderer_.UploadGrid(after_); }
        void undo() override { renderer_.UploadGrid(before_); }

    private:
        GlobeRenderer& renderer_;
        const SphericalGridSnapshot& before_;
        const SphericalGridSnapshot& after_;
    };

    UndoStack history;
    MemoryStatusBar statusBar;
    const auto render = [&] { return renderMemoryStatusBar(statusBar, history, &renderer); };
    const auto text = render();
    const auto gpuPosition = text.find("GPU VRAM: ");
    check(gpuPosition != std::string::npos, "Expected a GPU memory readout.");
    GLint total = 0;
    GLint available = -1;
    if (GLAD_GL_NVX_gpu_memory_info) {
        glGetIntegerv(GL_GPU_MEMORY_INFO_DEDICATED_VIDMEM_NVX, &total);
        glGetIntegerv(GL_GPU_MEMORY_INFO_CURRENT_AVAILABLE_VIDMEM_NVX, &available);
    }
    if (total > 0 && available >= 0 && available <= total) {
        const auto gpuText = std::string_view(text).substr(gpuPosition);
        check(gpuText.find(" / ") != std::string_view::npos &&
              gpuText.find(" MiB") != std::string_view::npos,
              "Expected numeric used and total GPU memory readings.");
    } else {
        check(text.find("GPU VRAM: unavailable") != std::string::npos,
              "Expected unavailable VRAM indication for unsupported counters.");
    }

    const auto terrainMiB = [](const std::string& labels) {
        constexpr std::string_view prefix = "Terrain buffers: ";
        const auto pos = labels.find(prefix);
        check(pos != std::string::npos, "Expected a terrain buffer readout.");
        return std::stod(labels.substr(pos + prefix.size()));
    };
    const auto pointCount = [](const std::string& labels) {
        constexpr std::string_view prefix = "Data points: ";
        const auto pos = labels.find(prefix);
        check(pos != std::string::npos, "Expected a data point count readout.");
        return std::stoull(labels.substr(pos + prefix.size()));
    };
    const auto smallMiB = terrainMiB(text);
    check(smallMiB > 0.0 && pointCount(text) == small.GetVertices().size(),
          "A loaded terrain must report buffer allocations and its data point count.");
    history.Execute(std::make_unique<ResizeCommand>(renderer, small, large));
    const auto edited = render();
    check(terrainMiB(edited) > smallMiB &&
          pointCount(edited) == large.GetVertices().size() &&
          edited.find("Undo: 1 / Redo: 0") != std::string::npos,
          "A larger mesh and new undo entry must be reflected without waiting.");
    check(history.Undo() && terrainMiB(render()) == smallMiB &&
          pointCount(render()) == small.GetVertices().size(),
          "Undo must immediately reflect the smaller mesh.");
    check(render().find("Undo: 0 / Redo: 1") != std::string::npos,
          "Undo must immediately expose the redo entry.");
    check(history.Redo() && terrainMiB(render()) == terrainMiB(edited) &&
          pointCount(render()) == large.GetVertices().size(),
          "Redo must immediately reflect the larger mesh.");
    renderer.UploadGrid(small);
    history.Clear();
    const auto cleared = render();
    check(terrainMiB(cleared) == smallMiB && cleared.find("Undo: 0 / Redo: 0") != std::string::npos,
          "Replacing the grid and clearing history must refresh the bar immediately.");
    renderer.UploadGrid(large);
    history.Clear();
    check(terrainMiB(render()) == terrainMiB(edited),
          "Grid replacement must refresh the bar even if history was already empty.");
}

void testLayerCardBorders() {
    const GlfwSession glfw;
    const auto window = createTestWindow();
    GlobeRenderer renderer(std::filesystem::path(OSWALD_RESOURCE_DIR) / "shaders");
    SphericalGrid grid({1000, 0.0, 42});
    renderer.UploadGrid(*grid.GetSnapshot());
    grid.AddElevationLayer("Top", "default.map", "grayscale.map");
    UIManager ui(grid.GetSnapshot()->GetOptions(),
                 std::filesystem::path(OSWALD_RESOURCE_DIR) / "assets/colormaps");
    const ImGuiSession imgui;
    ImGui::GetStyle().Colors[ImGuiCol_TextDisabled] = ImVec4(0.82F, 0.63F, 0.24F, 1.0F);
    ImGui::GetStyle().Colors[ImGuiCol_Text] = ImVec4(0.70F, 0.87F, 0.91F, 1.0F);
    const auto borderColor = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    const auto activeColor = ImGui::GetColorU32(ImVec4(1, 1, 1, 1));
    float width = 500.0F;
    const auto frame = [&] {
        ImGui::NewFrame();
        ImGui::SetNextWindowSize(ImVec2(width, 420.0F), ImGuiCond_Always);
        UIManagerTestAccess::renderLayers(ui, grid, renderer);
        ImGui::Render();
    };

    for (const float panelWidth : {500.0F, 300.0F}) {
        width = panelWidth;
        ImGui::GetIO().AddMousePosEvent(-1.0F, -1.0F);
        frame();
        frame();
        auto* panel = ImGui::FindWindowByName("Layers");
        check(panel && panel->Active, "Layer panel is not visible.");
        float left = std::numeric_limits<float>::max();
        float right = std::numeric_limits<float>::lowest();
        std::vector<float> ys;
        for (const auto& vertex : panel->DrawList->VtxBuffer) {
            if (vertex.col == borderColor || vertex.col == activeColor) {
                left = std::min(left, vertex.pos.x);
                right = std::max(right, vertex.pos.x);
                ys.push_back(vertex.pos.y);
            }
        }
        check(right - left > panelWidth - 40.0F,
              "Layer borders do not span the available panel width.");
        std::sort(ys.begin(), ys.end());
        std::vector<std::pair<float, float>> edges;
        for (float y : ys) {
            if (edges.empty() || y - edges.back().second > ImGui::GetFontSize() * 2.0F) {
                edges.emplace_back(y, y);
            } else {
                edges.back().second = y;
            }
        }
        check(edges.size() == 3 && edges[0].second < edges[1].first &&
                  edges[1].first < edges[1].second && edges[1].second < edges[2].first,
              "Layer cards do not have separate enclosing borders.");

        const auto titleId = ImHashStr("##layer", 0, panel->GetID(0));
        bool foundTitle = false;
        for (float y = edges[0].second + 2.0F; y < edges[1].first; y += 2.0F) {
            ImGui::GetIO().AddMousePosEvent(right - 10.0F, y);
            frame();
            if (ImGui::GetCurrentContext()->HoveredId == titleId) {
                foundTitle = true;
                break;
            }
        }
        check(foundTitle, "Layer title does not extend inside the card's right border.");
        const auto hasBorder = [&](ImU32 color, float top, float bottom) {
            return std::ranges::any_of(panel->DrawList->VtxBuffer,
                [&](const ImDrawVert& vertex) {
                    return vertex.col == color && vertex.pos.x < left + 6.0F &&
                           vertex.pos.y > top && vertex.pos.y < bottom;
                });
        };
        check(hasBorder(activeColor, edges[0].first - 2.0F, edges[1].first) &&
                  hasBorder(borderColor, edges[1].second, edges[2].second + 2.0F) &&
                  !hasBorder(activeColor, edges[1].second, edges[2].second + 2.0F),
              "Only the active layer must have a white border.");
        grid.SetActiveLayer("Elevation");
        frame();
        check(hasBorder(borderColor, edges[0].first - 2.0F, edges[1].first) &&
                  hasBorder(activeColor, edges[1].second, edges[2].second + 2.0F),
              "White border did not follow the active layer.");
        grid.DeactivateActiveLayer();
        frame();
        check(hasBorder(borderColor, edges[0].first - 2.0F, edges[1].first) &&
                  hasBorder(borderColor, edges[1].second, edges[2].second + 2.0F) &&
                  !hasBorder(activeColor, edges[0].first - 2.0F, edges[2].second + 2.0F),
              "A layer retained the active border when no layer was active.");
        grid.SetActiveLayer("Top");
        frame();

        ImGui::GetIO().AddMousePosEvent(right - 3.0F, edges[1].first - 3.0F);
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
        frame();
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, false);
        frame();
        const auto& popups = ImGui::GetCurrentContext()->OpenPopupStack;
        check(!popups.empty() && popups.back().PopupId == panel->GetID("Layer Operations"),
              "Right-clicking within the layer border did not open its context menu.");
        ImGui::ClosePopupsOverWindow(nullptr, false);
        frame();
    }
}

void testLayerNames() {
    const GlfwSession glfw;
    const auto window = createTestWindow();
    GlobeRenderer renderer(std::filesystem::path(OSWALD_RESOURCE_DIR) / "shaders");
    SphericalGrid grid({1000, 0.0, 42});
    renderer.UploadGrid(*grid.GetSnapshot());
    auto& top = grid.AddElevationLayer("Top", "default.map", "grayscale.map");
    UIManager ui(grid.GetSnapshot()->GetOptions(),
                 std::filesystem::path(OSWALD_RESOURCE_DIR) / "assets/colormaps");
    const ImGuiSession imgui;
    auto& io = ImGui::GetIO();
    std::string logged;
    bool capture = false;
    io.ClipboardUserData = &logged;
    io.SetClipboardTextFn = [](void* data, const char* text) {
        *static_cast<std::string*>(data) = text;
    };
    const auto frame = [&] {
        ImGui::NewFrame();
        if (capture) ImGui::LogToClipboard();
        ImGui::SetNextWindowSize(ImVec2(500.0F, 420.0F), ImGuiCond_Always);
        UIManagerTestAccess::renderLayers(ui, grid, renderer);
        ImGui::Render();
    };
    const auto key = [&](ImGuiKey code) {
        io.AddKeyEvent(code, true);
        frame();
        io.AddKeyEvent(code, false);
        frame();
    };
    const auto locate = [&](ImGuiWindow* panel, ImGuiID id) {
        for (float y = panel->InnerRect.Min.y + 3; y < panel->InnerRect.Max.y; y += 4) {
            for (float x = panel->InnerRect.Min.x + 4; x < panel->InnerRect.Max.x; x += 6) {
                io.AddMousePosEvent(x, y);
                frame();
                if (ImGui::GetCurrentContext()->HoveredId == id) {
                    return ImVec2(x, y);
                }
            }
        }
        throw std::runtime_error("Layer name test could not locate a control.");
    };
    const auto click = [&](ImVec2 point) {
        io.AddMousePosEvent(point.x, point.y);
        frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
    };
    const auto replaceText = [&](const char* text) {
        io.AddKeyEvent(ImGuiMod_Ctrl, true);
        key(ImGuiKey_A);
        io.AddKeyEvent(ImGuiMod_Ctrl, false);
        io.AddInputCharactersUTF8(text);
        frame();
    };
    frame();
    frame();
    auto* panel = ImGui::FindWindowByName("Layers");
    check(panel && panel->Active, "Layer panel is not visible.");
    auto point = locate(panel, ImHashStr("##layer", 0, panel->GetID(0)));
    click(point);
    click(point);
    frame();
    check(ImGui::GetCurrentContext()->ActiveId ==
              ImHashStr("##LayerName", 0, panel->GetID(0)),
          "Double-click did not focus the inline name editor.");
    replaceText("Terrain");
    check(top.GetName() == "Top", "Inline rename committed before focus was lost.");
    key(ImGuiKey_Enter);
    check(top.GetName() == "Terrain" && UIManagerTestAccess::layerSelected(ui, "Terrain") &&
              UIManagerTestAccess::layerAnchor(ui) == "Terrain",
          "Inline rename did not update the layer and selection references.");

    UIManagerTestAccess::openLayerProperties(ui, top);
    frame();
    frame();
    auto* properties = ImGui::FindWindowByName("Layer Properties");
    check(properties && properties->Active, "Layer properties did not open.");
    check(UIManagerTestAccess::propertiesName(ui) == "Terrain",
          "Properties did not display the name committed inline.");
    point = locate(properties, properties->GetID("Layer Name"));
    point.x += 20.0F;
    point.y += 5.0F;
    click(point);
    replaceText("Mountains");
    check(top.GetName() == "Terrain", "Properties rename committed before focus was lost.");
    frame();
    capture = true;
    frame();
    capture = false;
    check(logged.find("Mountains") != std::string::npos &&
              logged.find("Terrain") == std::string::npos,
          "Layer list did not show the name being edited in properties.");
    key(ImGuiKey_Enter);
    check(top.GetName() == "Mountains" &&
              UIManagerTestAccess::layerSelected(ui, "Mountains") &&
              UIManagerTestAccess::layerAnchor(ui) == "Mountains",
          "Properties rename did not update the layer and selection references.");
    click(point);
    replaceText("Elevation");
    key(ImGuiKey_Enter);
    check(top.GetName() == "Mountains" && !UIManagerTestAccess::layerError(ui).empty(),
          "Duplicate name was not rejected and reported.");
    frame();
    check(UIManagerTestAccess::propertiesName(ui) == "Mountains",
          "Rejected name was not restored in properties.");
    point = locate(properties, properties->GetID("Close"));
    click(point);
    check(ImGui::GetCurrentContext()->OpenPopupStack.empty(),
          "Layer properties did not close.");
    frame();
    point = locate(panel, ImHashStr("##layer", 0, panel->GetID(0)));
    click(point);
    click(point);
    frame();
    check(ImGui::GetCurrentContext()->ActiveId ==
              ImHashStr("##LayerName", 0, panel->GetID(0)),
          "Renamed layer could not be edited inline.");
    io.AddKeyEvent(ImGuiMod_Ctrl, true);
    key(ImGuiKey_A);
    io.AddKeyEvent(ImGuiMod_Ctrl, false);
    io.AddInputCharactersUTF8("Summit");
    frame();
    click(ImVec2(panel->Pos.x + 10.0F, panel->Pos.y + 10.0F));
    check(top.GetName() == "Summit", "Inline name did not commit on focus loss.");
    UIManagerTestAccess::openLayerProperties(ui, top);
    frame();
    frame();
    check(ImGui::FindWindowByName("Layer Properties")->Active,
          "Properties could not reopen after an inline rename.");
    check(UIManagerTestAccess::propertiesName(ui) == "Summit",
          "Properties name did not reflect the latest inline rename.");
    const std::string longName = std::string(150, 'a') + "##tail";
    grid.RenameLayer("Summit", longName);
    frame();
    check(UIManagerTestAccess::propertiesName(ui) == longName,
          "Properties truncated or retained a stale layer name.");
    capture = true;
    frame();
    capture = false;
    check(logged.find(longName) != std::string::npos,
          "Layer list did not display the full layer name including ##.");
}

void testLayerDisplayControls() {
    const GlfwSession glfw;
    const auto window = createTestWindow();
    GlobeRenderer renderer(std::filesystem::path(OSWALD_RESOURCE_DIR) / "shaders");
    SphericalGrid grid({1000, 0.0, 42});
    renderer.UploadGrid(*grid.GetSnapshot());
    auto& layer = grid.GetElevationLayer();
    UIManager ui(grid.GetSnapshot()->GetOptions(),
                 std::filesystem::path(OSWALD_RESOURCE_DIR) / "assets/colormaps");
    const ImGuiSession imgui;
    auto& io = ImGui::GetIO();
    std::string logged;
    bool capture = false;
    io.ClipboardUserData = &logged;
    io.SetClipboardTextFn = [](void* data, const char* text) {
        *static_cast<std::string*>(data) = text;
    };
    const auto frame = [&] {
        ImGui::NewFrame();
        if (capture) ImGui::LogToClipboard();
        ImGui::SetNextWindowSize(ImVec2(500.0F, 680.0F), ImGuiCond_Always);
        UIManagerTestAccess::renderLayers(ui, grid, renderer);
        ImGui::Render();
    };
    const auto locate = [&](ImGuiWindow* panel, ImGuiID id) {
        for (float y = panel->InnerRect.Min.y + 3; y < panel->InnerRect.Max.y; y += 4) {
            for (float x = panel->InnerRect.Min.x + 4; x < panel->InnerRect.Max.x; x += 8) {
                io.AddMousePosEvent(x, y);
                frame();
                if (ImGui::GetCurrentContext()->HoveredId == id) return ImVec2(x, y + 3.0F);
            }
        }
        throw std::runtime_error("Layer display control was not interactive.");
    };
    const auto click = [&](ImVec2 point) {
        io.AddMousePosEvent(point.x, point.y);
        frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
    };
    const auto choose = [&](ImGuiWindow* panel, ImGuiID comboId, const char* option) {
        click(locate(panel, comboId));
        auto* popup = ImGui::FindWindowByName("##Combo_00");
        check(popup && popup->Active, "Layer control combo did not open.");
        click(locate(popup, popup->GetID(option)));
    };
    frame();
    frame();
    auto* panel = ImGui::FindWindowByName("Layers");
    check(panel && panel->Active, "Layer panel is not visible.");
    const auto item = [&](const char* label) { return ImHashStr(label, 0, panel->GetID(0)); };

    auto slider = locate(panel, item("##Opacity"));
    const auto mapControl = locate(panel, item("##SelectedColourMap"));
    const auto blendControl = locate(panel, item("##BlendMode"));
    const float rowHeight = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y;
    check(std::abs(mapControl.x - slider.x) < 8.0F &&
              std::abs(blendControl.x - slider.x) < 8.0F &&
              std::abs(mapControl.y - slider.y - rowHeight) < 5.0F &&
              std::abs(blendControl.y - mapControl.y - rowHeight) < 5.0F,
          "Layer controls are not aligned in consecutive compact rows.");
    io.AddMousePosEvent(panel->Pos.x + 5.0F, panel->Pos.y + 5.0F);
    frame();
    capture = true;
    frame();
    capture = false;
    check(logged.find("default.map") == std::string::npos,
          "Colour map name was displayed in the combo preview.");
    io.AddMousePosEvent(mapControl.x, mapControl.y);
    frame();
    capture = true;
    frame();
    capture = false;
    check(logged.find("default.map") != std::string::npos,
          "Colour map name was not displayed in the hover tooltip.");
    const auto defaultMap = ColorMap::Load(std::filesystem::path(OSWALD_RESOURCE_DIR) /
                                           "assets/colormaps/default.map");
    const auto stops = defaultMap.GetStops();
    const ImU32 firstColor = ImGui::GetColorU32(
        ImVec4(stops.front().y, stops.front().z, stops.front().w, 1.0F));
    const ImU32 lastColor = ImGui::GetColorU32(
        ImVec4(stops.back().y, stops.back().z, stops.back().w, 1.0F));
    bool firstFound = false;
    bool lastFound = false;
    for (const auto& vertex : panel->DrawList->VtxBuffer) {
        if (vertex.pos.y >= mapControl.y - 5.0F &&
            vertex.pos.y <= mapControl.y + ImGui::GetFrameHeight()) {
            firstFound |= vertex.col == firstColor;
            lastFound |= vertex.col == lastColor;
        }
    }
    check(firstFound && lastFound, "Colour map preview did not draw the gradient endpoints.");
    slider.x += 120.0F;
    click(slider);
    check(layer.GetOpacity() > 0.1F && layer.GetOpacity() < 0.9F,
          "List opacity slider did not change layer opacity.");
    const float listOpacity = layer.GetOpacity();
    choose(panel, item("##SelectedColourMap"), "density.map");
    check(layer.GetColorMap() == "density.map" && layer.GetSelectionColorMap() == "grayscale.map",
          "List colour map did not change the selected-region map.");
    io.AddMousePosEvent(mapControl.x, mapControl.y);
    frame();
    capture = true;
    frame();
    capture = false;
    check(logged.find("density.map") != std::string::npos,
          "Colour map tooltip did not update after changing the map.");
    choose(panel, item("##BlendMode"), "Custom");
    check(layer.GetBlendMode() == LayerBlendMode::Custom,
          "List blend control did not select Custom.");
    const auto customButton = locate(panel, item("..."));
    click(customButton);
    check(ImGui::GetCurrentContext()->OpenPopupStack.empty(),
          "Custom blend button unexpectedly opened a dialog.");
    choose(panel, item("##BlendMode"), "Replace");
    io.AddMousePosEvent(customButton.x, customButton.y);
    frame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    frame();
    check(ImGui::GetCurrentContext()->ActiveId != item("..."),
          "Custom blend button was enabled for a non-Custom blend.");
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    frame();
    choose(panel, item("##BlendMode"), "Custom");

    UIManagerTestAccess::openLayerProperties(ui, layer);
    frame();
    frame();
    auto* properties = ImGui::FindWindowByName("Layer Properties");
    check(properties && properties->Active && layer.GetOpacity() == listOpacity,
          "Properties did not open with the list's opacity.");
    choose(properties, properties->GetID("##BlendMode"), "Minimum");
    check(layer.GetBlendMode() == LayerBlendMode::Minimum,
          "Properties blend control did not update the layer.");
    slider = locate(properties, properties->GetID("##Opacity"));
    slider.x += 150.0F;
    click(slider);
    check(layer.GetOpacity() != listOpacity, "Properties opacity slider did not update the layer.");
    choose(properties, properties->GetID("##SelectedColourMap"), "default.map");
    check(layer.GetColorMap() == "default.map",
          "Properties colour map did not update the layer.");
    click(locate(properties, properties->GetID("Close")));
    frame();
    choose(panel, item("##BlendMode"), "Maximum");
    check(layer.GetBlendMode() == LayerBlendMode::Maximum,
          "List blend control did not reflect the properties change.");
}

void testDialog(bool densityOnly, bool stampOnly = false, bool brushScrollOnly = false,
                bool editBufferDragOnly = false, bool affineOnly = false,
                bool layerExportOnly = false, bool gpuBackend = false, bool realRenderer = false) {
    const GlfwSession glfw;
    const auto window = createTestWindow();
    GlobeRenderer renderer(std::filesystem::path(OSWALD_RESOURCE_DIR) / "shaders");
    SphericalGrid grid({1000, 0.0, 42});
    renderer.UploadGrid(*grid.GetSnapshot());
    UIManager ui(grid.GetSnapshot()->GetOptions(),
                 std::filesystem::path(OSWALD_RESOURCE_DIR) / "assets/colormaps");
    if (gpuBackend) UIManagerTestAccess::setBackend(ui, ComputeBackendPreference::Gpu);
    ui.SetBrushScriptDirectory(OSWALD_BRUSH_SCRIPT_DIR);
    const ImGuiSession imgui;
    const TemporaryDirectory temporary;
    std::optional<MockFileDialogTextures> textures;
    if (!realRenderer) textures.emplace();
    struct Backend {
        bool active;
        std::unique_ptr<FileDialogTextures> textures;
        explicit Backend(bool enabled) : active(enabled) {
            if (active) {
                check(ImGui_ImplOpenGL3_Init("#version 450 core"), "Cannot initialize ImGui renderer.");
                textures = std::make_unique<FileDialogTextures>();
                auto& picker = ifd::FileDialog::Instance();
                std::array<std::uint8_t, 4> pixel{255, 255, 255, 255};
                const auto handle = picker.CreateTexture(pixel.data(), 1, 1, 1);
                const auto texture = static_cast<GLuint>(reinterpret_cast<std::uintptr_t>(handle));
                picker.DeleteTexture(handle);
                check(glIsTexture(texture), "File dialog texture was deleted before rendering.");
                textures->Flush();
                check(!glIsTexture(texture), "File dialog texture was not deleted after rendering.");
            }
        }
        ~Backend() {
            if (active) {
                textures.reset();
                ImGui_ImplOpenGL3_Shutdown();
            }
        }
    } backend(realRenderer);
    auto frame = [&] {
        if (realRenderer) ImGui_ImplOpenGL3_NewFrame();
        ImGui::NewFrame();
        check(!ui.Render(grid, renderer), "Dialog unexpectedly requested application exit.");
        if (realRenderer) renderer.Draw(256, 256);
        ImGui::Render();
        if (realRenderer) {
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
            check(glGetError() == GL_NO_ERROR, "File dialog rendering generated an OpenGL error.");
            backend.textures->Flush();
            check(glGetError() == GL_NO_ERROR, "File dialog texture cleanup generated an OpenGL error.");
        }
        const bool computing = UIManagerTestAccess::filterBusy(ui) || UIManagerTestAccess::gpuBusy(ui) ||
                              UIManagerTestAccess::stampBusy(ui) || UIManagerTestAccess::stampAssetsBusy(ui);
        UIManagerTestAccess::awaitEdit(ui, grid, renderer);
        UIManagerTestAccess::awaitStamp(ui, grid, renderer);
        UIManagerTestAccess::awaitStampAssets(ui);
        UIManagerTestAccess::awaitFilter(ui, grid, renderer);
        UIManagerTestAccess::awaitGpu(ui, grid, renderer);
        if (UIManagerTestAccess::brushFinishing(ui)) UIManagerTestAccess::awaitBrush(ui, grid, renderer);
        if (UIManagerTestAccess::selectionFinishing(ui)) UIManagerTestAccess::awaitSelection(ui, grid, renderer);
        if (computing) {
            ImGui::NewFrame();
            check(!ui.Render(grid, renderer), "Filter completion requested application exit.");
            ImGui::Render();
        }
    };
    frame();
    const auto* layersPanel = ImGui::FindWindowByName("Layers");
    check(layersPanel != nullptr && layersPanel->Active,
          "The layer management panel was not rendered.");
    auto key = [&](ImGuiKey key) {
        ImGui::GetIO().AddKeyEvent(key, true);
        frame();
        ImGui::GetIO().AddKeyEvent(key, false);
        frame();
    };
    auto shortcut = [&](ImGuiKey keyCode) {
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
        key(keyCode);
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
        frame();
    };
    auto dialogOpen = [] {
        return ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId |
                                          ImGuiPopupFlags_AnyPopupLevel);
    };
    auto openDialog = [&] {
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
        key(ImGuiKey_O);
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
        frame();
        check(dialogOpen(),
              "Ctrl+Shift+O did not open the raster file dialog.");
    };
    const FileDialogInteraction picker{frame};

    const auto panelClick = [&](const char* label, int parameterIndex = -1,
                                int pushedId = -1) {
        frame();
        auto* panel = ImGui::FindWindowByName("###BrushParameters");
        check(panel != nullptr && panel->Active, "Brush panel is not visible.");
        ImGui::FocusWindow(panel);
        auto seed = parameterIndex < 0 ? panel->IDStack.back() :
            ImHashData(&parameterIndex, sizeof(parameterIndex), panel->IDStack.back());
        if (pushedId >= 0) {
            seed = ImHashData(&pushedId, sizeof(pushedId), seed);
        }
        const auto id = ImHashStr(label, 0, seed);
        for (float scroll = 0.0F;; scroll += panel->InnerRect.GetHeight() * 0.5F) {
            ImGui::SetScrollY(panel, std::min(scroll, panel->ScrollMax.y));
            frame();
            for (float y = panel->InnerRect.Min.y + 2.0F; y < panel->InnerRect.Max.y; y += 5.0F) {
                for (float x = panel->InnerRect.Min.x + 10.0F; x < panel->InnerRect.Max.x; x += 14.0F) {
                    ImGui::GetIO().AddMousePosEvent(x, y);
                    frame();
                    if (ImGui::GetCurrentContext()->HoveredId == id) {
                        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
                        frame();
                        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
                        frame();
                        frame();
                        return ImVec2(x, y);
                    }
                }
            }
            if (scroll >= panel->ScrollMax.y) {
                break;
            }
        }
        throw std::runtime_error(std::string("Brush item was not interactive: ") + label);
    };
    auto selectBrushCombo = [&](const char* label, int, int selectedItem,
                                const char* expectedItem) {
        auto* panel = ImGui::FindWindowByName("###BrushParameters");
        check(panel != nullptr && panel->Active, "Brush panel is not visible.");
        const bool parameter = std::string_view(label) == "Operation" ||
                               std::string_view(label) == "Blur distance unit";
        panelClick(parameter ? "###ScriptParameter" : label, parameter ? 0 : -1);
        frame();
        auto* popup = ImGui::FindWindowByName("##Combo_00");
        check(panel->Active && popup != nullptr && popup->Active &&
              !ImGui::GetCurrentContext()->OpenPopupStack.empty() &&
              !ImGui::GetCurrentContext()->OpenPopupStack.empty(),
              "Clicking a brush combo arrow did not keep its dropdown and panel visible.");

        ImGui::GetIO().AddMousePosEvent(popup->DC.CursorStartPos.x + 10.0F,
            popup->DC.CursorStartPos.y + selectedItem * ImGui::GetTextLineHeightWithSpacing() +
            ImGui::GetTextLineHeight() * 0.5F);
        frame();
        check(ImGui::GetCurrentContext()->HoveredId ==
                  (parameter ? popup->GetID(expectedItem) :
                               ImHashStr(expectedItem, 0, popup->GetID(selectedItem))),
              "Brush combo did not point to the expected option.");
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame();
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
        check(!dialogOpen() && panel->Active,
              "Selecting a brush combo option did not close the dropdown.");
    };
    auto checkBrushSlider = [&](const char* label, int, bool enabled, float relativeX = 0.25F) {
        auto* panel = ImGui::FindWindowByName("###BrushParameters");
        check(panel != nullptr && panel->Active, "Brush panel is not visible.");
        const bool parameter = std::string_view(label) == "Elevation" ||
                               std::string_view(label) == "Intensity (%)";
        const auto point = panelClick(parameter ? "###ScriptParameter" : label, parameter ? 1 : -1);
        const int index = 1;
        const ImGuiID sliderId = parameter ? ImHashStr("###ScriptParameter", 0,
            ImHashData(&index, sizeof(index), panel->IDStack.back())) : panel->GetID(label);
        ImGui::GetIO().AddMousePosEvent(panel->DC.CursorStartPos.x + panel->ItemWidthDefault * relativeX,
                                      point.y);
        frame();
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame();
        check((ImGui::GetCurrentContext()->ActiveId == sliderId) == enabled,
              enabled ? "Brush slider should be enabled." : "Brush slider should be disabled.");
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
    };
    auto click = [&](float x, float y) {
        ImGui::GetIO().AddMousePosEvent(x, y);
        frame();
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame();
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
    };
    auto selectMenuItem = [&](int menu, int row, const char* label) {
        auto* bar = ImGui::FindWindowByName("##MainMenuBar");
        check(bar != nullptr && bar->Active, "Main menu bar was not rendered.");
        constexpr std::array names{"File", "Automation", "Help", "Edit", "Select", "Brushes",
                                   "Filter", "Mesh", "View", "Layer"};
        const int menuIndex = menu == 0 ? 0 : menu + 2;
        float x = bar->DC.CursorStartPos.x + ImGui::GetStyle().ItemSpacing.x * 0.5F;
        for (int i = 0; i < menuIndex; ++i) {
            x += ImGui::CalcTextSize(names[i]).x + ImGui::GetStyle().ItemSpacing.x * 2.0F;
        }
        click(x + ImGui::CalcTextSize(names[menuIndex]).x * 0.5F,
              bar->Pos.y + bar->Size.y * 0.5F);
        frame();
        auto& popups = ImGui::GetCurrentContext()->OpenPopupStack;
        check(!popups.empty() && popups.back().Window != nullptr, "Menu did not open.");
        auto* popup = popups.back().Window;
        if (menu == 3) {
            for (float y = popup->InnerRect.Min.y + 1; y < popup->InnerRect.Max.y; y += 2) {
                ImGui::GetIO().AddMousePosEvent(popup->DC.CursorStartPos.x + 20.0F, y);
                frame();
                if (ImGui::GetCurrentContext()->HoveredId == popup->GetID(label)) {
                    break;
                }
            }
        } else {
            ImGui::GetIO().AddMousePosEvent(popup->DC.CursorStartPos.x + 20.0F,
                popup->DC.CursorStartPos.y + (row + (menu == 4 ? 1 : 0)) * ImGui::GetTextLineHeightWithSpacing() +
                (menu == 0 && row >= 5 ? ImGui::GetStyle().ItemSpacing.y : 0.0F) +
                ImGui::GetTextLineHeight() * 0.5F);
            frame();
        }
        check(ImGui::GetCurrentContext()->HoveredId == popup->GetID(label),
              "Menu did not point to the expected item.");
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame();
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
        frame();
    };

    const auto clickDialogItem = [&](const char* windowName, const char* label) {
        frame();
        auto* dialog = ImGui::FindWindowByName(windowName);
        check(dialog && dialog->Active, "Expected project dialog is not active.");
        auto id = dialog->GetID(label);
        if (std::string_view(windowName) == "Planet" &&
            std::string_view(label) != "Apply" && std::string_view(label) != "Cancel") {
            const auto* tabs = ImGui::GetCurrentContext()->TabBars.GetByKey(dialog->GetID("PlanetTabs"));
            check(tabs != nullptr, "Planet tabs were not rendered.");
            id = ImHashStr(label, 0, tabs->SelectedTabId);
        }
        const float x = dialog->DC.CursorStartPos.x + 12;
        const float firstY = dialog->DC.CursorStartPos.y;
        const float lastY = dialog->Pos.y + dialog->Size.y - 8;
        for (float y = firstY; y < lastY; y += 4) {
            ImGui::GetIO().AddMousePosEvent(x, y);
            frame();
            if (ImGui::GetCurrentContext()->HoveredId == id) {
                click(x, y);
                return;
            }
        }
        throw std::runtime_error(std::string("Project dialog item was not interactive: ") + label);
    };
    const auto replaceDialogText = [&](const char* window, const char* label, const char* text) {
        clickDialogItem(window, label);
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
        key(ImGuiKey_A);
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
        ImGui::GetIO().AddInputCharactersUTF8(text);
        frame();
        key(ImGuiKey_Tab);
    };
    const auto planetTab = [&](const char* label) {
        frame();
        auto* dialog = ImGui::FindWindowByName("Planet");
        check(dialog && dialog->Active, "Planet menu did not open its dialog.");
        const auto barId = dialog->GetID("PlanetTabs");
        const auto tabId = ImHashStr(label, 0, barId);
        const float y = dialog->DC.CursorStartPos.y + ImGui::GetFrameHeight() * 0.5F;
        for (float x = dialog->DC.CursorStartPos.x + 4; x < dialog->InnerRect.Max.x; x += 4) {
            ImGui::GetIO().AddMousePosEvent(x, y);
            frame();
            if (ImGui::GetCurrentContext()->HoveredId == tabId) {
                click(x, y);
                frame();
                return;
            }
        }
        throw std::runtime_error(std::string("Planet tab is not interactive: ") + label);
    };
    const auto enterPointCount = [&] {
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
        clickDialogItem("Planet", "Point Count (N)");
        key(ImGuiKey_A);
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
        ImGui::GetIO().AddInputCharactersUTF8("100000");
        frame();
        key(ImGuiKey_Enter);
    };
    const auto editPlanetSlider = [&](const char* label, const char* value) {
        frame();
        auto* dialog = ImGui::FindWindowByName("Planet");
        check(dialog && dialog->Active, "Planet dialog is not active.");
        const auto* tabs = ImGui::GetCurrentContext()->TabBars.GetByKey(dialog->GetID("PlanetTabs"));
        check(tabs != nullptr, "Planet tabs were not rendered.");
        const auto id = ImHashStr(label, 0, tabs->SelectedTabId);
        const float x = dialog->DC.CursorStartPos.x + 12.0F;
        for (float y = dialog->DC.CursorStartPos.y;
             y < dialog->Pos.y + dialog->Size.y - 8.0F; y += 4.0F) {
            ImGui::GetIO().AddMousePosEvent(x, y);
            frame();
            if (ImGui::GetCurrentContext()->HoveredId == id) {
                ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
                ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
                frame();
                ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
                frame();
                key(ImGuiKey_A);
                ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
                ImGui::GetIO().AddInputCharactersUTF8(value);
                frame();
                key(ImGuiKey_Enter);
                return;
            }
        }
        throw std::runtime_error(std::string("Planet slider was not interactive: ") + label);
    };
    const auto hasHistoryWarning = [](const char* dialogName) {
        const auto* dialog = ImGui::FindWindowByName(dialogName);
        check(dialog && dialog->Active, "Expected dialog is not active.");
        const auto warningColor = ImGui::GetColorU32(ImVec4(1.0F, 0.72F, 0.32F, 1.0F));
        return std::ranges::any_of(dialog->DrawList->VtxBuffer,
            [&](const ImDrawVert& vertex) { return vertex.col == warningColor; });
    };
    if (layerExportOnly) {
        const auto count = grid.GetSnapshot()->GetVertices().size();
        grid.SetElevations(std::vector<float>(count, -20000.0F));
        auto& top = grid.AddElevationLayer("Top", "default.map", "grayscale.map");
        grid.SetElevations(std::vector<float>(count, 20000.0F));
        top.SetBlendMode(LayerBlendMode::Add);
        top.SetValidity(std::vector<std::uint8_t>(count, 1));
        frame();
        auto* layers = ImGui::FindWindowByName("Layers");
        check(layers && layers->Active, "Layer panel is not visible.");
        for (const auto& [index, item] : std::array{
                 std::pair{0, "##layer"}, std::pair{0, "##visible"},
                 std::pair{0, "##Opacity"}, std::pair{0, "##SelectedColourMap"},
                 std::pair{0, "##BlendMode"},
                 std::pair{1, "##visible"}, std::pair{1, "##layer"}}) {
            const auto itemId = ImHashStr(item, 0, layers->GetID(index));
            bool foundItem = false;
            for (float scroll = 0.0F; !foundItem; scroll += layers->InnerRect.GetHeight() * 0.5F) {
                ImGui::SetScrollY(layers, std::min(scroll, layers->ScrollMax.y));
                frame();
                for (float y = layers->InnerRect.Min.y + 2;
                     y < layers->InnerRect.Max.y && !foundItem; y += 3) {
                    for (float x = layers->InnerRect.Min.x + 2;
                         x < layers->InnerRect.Max.x; x += 8) {
                        ImGui::GetIO().AddMousePosEvent(x, y);
                        frame();
                        if (ImGui::GetCurrentContext()->HoveredId == itemId) {
                            ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
                            frame();
                            ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, false);
                            frame();
                            foundItem = true;
                            break;
                        }
                    }
                }
                if (scroll >= layers->ScrollMax.y) break;
            }
            if (!foundItem) {
                throw std::runtime_error(std::string("Could not right-click layer control: ") + item);
            }
            const auto& popups = ImGui::GetCurrentContext()->OpenPopupStack;
            check(!popups.empty() && popups.back().Window &&
                      popups.back().PopupId == layers->GetID("Layer Operations"),
                  "Right-clicking a layer panel control did not open its context menu.");
            const auto* bar = ImGui::FindWindowByName("##MainMenuBar");
            check(bar && bar->Active, "Main menu bar was not rendered.");
            click(bar->Pos.x + bar->Size.x - 5.0F, bar->Pos.y + bar->Size.y * 0.5F);
            check(!dialogOpen(), "Layer context menu did not close on an outside click.");
        }
        ImGui::SetScrollY(layers, 0.0F);
        frame();
        selectMenuItem(7, 1, "Export layer...");
        check(dialogOpen(), "Layer menu did not open the export dialog.");
        replaceDialogText("Project File", "File name", "top.png");
        replaceDialogText("Project File", "Width (pixels)", "64");
        clickDialogItem("Project File", "Export");
        check(!dialogOpen() && std::filesystem::exists(temporary.path / "top.png"),
              "Layer menu export did not write the requested image.");
        const auto topImage = ElevationRaster::Load(temporary.path / "top.png");
        check(std::abs(topImage.SampleLuminosity(0.5, 0.5) -
                       (20000.0F + 32767.0F) / 65534.0F) < 1.0F / 255,
              "Layer menu export included lower-layer values or blending.");
        frame();
        auto* panel = ImGui::FindWindowByName("Layers");
        check(panel && panel->Active, "Layer panel is not visible.");
        const auto id = ImHashStr("##layer", 0, panel->GetID(0));
        bool found = false;
        for (float scroll = 0.0F; !found; scroll += panel->InnerRect.GetHeight() * 0.5F) {
            ImGui::SetScrollY(panel, std::min(scroll, panel->ScrollMax.y));
            frame();
            for (float y = panel->InnerRect.Min.y + 2; y < panel->InnerRect.Max.y && !found; y += 3) {
                for (float x = panel->InnerRect.Min.x + 2; x < panel->InnerRect.Max.x; x += 8) {
                    ImGui::GetIO().AddMousePosEvent(x, y);
                    frame();
                    if (ImGui::GetCurrentContext()->HoveredId == id) {
                        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
                        frame();
                        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, false);
                        frame();
                        found = true;
                        break;
                    }
                }
            }
            if (scroll >= panel->ScrollMax.y) break;
        }
        check(found, "Could not right-click the inactive layer.");
        auto& popups = ImGui::GetCurrentContext()->OpenPopupStack;
        check(!popups.empty() && popups.back().Window, "Layer context menu did not open.");
        auto* popup = popups.back().Window;
        found = false;
        for (float y = popup->InnerRect.Min.y + 1; y < popup->InnerRect.Max.y; y += 2) {
            ImGui::GetIO().AddMousePosEvent(popup->DC.CursorStartPos.x + 20, y);
            frame();
            if (ImGui::GetCurrentContext()->HoveredId == popup->GetID("Export layer...")) {
                click(popup->DC.CursorStartPos.x + 20, y);
                found = true;
                break;
            }
        }
          check(found && dialogOpen() && grid.GetActiveLayer().GetName() == "Elevation",
              "Context export did not select the clicked layer and open its dialog.");
        replaceDialogText("Project File", "File name", "top.png");
        clickDialogItem("Project File", "Export");
        check(ImGui::FindWindowByName("Overwrite File?") &&
              ImGui::FindWindowByName("Overwrite File?")->Active,
              "Layer export did not request overwrite confirmation.");
        clickDialogItem("Overwrite File?", "Replace");
        const auto bottomImage = ElevationRaster::Load(temporary.path / "top.png");
        check(!dialogOpen() && std::abs(bottomImage.SampleLuminosity(0.5, 0.5) -
              (-20000.0F + 32767.0F) / 65534.0F) < 1.0F / 255,
              "Context export did not write the clicked layer.");
        selectMenuItem(7, 1, "Export layer...");
        replaceDialogText("Project File", "File name", "coloured.tif");
        clickDialogItem("Project File", "Use layer colourmap");
        clickDialogItem("Project File", "Export");
        check(!dialogOpen() && std::filesystem::exists(temporary.path / "coloured.tif") &&
              std::filesystem::exists(temporary.path / "coloured.tfw") &&
              std::filesystem::exists(temporary.path / "coloured.tif.aux.xml"),
              "Colour layer TIFF export did not write its image and georeferencing.");
        const auto color = ColorMap::Load(std::filesystem::path(OSWALD_RESOURCE_DIR) /
                                          "assets/colormaps/default.map").Sample(-20000.0F);
        const float expectedLuminance = 0.2126F * color.r + 0.7152F * color.g + 0.0722F * color.b;
        check(std::abs(ElevationRaster::Load(temporary.path / "coloured.tif")
                           .SampleLuminosity(0.5, 0.5) - expectedLuminance) < 0.01F,
              "Colour layer export did not use the layer's colourmap.");
        selectMenuItem(7, 1, "Export layer...");
        clickDialogItem("Project File", "Use layer colourmap");
        clickDialogItem("Project File", "Grayscale depth");
        frame();
        ImGuiWindow* depthCombo = nullptr;
        for (auto* candidate : ImGui::GetCurrentContext()->Windows) {
            if (candidate->Active && std::string_view(candidate->Name).starts_with("##Combo_")) {
                depthCombo = candidate;
                break;
            }
        }
        check(depthCombo != nullptr, "Grayscale depth selector did not open.");
        click(depthCombo->DC.CursorStartPos.x + 10,
              depthCombo->DC.CursorStartPos.y + ImGui::GetTextLineHeightWithSpacing() +
              ImGui::GetTextLineHeight() * 0.5F);
        replaceDialogText("Project File", "File name", "sixteen.bmp");
        clickDialogItem("Project File", "Export");
        check(dialogOpen() && !std::filesystem::exists(temporary.path / "sixteen.bmp"),
              "16-bit BMP was silently exported in the wrong format.");
        replaceDialogText("Project File", "File name", "sixteen.png");
        clickDialogItem("Project File", "Export");
        check(!dialogOpen() && std::filesystem::exists(temporary.path / "sixteen.png"),
              "16-bit layer export failed from the UI.");
        const auto precision = ElevationRaster::Load(temporary.path / "sixteen.png")
                                   .SampleElevations(*grid.GetSnapshot());
        check(std::abs(precision[0] + 20000.0F) < 0.51F,
              "16-bit layer export lost elevation precision.");
        return;
    }
    if (affineOnly) {
        CameraController camera;
        ui.SetCameraController(&camera);
        const auto movePointer = [&](float x, float y) {
            ImGui::GetIO().AddMousePosEvent(x, y);
            frame();
        };
        const auto button = [&](bool down) {
            ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, down);
            frame();
        };
        const auto rightClick = [&](float x, float y) {
            movePointer(x, y);
            ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
            frame();
            ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, false);
            frame();
        };
        const auto hoverItem = [&](ImGuiWindow* popup, const char* label) {
            for (float y = popup->InnerRect.Min.y + 1; y < popup->InnerRect.Max.y; y += 2) {
                movePointer(popup->DC.CursorStartPos.x + 20.0F, y);
                if (ImGui::GetCurrentContext()->HoveredId == popup->GetID(label)) return;
            }
            throw std::runtime_error(std::string("Menu item was not interactive: ") + label);
        };
        const auto editMenu = [&] {
            auto* bar = ImGui::FindWindowByName("##MainMenuBar");
            const auto spacing = ImGui::GetStyle().ItemSpacing.x;
            const float x = bar->DC.CursorStartPos.x + spacing * 0.5F +
                ImGui::CalcTextSize("File").x + spacing * 2.0F +
                ImGui::CalcTextSize("Automation").x + spacing * 2.0F +
                ImGui::CalcTextSize("Help").x + spacing * 2.0F +
                ImGui::CalcTextSize("Edit").x * 0.5F;
            click(x, bar->Pos.y + bar->Size.y * 0.5F);
            frame();
            return ImGui::GetCurrentContext()->OpenPopupStack.back().Window;
        };
        const auto chooseTransform = [&](const char* label, int expectedMode) {
            auto* menu = editMenu();
            hoverItem(menu, "Transform");
            for (int i = 0; i < 20; ++i) frame();
            auto& popups = ImGui::GetCurrentContext()->OpenPopupStack;
            check(popups.size() == 2, "Edit -> Transform submenu did not open.");
            hoverItem(popups.back().Window, label);
            button(true);
            button(false);
            frame();
            check(UIManagerTestAccess::transformMode(ui) == expectedMode,
                  "Transform menu did not select the requested exclusive mode.");
        };
        const auto valuesOf = [&] {
            const auto values = grid.GetElevationLayer().GetValues();
            return std::vector<float>(values.begin(), values.end());
        };
        const auto weightsOf = [&] {
            std::vector<float> result;
            for (const auto& vertex : grid.GetSnapshot()->GetVertices()) {
                result.push_back(vertex.selectionWeight);
            }
            return result;
        };

        auto* menu = editMenu();
        hoverItem(menu, "Transform");
        for (int i = 0; i < 20; ++i) frame();
        check(ImGui::GetCurrentContext()->OpenPopupStack.size() == 1,
              "Transform submenu was enabled without a selection.");
        key(ImGuiKey_Escape);
        rightClick(640.0F, 400.0F);
        check(ImGui::GetCurrentContext()->OpenPopupStack.empty(),
              "Right-click opened a context menu without a selection.");

        for (const auto projection : {ViewProjection::Orthographic,
                                      ViewProjection::Equirectangular}) {
            camera.SetProjection(projection);
            const auto geometry = grid.GetSnapshot();
            const auto count = geometry->GetVertices().size();
            std::vector<float> selection(count, 0.0F);
            std::vector<float> elevations(count, 100.0F);
            for (std::size_t i = 0; i < count; ++i) {
                const auto& position = geometry->GetVertices()[i].position;
                const double angle = std::acos(std::clamp(-static_cast<double>(position.y),
                                                         -1.0, 1.0));
                if (angle < 0.22) {
                    selection[i] = angle < 0.1 ? 1.0F : 0.5F;
                    elevations[i] = 1000.0F + static_cast<float>(i);
                }
            }
            selection[geometry->FindNearest({0.0, -1.0, 0.0})] = 0.5F;
            grid.SetElevations(elevations);
            grid.SetSelectionWeights(selection);
            renderer.UploadGrid(*grid.GetSnapshot());
            const auto history = ui.GetUndoStack().UndoCount();
            UIManagerTestAccess::setBrushActive(ui, true);
            frame();
            auto* panel = ImGui::FindWindowByName("###BrushParameters");
            ImGui::SetWindowPos(panel, ImVec2(900.0F, 40.0F), ImGuiCond_Always);
            frame();

            rightClick(980.0F, 400.0F);
            check(ImGui::GetCurrentContext()->OpenPopupStack.empty(),
                  "Right-click outside the selected region opened a context menu.");
            rightClick(-10.0F, -10.0F);
            check(ImGui::GetCurrentContext()->OpenPopupStack.empty(),
                  "Right-click outside the viewport opened a context menu.");
            rightClick(30.0F, 35.0F);
            check(ImGui::GetCurrentContext()->OpenPopupStack.empty(),
                  "Right-click over a widget opened a selection context menu.");

            const auto contextMenu = [&] {
                rightClick(640.0F, 400.0F);
                auto& popups = ImGui::GetCurrentContext()->OpenPopupStack;
                check(popups.size() == 1 && popups.back().Window,
                      "Right-click on the selection did not open the context menu.");
                auto* popup = popups.back().Window;
                check(std::abs(popup->Pos.x - 640.0F) < 3.0F &&
                      std::abs(popup->Pos.y - 400.0F) < 3.0F,
                      "Selection context menu did not open at the click position.");
                return popup;
            };
            const auto selectContextItem = [&](const char* label) {
                hoverItem(contextMenu(), label);
                button(true);
                button(false);
                frame();
            };
            contextMenu();
            std::string menuText;
            auto& io = ImGui::GetIO();
            io.ClipboardUserData = &menuText;
            io.SetClipboardTextFn = [](void* data, const char* text) {
                *static_cast<std::string*>(data) = text;
            };
            ImGui::NewFrame();
            check(ImGui::BeginPopup("Selection Edit Context"),
                  "Selection context popup was not available for inspection.");
            ImGui::LogToClipboard();
            UIManagerTestAccess::renderEditActions(ui, grid, renderer);
            ImGui::LogFinish();
            ImGui::EndPopup();
            ImGui::Render();
            io.SetClipboardTextFn = nullptr;
            io.ClipboardUserData = nullptr;
            for (const auto* item : {"Cut", "Copy", "Clear", "Paste", "Transform"}) {
                check(menuText.find(item) != std::string::npos,
                      "Selection context menu omitted an Edit action.");
            }
            check(menuText.find("Undo") == std::string::npos &&
                  menuText.find("Redo") == std::string::npos,
                  "Selection context menu included Undo or Redo.");
            frame();
            key(ImGuiKey_Escape);
            auto* contents = contextMenu();
            for (const auto* item : {"Cut", "Copy", "Clear", "Transform"}) {
                hoverItem(contents, item);
            }
            hoverItem(contents, "Copy");
            button(true);
            button(false);
            frame();
            check(valuesOf() == elevations && weightsOf() == selection &&
                  ui.GetUndoStack().UndoCount() == history,
                  "Context-menu Copy changed terrain, selection, or history.");
            selectContextItem("Paste");
            check(UIManagerTestAccess::pasteActive(ui),
                  "Context-menu Paste did not use the copied edit buffer.");
            key(ImGuiKey_Escape);
            selectContextItem("Clear");
            auto cleared = elevations;
            for (std::size_t i = 0; i < count; ++i) cleared[i] *= 1.0F - selection[i];
            check(valuesOf() == cleared && weightsOf() == selection &&
                  ui.GetUndoStack().UndoCount() == history + 1,
                  "Context-menu Clear did not apply feathering as one undoable action.");
            shortcut(ImGuiKey_Z);
            check(valuesOf() == elevations && weightsOf() == selection,
                  "Undo did not restore the context-menu Clear.");
            selectContextItem("Cut");
            check(valuesOf() == cleared && weightsOf() == selection &&
                  ui.GetUndoStack().UndoCount() == history + 1,
                  "Context-menu Cut did not apply feathering as one undoable action.");
            shortcut(ImGuiKey_Z);
            check(valuesOf() == elevations && weightsOf() == selection,
                  "Undo did not restore the context-menu Cut.");
            auto* context = contextMenu();
            hoverItem(context, "Transform");
            for (int i = 0; i < 20; ++i) frame();
            auto& contextPopups = ImGui::GetCurrentContext()->OpenPopupStack;
            check(contextPopups.size() == 2, "Context-menu Transform submenu did not open.");
            for (const auto* item : {"Move", "Rotate", "Scale", "Flip longitudes"}) {
                hoverItem(contextPopups.back().Window, item);
            }
            hoverItem(contextPopups.back().Window, "Flip latitudes");
            button(true);
            button(false);
            check(UIManagerTestAccess::pasteActive(ui) && UIManagerTestAccess::flipLatitude(ui),
                  "Context-menu Transform did not start the requested flip.");
            key(ImGuiKey_Escape);

            const auto original = grid.GetSnapshot();
            chooseTransform("Move", 1);
            movePointer(640, 400);
            check(ImGui::GetMouseCursor() == ImGuiMouseCursor_ResizeAll,
                  "Move mode did not show a move cursor over the selection.");
            const bool copy = projection == ViewProjection::Equirectangular;
            if (copy) {
                ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
                frame();
            }
            button(true);
            movePointer(720, 400);
            button(false);
            if (copy) {
                ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
                frame();
            }
            check(UIManagerTestAccess::pasteActive(ui) &&
                  grid.GetSnapshot() == original &&
                  ui.GetUndoStack().UndoCount() == history,
                  "Advanced move committed on release or modified the document during preview.");
            const auto movedCentre = UIManagerTestAccess::transformCentre(ui);

            chooseTransform("Rotate", 2);
            movePointer(720, 400);
            check(ImGui::GetMouseCursor() == ImGuiMouseCursor_None,
                  "Rotate mode did not replace the pointer with the rotation cursor.");
            button(true);
            movePointer(750, 380);
            check(UIManagerTestAccess::transformRotation(ui) > 0.0,
                  "Moving right/up did not rotate clockwise.");
            movePointer(720, 400);
            check(std::abs(UIManagerTestAccess::transformRotation(ui)) < 1e-8,
                  "Moving left/down did not reverse the rotation.");
            movePointer(750, 380);
            button(false);
            const auto rotation = UIManagerTestAccess::transformRotation(ui);
            check(grid.GetSnapshot() == original &&
                  glm::length(UIManagerTestAccess::transformCentre(ui) - movedCentre) < 1e-10,
                  "Switching to Rotate moved or committed the preview.");

            chooseTransform("Scale", 3);
            movePointer(720, 400);
            check(ImGui::GetMouseCursor() == ImGuiMouseCursor_ResizeNESW,
                  "Scale mode did not show a scale cursor.");
            button(true);
            movePointer(740, 380);
            check(UIManagerTestAccess::transformScale(ui) > 1.0,
                  "Moving right/up did not enlarge the preview.");
            movePointer(720, 400);
            check(std::abs(UIManagerTestAccess::transformScale(ui) - 1.0) < 1e-8,
                  "Moving left/down did not shrink the preview.");
            movePointer(740, 380);
            button(false);
            const auto scale = UIManagerTestAccess::transformScale(ui);
            chooseTransform("Flip longitudes", 3);
            chooseTransform("Move", 1);
            check(UIManagerTestAccess::transformRotation(ui) == rotation &&
                  UIManagerTestAccess::transformScale(ui) == scale &&
                  UIManagerTestAccess::flipLongitude(ui),
                  "Changing transform mode discarded accumulated rotation, scale, or flip.");

            EditBuffer buffer;
            buffer.Capture(*original, elevations);
            StampProjectionTransform transform(StampProjection::AzimuthalEquidistant,
                movedCentre, original->GetOptions().planetRadius, rotation);
            auto expected = elevations;
            std::vector<float> expectedSelection(count, 0.0F);
            bool feathered = false;
            for (std::size_t i = 0; i < count; ++i) {
                if (!copy) expected[i] *= 1.0F - selection[i];
                const auto point = transform.Project(glm::dvec3(original->GetVertices()[i].position));
                const auto sample = point ? buffer.GetSample(
                    glm::dvec2(-point->x, point->y) / scale) : std::nullopt;
                if (!sample || sample->weight <= 0.0F) continue;
                expectedSelection[i] = sample->weight;
                feathered |= sample->weight > 0.0F && sample->weight < 1.0F;
                expected[i] += sample->weight *
                    (sample->weightedValue / sample->weight - expected[i]);
            }
            check(feathered && expectedSelection != selection,
                  "Test fixture did not produce a moved, feathered destination selection.");

            movePointer(720, 400);
            for (int i = 0; i < 30; ++i) frame();
            button(true);
            button(false);
            button(true);
            check(!UIManagerTestAccess::pasteActive(ui) &&
                  UIManagerTestAccess::transformMode(ui) == 0 &&
                  UIManagerTestAccess::brushActive(ui) &&
                  ui.GetUndoStack().UndoCount() == history + 1,
                  "Double-click did not commit one transform and restore the previous brush.");
            UIManagerTestAccess::setBrushActive(ui, false);
            button(false);
            const auto committed = valuesOf();
            const auto committedSelection = weightsOf();
            for (std::size_t i = 0; i < count; ++i) {
                check(std::abs(committed[i] - expected[i]) < 0.001F &&
                      std::abs(committedSelection[i] - expectedSelection[i]) < 1e-5F,
                      "Transform commit did not match the preview geometry and feathering.");
            }
            auto& targetLayer = grid.GetElevationLayer();
            const auto targetName = std::string(targetLayer.GetName());
            grid.AddElevationLayer("Undo target check", "default.map", "grayscale.map");
            grid.SetActiveLayer("Undo target check");
            const auto otherValues = valuesOf();
            shortcut(ImGuiKey_Z);
            check(std::ranges::equal(targetLayer.GetValues(), elevations) &&
                  valuesOf() == otherValues && weightsOf() == selection &&
                  grid.GetActiveLayer().GetName() == "Undo target check",
                  "Undo did not restore the source layer and selection after switching layers.");
            shortcut(ImGuiKey_Y);
            check(std::ranges::equal(targetLayer.GetValues(), committed) &&
                  valuesOf() == otherValues && weightsOf() == committedSelection,
                  "Redo did not restore transformed terrain and selection on the original layer.");
            shortcut(ImGuiKey_Z);
            grid.SetActiveLayer(targetName);
            grid.RemoveLayer("Undo target check");

            chooseTransform("Scale", 3);
            movePointer(640, 400);
            button(true);
            movePointer(660, 380);
            button(false);
            key(ImGuiKey_Escape);
            check(!UIManagerTestAccess::pasteActive(ui) && valuesOf() == elevations &&
                  weightsOf() == selection && ui.GetUndoStack().UndoCount() == history,
                  "Escape changed terrain, selection, or undo history during an advanced transform.");

            for (const int axes : {1, 2, 3}) {
                const auto initialHistory = ui.GetUndoStack().UndoCount();
                if (axes & 1) chooseTransform("Flip longitudes", 1);
                if (axes & 2) chooseTransform("Flip latitudes", 1);
                check(UIManagerTestAccess::pasteActive(ui) &&
                      UIManagerTestAccess::flipLongitude(ui) == bool(axes & 1) &&
                      UIManagerTestAccess::flipLatitude(ui) == bool(axes & 2) &&
                      grid.GetSnapshot()->GetVertices().size() == count &&
                      valuesOf() == elevations && weightsOf() == selection &&
                      ui.GetUndoStack().UndoCount() == initialHistory,
                      "Flip did not start an uncommitted transform preview.");

                const auto* draw = ImGui::GetBackgroundDrawList();
                double leftX = 0.0, rightX = 0.0, topY = 0.0, bottomY = 0.0;
                int leftCount = 0, rightCount = 0, topCount = 0, bottomCount = 0;
                const auto texture = reinterpret_cast<ImTextureID>(
                    static_cast<std::uintptr_t>(UIManagerTestAccess::editBufferTexture(ui)));
                for (const auto& command : draw->CmdBuffer) {
                    if (command.GetTexID() != texture) continue;
                    for (unsigned int j = 0; j < command.ElemCount; ++j) {
                        const auto& vertex = draw->VtxBuffer[
                            command.VtxOffset + draw->IdxBuffer[command.IdxOffset + j]];
                        if (vertex.uv.x == 0.0F) { leftX += vertex.pos.x; ++leftCount; }
                        if (vertex.uv.x == 1.0F) { rightX += vertex.pos.x; ++rightCount; }
                        if (vertex.uv.y == 0.0F) { topY += vertex.pos.y; ++topCount; }
                        if (vertex.uv.y == 1.0F) { bottomY += vertex.pos.y; ++bottomCount; }
                    }
                }
                check(leftCount && rightCount && topCount && bottomCount,
                      "Flip preview did not draw the full selection texture.");
                check(((leftX / leftCount > rightX / rightCount) == bool(axes & 1)) &&
                      ((topY / topCount > bottomY / bottomCount) == bool(axes & 2)),
                      "Flip preview texture did not reflect along the requested axes.");

                EditBuffer flippedBuffer;
                flippedBuffer.Capture(*grid.GetSnapshot(), elevations);
                StampProjectionTransform flippedTransform(StampProjection::AzimuthalEquidistant,
                    flippedBuffer.GetCentre(), original->GetOptions().planetRadius, 0.0);
                auto flippedValues = elevations;
                std::vector<float> flippedSelection(count, 0.0F);
                for (std::size_t i = 0; i < count; ++i) {
                    flippedValues[i] *= 1.0F - selection[i];
                    auto point = flippedTransform.Project(
                        glm::dvec3(original->GetVertices()[i].position));
                    if (!point) continue;
                    if (axes & 1) point->x = -point->x;
                    if (axes & 2) point->y = -point->y;
                    const auto sample = flippedBuffer.GetSample(*point);
                    if (!sample || sample->weight <= 0.0F) continue;
                    flippedSelection[i] = sample->weight;
                    flippedValues[i] += sample->weight *
                        (sample->weightedValue / sample->weight - flippedValues[i]);
                }
                check(flippedSelection != selection,
                      "Flip test fixture did not produce a different selection.");
                movePointer(640, 400);
                for (int i = 0; i < 30; ++i) frame();
                button(true);
                button(false);
                button(true);
                button(false);
                check(!UIManagerTestAccess::pasteActive(ui) &&
                      ui.GetUndoStack().UndoCount() == initialHistory + 1,
                      "Double-click did not commit the flip as one action.");
                const auto actualValues = valuesOf();
                const auto actualSelection = weightsOf();
                for (std::size_t i = 0; i < count; ++i) {
                    check(std::abs(actualValues[i] - flippedValues[i]) < 0.001F &&
                          std::abs(actualSelection[i] - flippedSelection[i]) < 1e-5F,
                          "Flip did not reflect terrain and feathered selection around the centre.");
                }
                shortcut(ImGuiKey_Z);
                check(valuesOf() == elevations && weightsOf() == selection,
                      "Undo did not restore the terrain and selection before the flip.");
                shortcut(ImGuiKey_Y);
                check(valuesOf() == actualValues && weightsOf() == actualSelection,
                      "Redo did not restore the flipped terrain and selection.");
                shortcut(ImGuiKey_Z);
            }
            chooseTransform("Flip latitudes", 1);
            chooseTransform("Flip latitudes", 1);
            check(!UIManagerTestAccess::flipLatitude(ui),
                  "Repeating a flip did not reverse it.");
            movePointer(640, 400);
            for (int i = 0; i < 30; ++i) frame();
            button(true);
            button(false);
            button(true);
            button(false);
            check(!UIManagerTestAccess::pasteActive(ui) && valuesOf() == elevations &&
                  weightsOf() == selection && ui.GetUndoStack().UndoCount() == history,
                  "Committing reversed flips changed terrain, selection, or history.");

            chooseTransform("Rotate", 2);
            chooseTransform("Flip latitudes", 2);
            check(UIManagerTestAccess::pasteActive(ui) &&
                  UIManagerTestAccess::flipLatitude(ui),
                  "Flip did not start a preview in the already selected transform mode.");
            key(ImGuiKey_Escape);
            check(!UIManagerTestAccess::pasteActive(ui) && valuesOf() == elevations &&
                  weightsOf() == selection,
                  "Escape did not discard a flip preview.");
        }
        return;
    }
    if (editBufferDragOnly) {
        const auto sourceCentre = glm::dvec3(0.0, -1.0, 0.0);
        const auto sourceIndex = grid.GetSnapshot()->FindNearest(sourceCentre);
        std::vector<float> selection(grid.GetSnapshot()->GetVertices().size(), 0.0F);
        const auto selectedIndices = grid.GetSnapshot()->FindWithinRadius(
            sourceCentre, 1000.0, grid.GetSnapshot()->GetOptions().planetRadius);
        for (const auto index : selectedIndices) selection[index] = 0.5F;
        selection[sourceIndex] = 1.0F;
        const auto featherIndex = *std::min_element(selectedIndices.begin(), selectedIndices.end(),
            [&](auto left, auto right) {
                return grid.GetSnapshot()->GetVertices()[left].position.x <
                       grid.GetSnapshot()->GetVertices()[right].position.x;
            });
        grid.SetSelectionWeights(selection);
        renderer.UpdateSelection(grid.GetSnapshot()->GetVertices(), true);
        std::vector<float> elevations(selection.size(), 100.0F);
        for (const auto index : selectedIndices) elevations[index] = 1200.0F;
        grid.SetElevations(elevations);
        renderer.UpdateLayerElevations(grid.GetElevationLayer(), elevations);
        const auto changedOutsideSelection = [&](std::span<const float> values) {
            for (std::size_t i = 0; i < values.size(); ++i) {
                if (selection[i] == 0.0F && values[i] > 100.0F) return true;
            }
            return false;
        };
        UIManagerTestAccess::setBrushActive(ui, true);
        frame();
        ImGui::SetWindowPos(ImGui::FindWindowByName("###BrushParameters"),
                            ImVec2(900.0F, 40.0F), ImGuiCond_Always);
        frame();

        const auto drag = [&](bool copy, bool cancel) {
            ImGui::GetIO().AddMousePosEvent(640.0F, 400.0F);
            frame();
            if (copy) ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
            ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
            frame();
            if (!UIManagerTestAccess::pasteActive(ui)) {
                const auto* hovered = ImGui::GetCurrentContext()->HoveredWindow;
                throw std::runtime_error(std::string(
                    "Dragging a selected region did not start an edit-buffer operation (capture=") +
                    (ImGui::GetIO().WantCaptureMouse ? "true" : "false") + ", hovered=" +
                    (hovered == nullptr ? "none" : hovered->Name) + ").");
            }
            const auto brushFalloff = UIManagerTestAccess::brush(ui).falloffPercent;
            const auto selectionFalloff = UIManagerTestAccess::selection(ui).falloffPercent;
            check(ui.HandleBrushScroll(1.0, true, false, false) &&
                  ui.HandleStampScroll(1.0, true, false) &&
                  ui.HandleBrushScroll(1.0, false, true, false) &&
                  UIManagerTestAccess::brush(ui).falloffPercent == brushFalloff &&
                  UIManagerTestAccess::selection(ui).falloffPercent == selectionFalloff,
                  "Modifier-wheel input changed brush feathering while dragging a selection.");
            ImGui::GetIO().AddMousePosEvent(720.0F, 400.0F);
            frame();
            const auto* pastePanel = ImGui::FindWindowByName("###EditBuffer");
            check(pastePanel == nullptr || !pastePanel->Active,
                  "Dragging a selection opened a paste dialog.");
            if (cancel) {
                key(ImGuiKey_Escape);
            } else {
                ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
                frame();
            }
            if (copy) {
                ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
                frame();
            }
            check(!UIManagerTestAccess::pasteActive(ui),
                  "Completing or cancelling a drag left paste mode active.");
        };

        drag(true, false);
        const auto copiedValues = grid.GetElevationLayer().GetValues();
        const bool copiedToDestination = changedOutsideSelection(copiedValues);
        if (!(grid.GetElevationLayer().GetValues()[sourceIndex] == 1200.0F &&
              copiedToDestination && ui.GetUndoStack().Size() == 1 &&
              ui.IsBrushActive())) {
            throw std::runtime_error(std::string("Ctrl-drag check failed: source=") +
                std::to_string(grid.GetElevationLayer().GetValues()[sourceIndex]) +
                ", destination=" + (copiedToDestination ? "true" : "false") +
                ", history=" + std::to_string(ui.GetUndoStack().Size()) +
                ", brush=" + (ui.IsBrushActive() ? "true" : "false"));
        }
        shortcut(ImGuiKey_Z);
        check(grid.GetElevationLayer().GetValues()[sourceIndex] == 1200.0F,
              "Undoing a copied drag changed its source.");

        elevations.assign(selection.size(), 100.0F);
        for (const auto index : selectedIndices) elevations[index] = 1200.0F;
        grid.SetElevations(elevations);
        renderer.UpdateLayerElevations(grid.GetElevationLayer(), elevations);
        UIManagerTestAccess::setBrushActive(ui, true);
        drag(false, false);
        check(grid.GetElevationLayer().GetValues()[sourceIndex] == 0.0F &&
              grid.GetElevationLayer().GetValues()[featherIndex] == 600.0F &&
              changedOutsideSelection(grid.GetElevationLayer().GetValues()) &&
              ui.GetUndoStack().UndoCount() == 1 && ui.IsBrushActive(),
              "A non-Ctrl drag did not clear the source in one undoable move.");
        shortcut(ImGuiKey_Z);
        check(grid.GetElevationLayer().GetValues()[sourceIndex] == 1200.0F,
              "Undoing a moved selection did not restore its source.");

        UIManagerTestAccess::setBrushActive(ui, true);
        drag(false, true);
        check(grid.GetElevationLayer().GetValues()[sourceIndex] == 1200.0F &&
              ui.IsBrushActive() && !ui.GetUndoStack().CanUndo(),
              "Escape did not cancel the drag and restore its previous brush.");
        UIManagerTestAccess::setBrushActive(ui, false);
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
        for (const float x : {800.0F, 840.0F}) {
            auto* bar = ImGui::FindWindowByName("##MainMenuBar");
            const auto spacing = ImGui::GetStyle().ItemSpacing.x;
            click(bar->DC.CursorStartPos.x + spacing * 0.5F +
                      ImGui::CalcTextSize("File").x + spacing * 2.0F +
                      ImGui::CalcTextSize("Automation").x + spacing * 2.0F +
                      ImGui::CalcTextSize("Help").x + spacing * 2.0F +
                      ImGui::CalcTextSize("Edit").x * 0.5F,
                  bar->Pos.y + bar->Size.y * 0.5F);
            frame();
            auto* menu = ImGui::GetCurrentContext()->OpenPopupStack.back().Window;
            for (float y = menu->InnerRect.Min.y + 1; y < menu->InnerRect.Max.y; y += 2) {
                ImGui::GetIO().AddMousePosEvent(menu->DC.CursorStartPos.x + 20, y);
                frame();
                if (ImGui::GetCurrentContext()->HoveredId == menu->GetID("Paste")) break;
            }
            ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
            frame();
            ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
            frame();
            check(UIManagerTestAccess::pasteActive(ui),
                  "The captured edit buffer was not available for another menu paste.");
            click(x, 400);
            check(!UIManagerTestAccess::pasteActive(ui),
                  "Repeated paste did not commit on mouse release.");
        }
        check(ui.GetUndoStack().UndoCount() == 2 &&
              grid.GetElevationLayer().GetValues()[sourceIndex] == 1200.0F,
              "Repeated pastes did not each record one action while leaving the source intact.");
        return;
    }
    if (brushScrollOnly) {
        CameraController camera;
        const auto scroll = [&](double offset, bool shift, bool ctrl, bool alt, bool captured) {
            RouteScroll(&ui, camera, 0.0, offset, shift, ctrl, alt, captured);
        };
        const auto panelText = [&](int panel) {
            std::string text;
            auto& io = ImGui::GetIO();
            io.ClipboardUserData = &text;
            io.SetClipboardTextFn = [](void* data, const char* value) {
                *static_cast<std::string*>(data) = value;
            };
            ImGui::NewFrame();
            ImGui::LogToClipboard();
            if (panel == 0) UIManagerTestAccess::renderBrush(ui, grid, renderer);
            else if (panel == 1) UIManagerTestAccess::renderSelection(ui);
            else UIManagerTestAccess::renderStamp(ui, grid);
            ImGui::LogFinish();
            ImGui::Render();
            io.SetClipboardTextFn = nullptr;
            io.ClipboardUserData = nullptr;
            frame();
            return text;
        };
        scroll(1.0, true, false, false, false);
        check(camera.GetZoom() > 1.0F, "Shift+wheel without a brush did not zoom.");
        camera.Reset();
        selectMenuItem(3, 0, "Elevation Brush");
        auto& brush = UIManagerTestAccess::brush(ui);
        brush.radius = 100.0;
        scroll(1.0, false, false, true, false);
        scroll(1.0, false, true, false, false);
        check(std::abs(brush.radius - 110.0) < 0.001 && brush.falloffPercent == 30.0 &&
              camera.GetZoom() == 1.0F, "Brush wheel shortcuts changed the wrong values or zoomed.");
        const auto text = panelText(0);
        if (text.find("110.0") == std::string::npos || text.find("30%") == std::string::npos) {
            throw std::runtime_error("Brush panel did not display wheel-adjusted values: " + text);
        }
        scroll(-1.0, false, false, true, false);
        scroll(-2.0, false, true, false, false);
        check(std::abs(brush.radius - 100.0) < 0.001 && brush.falloffPercent == 20.0,
              "Negative wheel input did not decrease brush parameters.");
        scroll(1.0, false, true, true, false);
        check(std::abs(brush.radius - 110.0) < 0.001 && brush.falloffPercent == 20.0,
              "Alt did not take precedence over Ctrl.");
        scroll(1.0, false, false, true, true);
        scroll(1.0, false, true, false, true);
        check(std::abs(brush.radius - 110.0) < 0.001 && brush.falloffPercent == 20.0 &&
              camera.GetZoom() == 1.0F, "Captured scrolling changed the brush or zoom.");
        scroll(1000.0, false, false, true, false);
        scroll(-1000.0, false, true, false, false);
        check(brush.radius == 500.0 && brush.falloffPercent == 0.0,
              "Brush wheel values did not clamp to their panel ranges.");
        scroll(-1000.0, false, false, true, false);
        scroll(1000.0, false, true, false, false);
        check(std::abs(brush.radius - 0.1) < 1e-10 && brush.falloffPercent == 100.0,
              "Brush wheel values did not clamp at the opposite bounds.");
        brush.distanceUnit = BrushDistanceUnit::Miles;
        brush.radius = 100.0;
        scroll(0.5, false, false, true, false);
        scroll(-0.5, false, true, false, false);
        check(std::abs(brush.radius - 100.0 * std::sqrt(1.1)) < 0.001 &&
              brush.falloffPercent == 97.5, "Fractional wheel input was not preserved.");
        scroll(1000.0, false, false, true, false);
        check(brush.radius == static_cast<float>(MaximumBrushRadius(BrushDistanceUnit::Miles)),
              "Brush wheel did not respect the radius limit in miles.");
        scroll(std::numeric_limits<double>::quiet_NaN(), false, false, true, false);
        check(std::isfinite(brush.radius) && camera.GetZoom() == 1.0F,
              "Non-finite wheel input changed the brush or zoom.");
        scroll(1.0, false, false, false, false);
        check(camera.GetZoom() > 1.0F, "Unmodified wheel did not zoom with a brush active.");
        camera.Reset();

        panelClick("Falloff (%)");
        const double falloffStart = brush.falloffPercent;
        const auto horizontal = RouteScroll(&ui, camera, 1.0, 0.0, false, false, false, false);
        check(horizontal.first == 0.0 && horizontal.second == 0.0,
              "Horizontal wheel was not handled.");
        frame();
        check(std::abs(brush.falloffPercent - (falloffStart + 1.0)) < 0.001,
              "Horizontal wheel did not adjust the selected common slider.");
        const auto captured = RouteScroll(&ui, camera, 0.0, -1.0, true, false, false, true);
        frame();
        check(captured.second == 0.0 && std::abs(brush.falloffPercent - falloffStart) < 0.001,
              "Shift+wheel over the brush panel did not adjust the selected control.");
        const auto mixed = RouteScroll(&ui, camera, 1.0, 1.0, false, false, false, false);
        frame();
        check(mixed.first == 0.0 && mixed.second == 1.0 && camera.GetZoom() > 1.0F &&
              std::abs(brush.falloffPercent - (falloffStart + 1.0)) < 0.001,
              "Combined horizontal and vertical scrolling did not adjust and zoom independently.");
        camera.Reset();
        selectBrushCombo("Distance unit", 0, 0, "Kilometres");
        const double kilometres = brush.radius;
        scroll(1.0, true, false, false, false);
        frame();
        check(brush.distanceUnit == BrushDistanceUnit::Miles &&
              std::abs(brush.radius - kilometres * 0.621371192) < 0.001,
              "Selected common combo did not update its associated units.");

        auto& scripted = UIManagerTestAccess::scriptedBrush(ui);
        const auto controls = BrushScriptFile::Parse(
            "name='controls'\nscript='amount + count + logarithmic'\n"
            "[[parameter]]\nname='amount'\ntype='float'\ncontrol='slider'\n"
            "min=0\nmax=100\ndefault=50\n"
            "[[parameter]]\nname='count'\ntype='integer'\ncontrol='spin'\n"
            "min=0\nmax=10\ndefault=5\n"
            "[[parameter]]\nname='mode'\ntype='choice'\nchoices=['one','two','three']\ndefault='one'\n"
            "[[parameter]]\nname='logarithmic'\ntype='float'\ncontrol='slider'\n"
            "min=1\nmax=10000\nscale='log'\ndefault=100\n"
            "[[parameter]]\nname='text'\ntype='float'\ncontrol='text'\n"
            "min=0\nmax=100\ndefault=7\n"
            "[[parameter]]\nname='integerSlider'\ntype='integer'\ncontrol='slider'\n"
            "min=0\nmax=10\ndefault=5\n"
            "[[parameter]]\nname='floatSpin'\ntype='float'\ncontrol='spin'\n"
            "min=1\nmax=10000\nscale='log'\ndefault=100\n");
        scripted.SetScript(controls.script, controls.parameters);
        frame();
        panelClick("###ScriptParameter", 0);
        const double start = std::get<double>(scripted.GetParameterValues()[0]);
        scroll(1.0, true, false, false, false);
        frame();
        check(std::abs(std::get<double>(scripted.GetParameterValues()[0]) - start - 1.0) < 1e-8 &&
              camera.GetZoom() == 1.0F, "Shift+wheel did not adjust the selected slider.");
        key(ImGuiKey_UpArrow);
        check(std::abs(std::get<double>(scripted.GetParameterValues()[0]) - start - 2.0) < 1e-8,
              "Up did not increase the selected slider.");
        key(ImGuiKey_DownArrow);
        check(std::abs(std::get<double>(scripted.GetParameterValues()[0]) - start - 1.0) < 1e-8,
              "Down did not decrease the selected slider.");
        RouteScroll(&ui, camera, -1000.0, 0.0, false, false, false, false);
        frame();
        check(std::get<double>(scripted.GetParameterValues()[0]) == 0.0,
              "Horizontal wheel did not clamp the selected slider.");

        panelClick("###ScriptParameter", 1);
        const double spinStart = std::get<double>(scripted.GetParameterValues()[1]);
        scroll(0.5, true, false, false, false);
        frame();
        check(std::get<double>(scripted.GetParameterValues()[1]) == spinStart,
              "Fractional spin input should wait for a whole step.");
        scroll(0.5, true, false, false, false);
        frame();
        check(std::get<double>(scripted.GetParameterValues()[1]) == spinStart + 1.0,
              "Shift+wheel did not adjust the selected spin box.");
        key(ImGuiKey_UpArrow);
        check(std::get<double>(scripted.GetParameterValues()[1]) == spinStart + 2.0,
              "Up did not increase the selected spin box.");
        key(ImGuiKey_DownArrow);
        check(std::get<double>(scripted.GetParameterValues()[1]) == spinStart + 1.0,
              "Down did not decrease the selected spin box.");

        panelClick("###ScriptParameter", 2);
        frame();
        auto* choices = ImGui::FindWindowByName("##Combo_00");
        check(choices && choices->Active, "Parameter choice did not open.");
        click(choices->DC.CursorStartPos.x + 10.0F,
              choices->DC.CursorStartPos.y + ImGui::GetTextLineHeight() * 0.5F);
        scroll(1.0, true, false, false, false);
        frame();
        check(std::get<std::string>(scripted.GetParameterValues()[2]) == "two",
              "Shift+wheel did not advance the selected choice.");
        key(ImGuiKey_DownArrow);
        check(std::get<std::string>(scripted.GetParameterValues()[2]) == "one",
              "Down did not decrement the selected choice.");

        panelClick("###ScriptParameter", 3);
        const double logStart = std::get<double>(scripted.GetParameterValues()[3]);
        scroll(1.0, true, false, false, false);
        frame();
        check(std::abs(std::get<double>(scripted.GetParameterValues()[3]) -
                       logStart * std::pow(10000.0, 0.01)) < 1e-7,
              "Logarithmic slider did not use logarithmic wheel steps.");

        panelClick("###ScriptParameter", 4);
        const auto logBeforeText = std::get<double>(scripted.GetParameterValues()[3]);
        const auto textWheel = RouteScroll(&ui, camera, 0.0, 1.0, true, false, false, true);
        check(textWheel.second == 1.0, "Text editing did not retain its UI wheel event.");
        scroll(1.0, true, false, false, false);
        frame();
        key(ImGuiKey_UpArrow);
        check(std::get<double>(scripted.GetParameterValues()[4]) == 7.0 &&
              std::get<double>(scripted.GetParameterValues()[3]) == logBeforeText,
              "Input while editing text changed a parameter.");

        panelClick("###ScriptParameter", 5);
        const double integerStart = std::get<double>(scripted.GetParameterValues()[5]);
        scroll(1.0, true, false, false, false);
        frame();
        check(std::get<double>(scripted.GetParameterValues()[5]) == integerStart + 1.0,
              "Integer slider did not use whole steps.");
        scroll(1000.0, true, false, false, false);
        frame();
        check(std::get<double>(scripted.GetParameterValues()[5]) == 10.0,
              "Integer slider did not clamp at its maximum.");

        panelClick("###ScriptParameter", 6);
        const double floatStart = std::get<double>(scripted.GetParameterValues()[6]);
        scroll(1.0, true, false, false, false);
        frame();
        check(std::abs(std::get<double>(scripted.GetParameterValues()[6]) - floatStart * 1.01) < 1e-8,
              "Float spin box did not use its configured step.");

        selectMenuItem(2, 0, "Radius Selection");
        auto& selection = UIManagerTestAccess::selection(ui);
        selection.radius = 100.0;
        scroll(1.0, true, false, false, false);
        scroll(1.0, false, true, false, false);
        check(std::abs(selection.radius - 110.0) < 0.001 && selection.falloffPercent == 30.0 &&
              camera.GetZoom() == 1.0F, "Radius selection wheel shortcuts failed.");
        const auto selectionText = panelText(1);
        check(selectionText.find("110.0") != std::string::npos &&
              selectionText.find("30%") != std::string::npos,
              "Selection panel did not display wheel-adjusted values.");
        selectMenuItem(2, 1, "Polygon Selection");
        scroll(1.0, true, false, false, false);
        check(camera.GetZoom() > 1.0F, "Polygon selection unexpectedly intercepted wheel zoom.");
        camera.Reset();

        selectMenuItem(3, 0, "Raster Stamp");
        scroll(1.0, true, false, false, false);
        scroll(1.0, false, true, false, false);
        check(std::abs(UIManagerTestAccess::scale(ui) - 1.1) < 0.001 &&
              UIManagerTestAccess::stamp(ui).falloffPercent == 30.0 &&
              camera.GetZoom() == 1.0F, "Stamp wheel shortcuts failed.");
        const auto stampText = panelText(2);
        check(stampText.find("1.1") != std::string::npos &&
              stampText.find("30%") != std::string::npos &&
              std::abs(UIManagerTestAccess::stamp(ui).kilometresPerPixel - 1.1) < 0.001,
              "Stamp panel or scale did not reflect wheel-adjusted values.");
        scroll(1.0, false, false, true, false);
        check(UIManagerTestAccess::stamp(ui).clockwiseDegrees == 5.0 && camera.GetZoom() == 1.0F,
              "Alt+wheel no longer rotates the stamp.");
        scroll(1.0, false, true, true, false);
        check(UIManagerTestAccess::stamp(ui).clockwiseDegrees == 5.0 &&
              UIManagerTestAccess::stamp(ui).falloffPercent == 35.0,
              "Ctrl did not take precedence over stamp rotation.");
        return;
    }
    if (stampOnly) {
        CameraController camera;
        const auto scroll = [&](double offset, bool alt, bool captured) {
            if (!ui.HandleStampScroll(offset, alt, captured)) {
                camera.HandleScroll(offset, captured);
            }
        };
        scroll(1.0, true, false);
        check(camera.GetZoom() > 1.0F, "Alt+wheel without the stamp did not zoom.");
        camera.Reset();
        selectMenuItem(3, 0, "Raster Stamp");
        check(ui.IsBrushActive(), "Raster stamp did not activate.");
        panelClick("...##stamp");
        frame();
        check(dialogOpen(), "Stamp file browser did not open.");
        picker.row(0, true); // images
        picker.row(2); // broken.png, unsupported.xyz, white raster##1.PPM
        picker.button(picker.top(), "Open");
        check(!dialogOpen(), "Stamp file browser did not load the image.");
        panelClick("Distance per pixel");
        shortcut(ImGuiKey_A);
        ImGui::GetIO().AddInputCharactersUTF8("2000");
        frame();
        key(ImGuiKey_Enter);
        auto* panel = ImGui::FindWindowByName("###BrushParameters");
        ImGui::SetWindowPos(panel, ImVec2(10.0F, 50.0F));
        frame();
        const auto target = grid.GetSnapshot()->FindNearest({0.0, -1.0, 0.0});
        const auto point = grid.GetSnapshot()->GetVertices()[target].position;
        const auto display = ImGui::GetIO().DisplaySize;
        const float horizontal = 1.15F * display.x / display.y;
        const ImVec2 screen((point.x / horizontal + 1.0F) * display.x * 0.5F,
                            (1.0F - point.z / 1.15F) * display.y * 0.5F);
        const auto previewVertex = [&] {
            ImGui::GetIO().AddMousePosEvent(screen.x, screen.y);
            frame();
            const auto& vertices = ImGui::GetBackgroundDrawList()->VtxBuffer;
            check(!vertices.empty(), "Stamp preview was not drawn.");
            return vertices[0].pos;
        };
        const auto samePosition = [](ImVec2 a, ImVec2 b) {
            return std::abs(a.x - b.x) < 0.02F && std::abs(a.y - b.y) < 0.02F;
        };
        const auto setScale = [&](const char* value) {
            panelClick("Distance per pixel");
            shortcut(ImGuiKey_A);
            ImGui::GetIO().AddInputCharactersUTF8(value);
            frame();
            key(ImGuiKey_Enter);
        };
        const ImVec2 originalPreview = previewVertex();
        check(ui.HandleBrushScroll(1.0, true, false, false),
              "Shift+wheel did not adjust the stamp.");
        check(!samePosition(previewVertex(), originalPreview),
              "Shift+wheel did not resize the stamp preview.");
        check(ui.HandleBrushScroll(-1.0, true, false, false),
              "Negative Shift+wheel did not adjust the stamp.");
        check(samePosition(previewVertex(), originalPreview),
              "Opposite wheel input did not restore the stamp preview size.");
        selectBrushCombo("Distance unit", 0, 2, "Degrees");
        check(samePosition(previewVertex(), originalPreview),
              "Changing kilometres to degrees changed the stamp size.");
        setScale("10");
        const ImVec2 degreesPreview = previewVertex();
        check(!samePosition(degreesPreview, originalPreview),
              "Editing the degree scale did not change the stamp size.");
        click(screen.x, screen.y);
        std::vector<float> degreeElevations;
        for (const auto& vertex : grid.GetSnapshot()->GetVertices()) {
            degreeElevations.push_back(vertex.elevation);
        }
        check(degreeElevations[target] > 32000.0F, "Degree-scale stamp did not apply.");
        shortcut(ImGuiKey_Z);
        grid.SetPlanetRadius(12742.0);
        check(samePosition(previewVertex(), degreesPreview),
              "Changing planet radius did not preserve the degree scale.");
        grid.SetPlanetRadius(6371.0);
        selectBrushCombo("Distance unit", 0, 0, "Kilometres");
        setScale("1111.94926644559");
        check(samePosition(previewVertex(), degreesPreview),
              "Degrees per pixel did not match projected distance at the planet radius.");
        click(screen.x, screen.y);
        const auto kilometreStamp = grid.GetSnapshot();
        for (std::size_t i = 0; i < degreeElevations.size(); ++i) {
            check(kilometreStamp->GetVertices()[i].elevation == degreeElevations[i],
                  "Degree and equivalent kilometre stamps changed different elevations.");
        }
        shortcut(ImGuiKey_Z);
        selectBrushCombo("Distance unit", 0, 1, "Miles");
        check(samePosition(previewVertex(), degreesPreview),
              "Changing kilometres to miles changed the stamp size.");
        selectBrushCombo("Distance unit", 0, 2, "Degrees");
        check(samePosition(previewVertex(), degreesPreview),
              "Changing miles to degrees changed the stamp size.");
        selectBrushCombo("Distance unit", 0, 0, "Kilometres");
        setScale("2000");
        ImGui::GetIO().AddMousePosEvent(screen.x, screen.y);
        frame();
        check(!ImGui::GetIO().WantCaptureMouse, "Stamp target is covered by a UI window.");
        check(!ImGui::GetBackgroundDrawList()->VtxBuffer.empty(),
              "Stamp preview did not appear immediately on the globe.");
        const auto firstPreviewVertex = ImGui::GetBackgroundDrawList()->VtxBuffer[0].pos;
        ImGui::GetIO().AddMousePosEvent(screen.x + 20.0F, screen.y);
        frame();
        const auto& movedPreview = ImGui::GetBackgroundDrawList()->VtxBuffer;
        check(!movedPreview.empty() &&
              (movedPreview[0].pos.x != firstPreviewVertex.x ||
               movedPreview[0].pos.y != firstPreviewVertex.y),
              "Stamp preview did not follow the moving pointer.");
        ImGui::GetIO().AddMousePosEvent(-10.0F, -10.0F);
        frame();
        check(ImGui::GetBackgroundDrawList()->VtxBuffer.empty(),
              "Stamp preview appeared outside the globe.");
        ImGui::GetIO().AddMousePosEvent(screen.x, screen.y);
        frame();
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame();
        const auto stamped = grid.GetSnapshot();
        check(stamped->GetVertices()[target].elevation > 32000.0F,
              "Stamp click did not change the target vertex.");
        ImGui::GetIO().AddMousePosEvent(screen.x + 100.0F, screen.y);
        frame();
        check(!ImGui::GetBackgroundDrawList()->VtxBuffer.empty(),
              "Stamp preview disappeared while dragging.");
        frame();
        check(grid.GetSnapshot() == stamped, "Dragging applied an additional stamp.");
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Middle, true);
        frame();
        check(!ImGui::GetBackgroundDrawList()->VtxBuffer.empty(),
              "Stamp preview disappeared during middle-button navigation.");
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Middle, false);
        frame();
        shortcut(ImGuiKey_Z);
        check(grid.GetSnapshot()->GetVertices()[target].elevation == 0.0F,
              "Undo did not restore the layer.");
        shortcut(ImGuiKey_Y);
        check(grid.GetSnapshot()->GetVertices()[target].elevation > 32000.0F,
              "Redo did not restore the stamp.");
        const auto checkRotation = [&](double value) {
            frame();
            auto* rotationPanel = ImGui::FindWindowByName("###BrushParameters");
            const auto id = rotationPanel->GetID("Clockwise rotation");
            ImGui::SetScrollY(rotationPanel, 0.0F);
            frame();
            bool found = false;
            for (float y = rotationPanel->InnerRect.Min.y + 2.0F;
                 y < rotationPanel->InnerRect.Max.y && !found; y += 5.0F) {
                for (float x = rotationPanel->InnerRect.Min.x + 10.0F;
                     x < rotationPanel->InnerRect.Max.x; x += 14.0F) {
                    ImGui::GetIO().AddMousePosEvent(x, y);
                    frame();
                    if (ImGui::GetCurrentContext()->HoveredId == id) {
                        found = true;
                        break;
                    }
                }
            }
            check(found, "Stamp rotation slider was not found.");
            ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
            ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
            frame();
            ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
            ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
            frame();
            const auto* state = ImGui::GetInputTextState(id);
            check(state != nullptr, "Stamp rotation slider did not enter text mode.");
            check(std::abs(std::stod(state->InitialTextA.Data) - value) < 0.01,
                  "Stamp rotation panel did not show the expected angle.");
            key(ImGuiKey_Enter);
        };
        const ImVec2 unrotated = previewVertex();
        scroll(1.0, true, false);
        check(camera.GetZoom() == 1.0F, "Alt+wheel zoomed while the stamp was selected.");
        checkRotation(5.0);
        check(!samePosition(previewVertex(), unrotated), "Alt+wheel did not rotate the preview.");
        scroll(35.0, true, false);
        checkRotation(180.0);
        scroll(1.0, true, false);
        checkRotation(-175.0);
        scroll(-2.0, true, false);
        checkRotation(175.0);
        scroll(0.5, true, false);
        checkRotation(177.5);
        scroll(1.0, true, true);
        checkRotation(177.5);
        check(camera.GetZoom() == 1.0F, "Captured mouse wheel zoomed the globe.");
        scroll(1.0, false, false);
        check(camera.GetZoom() > 1.0F, "Unmodified mouse wheel did not zoom.");
        checkRotation(177.5);
        camera.Reset();
        selectBrushCombo("Projection", 0, 2, "Equirectangular");
        scroll(1.0, true, false);
        check(camera.GetZoom() == 1.0F, "Alt+wheel zoomed for an equirectangular stamp.");
        selectBrushCombo("Projection", 0, 1, "Azimuthal equidistant");
        checkRotation(177.5);
        scroll(1.0, true, false);
        checkRotation(-177.5);
        selectMenuItem(3, 0, "Refresh brushes");
        check(ui.IsBrushActive(), "Refreshing scripts deactivated the raster stamp.");
        selectMenuItem(3, 0, "Raster Stamp");
        check(!ui.IsBrushActive(), "Raster stamp did not deactivate.");
        scroll(1.0, true, false);
        check(camera.GetZoom() > 1.0F, "Alt+wheel still intercepted zoom after deactivation.");
        return;
    }

    const auto verifyDensityChange = [&] {
        grid.SetSelectionWeights(std::vector<float>(grid.GetSnapshot()->GetVertices().size(), 0.25F));
        selectMenuItem(0, 4, "Planet...");
        planetTab("Geometry");
        enterPointCount();
        check(hasHistoryWarning("Planet") == (ui.GetUndoStack().Size() != 0),
              "Planet warning did not match the pending density change and history.");
        replaceDialogText("Planet", "Planet radius (km)", "4000");
        clickDialogItem("Planet", "Apply");
        const auto generationDeadline = std::chrono::steady_clock::now() +
                                        std::chrono::seconds(25);
        while (grid.GetSnapshot()->GetVertices().size() != 100'000 &&
               std::chrono::steady_clock::now() < generationDeadline) {
            frame();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        check(!dialogOpen() && grid.GetSnapshot()->GetVertices().size() == 100'000 &&
              grid.GetSnapshot()->GetOptions().pointCount == 100'000 &&
              grid.GetSnapshot()->GetOptions().planetRadius == 4000.0 &&
              grid.GetSnapshot()->HasSelection(),
              "Planet Geometry did not regenerate the requested point count with its shared radius.");
        for (const auto& vertex : grid.GetSnapshot()->GetVertices()) {
            check(vertex.elevation == 100.0F && vertex.selectionWeight == 0.25F,
                  "Planet density change discarded edited terrain or selection.");
        }
        renderer.Draw(256, 256);
    };
    if (densityOnly) {
        grid.SetElevations(std::vector<float>(grid.GetSnapshot()->GetVertices().size(), 100.0F));
        grid.SetSelectionWeights(std::vector<float>(grid.GetSnapshot()->GetVertices().size(), 0.25F));
        selectMenuItem(0, 4, "Planet...");
        planetTab("Geometry");
        editPlanetSlider("Relaxation Passes (Lloyd)", "1");
        clickDialogItem("Planet", "Apply");
        check(grid.GetSnapshot()->GetOptions().relaxationIterations == 1 &&
              grid.GetSnapshot()->GetVertices().size() == 1000 &&
              grid.GetSnapshot()->HasSelection(),
              "Changing Planet relaxation passes did not regenerate the grid with selection.");
        for (const auto& vertex : grid.GetSnapshot()->GetVertices()) {
            check(vertex.elevation == 100.0F && vertex.selectionWeight == 0.25F,
                  "Planet relaxation change discarded edited terrain or selection.");
        }
        grid.SetElevations(std::vector<float>(grid.GetSnapshot()->GetVertices().size(), 100.0F));
        selectMenuItem(0, 4, "Planet...");
        planetTab("Geometry");
        enterPointCount();
        check(!hasHistoryWarning("Planet"), "Planet warned with empty history.");
        key(ImGuiKey_Escape);
        check(!dialogOpen(), "Esc did not close the Planet dialog.");
        grid.SetSelectionWeights(std::vector<float>(grid.GetSnapshot()->GetVertices().size(), 0.25F));
        selectMenuItem(2, 3, "Clear Selection");
        shortcut(ImGuiKey_Z);
        check(!ui.GetUndoStack().CanUndo() && ui.GetUndoStack().CanRedo(),
              "Expected redo-only history for the regeneration warning test.");
        selectMenuItem(0, 4, "Planet...");
        planetTab("Geometry");
        editPlanetSlider("Relaxation Passes (Lloyd)", "2");
        check(hasHistoryWarning("Planet"),
              "Planet did not warn that changing relaxation passes clears history.");
        key(ImGuiKey_Escape);
        check(!dialogOpen() && grid.GetSnapshot()->GetOptions().relaxationIterations == 1,
              "Cancelling a relaxation change modified the grid.");
        selectMenuItem(0, 4, "Planet...");
        planetTab("Geometry");
        replaceDialogText("Planet", "Planet radius (km)", "4000");
        check(!hasHistoryWarning("Planet"), "Planet warned for a radius-only change.");
        key(ImGuiKey_Escape);
        check(!dialogOpen(), "Esc did not close the Planet dialog.");
        verifyDensityChange();
        check(ui.GetUndoStack().Size() == 0, "Regeneration did not clear history.");
        return;
    }

    frame();
    frame();
    frame();
    selectMenuItem(3, 0, "Elevation Brush");
    checkBrushSlider("Falloff (%)", 3, true);
    constexpr std::array operationNames{"Replace", "Minimum", "Maximum"};
    for (int operation = 0; operation <= 2; ++operation) {
        selectBrushCombo("Operation", 0, operation, operationNames[operation]);
        checkBrushSlider("Elevation", 4, true);
    }
    selectBrushCombo("Distance unit", 1, 1, "Miles");
    selectMenuItem(3, 1, "Raise/Lower Brush");
    checkBrushSlider("Intensity (%)", 4, true);
    selectBrushCombo("Operation", 0, 1, "Lower");
    checkBrushSlider("Intensity (%)", 4, true);
    selectMenuItem(3, 0, "Elevation Brush");
    checkBrushSlider("Elevation", 4, true);
    selectMenuItem(3, 0, "Gaussian Blur");
    const auto readParameterNumber = [&](int index) {
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
        panelClick("###ScriptParameter", index);
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
        frame();
        const auto* panel = ImGui::FindWindowByName("###BrushParameters");
        const auto id = ImHashStr("###ScriptParameter", 0,
            ImHashData(&index, sizeof(index), panel->IDStack.back()));
        const auto* input = ImGui::GetInputTextState(id);
        check(input != nullptr, "Script parameter did not enter numeric input mode.");
        const double value = std::stod(input->TextA.Data);
        key(ImGuiKey_Escape);
        return value;
    };
    check(std::abs(readParameterNumber(1) - 100.0) < 0.001,
          "Gaussian blur range did not use its TOML default.");
    selectBrushCombo("Blur distance unit", 0, 1, "Miles");
    check(std::abs(readParameterNumber(1) - 62.1371192) < 0.001,
          "Changing Gaussian blur units did not preserve the physical range.");
    selectMenuItem(3, 0, "Elevation Brush");
    openDialog();
        picker.row(0, true); // images
    check(dialogOpen(),
          "Opening a folder closed the file dialog.");
        picker.row(1); // broken.png, unsupported.xyz, white raster##1.PPM
        picker.button(picker.top(), "Open");
    check(dialogOpen(),
            "Unsupported image closed the dialog instead of allowing retry.");
        check(!UIManagerTestAccess::rasterError(ui).empty() &&
            UIManagerTestAccess::rasterSelection(ui) == temporary.path / "images" / "unsupported.xyz",
            "Unsupported image did not preserve the selection and report an error.");
    check(grid.GetSnapshot()->GetVertices()[0].elevation == 0.0F,
          "Invalid image changed the grid.");
        picker.button(picker.top(), "Browse...");
        picker.row(2); // broken.png, unsupported.xyz, white raster##1.PPM
        picker.button(picker.top(), "Open");
    check(!dialogOpen(),
          "Selecting a compatible raster did not close the dialog.");
    check(grid.GetSnapshot()->GetVertices()[0].elevation == 32767.0F,
          "Selected raster did not update grid elevations.");
    if (realRenderer) {
        if (const char* path = std::getenv("OSWALD_TEST_RASTER"); path && *path) {
            const auto expected = ElevationRaster::Load(path).SampleElevations(*grid.GetSnapshot());
            if (gpuBackend) UIManagerTestAccess::gpuImport(ui, grid, path);
            else UIManagerTestAccess::cpuImport(ui, grid, path);
            frame();
            frame();
            const auto& vertices = grid.GetSnapshot()->GetVertices();
            check(vertices.size() == expected.size(), "Imported raster has an incorrect vertex count.");
            for (std::size_t i = 0; i < vertices.size(); ++i) {
                check(std::abs(vertices[i].elevation - expected[i]) < 0.1F,
                      "Imported raster values differ from CPU sampling.");
            }
        }
        return;
    }
    const auto paintedSnapshot = grid.GetSnapshot();
    selectMenuItem(0, 6, "Settings...");
    auto* settings = ImGui::FindWindowByName("Settings");
    check(settings != nullptr && settings->Active, "Settings dialog did not open.");
    const float rowHeight = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y;
    auto focusSpeed = [&] {
        frame();
        const auto* tabs = ImGui::GetCurrentContext()->TabBars.GetByKey(settings->GetID("SettingsTabs"));
        check(tabs != nullptr, "Settings tabs were not rendered.");
        picker.click(picker.find(settings, ImHashStr("Raise/Lower speed (units/s)", 0, tabs->SelectedTabId)));
    };
    auto editSpeed = [&](const char* text) {
        focusSpeed();
        shortcut(ImGuiKey_A);
        ImGui::GetIO().AddInputCharactersUTF8(text);
        frame();
        key(ImGuiKey_Enter);
    };
    auto settingsButton = [&](bool apply) {
        frame();
        frame();
        const float applyWidth = ImGui::CalcTextSize("Apply").x +
                                 ImGui::GetStyle().FramePadding.x * 2.0F;
        const float x = apply ? applyWidth * 0.5F :
            applyWidth + ImGui::GetStyle().ItemSpacing.x +
            ImGui::CalcTextSize("Cancel").x * 0.5F + ImGui::GetStyle().FramePadding.x;
        click(settings->DC.CursorStartPos.x + x,
              settings->DC.CursorPosPrevLine.y + ImGui::GetFrameHeight() * 0.5F);
    };
    focusSpeed();
    auto speedId = [&] {
        const auto* tabs = ImGui::GetCurrentContext()->TabBars.GetByKey(settings->GetID("SettingsTabs"));
        check(tabs != nullptr, "Settings tabs were not rendered.");
        return ImHashStr("Raise/Lower speed (units/s)", 0, tabs->SelectedTabId);
    };
    auto* speedInput = ImGui::GetInputTextState(speedId());
    check(speedInput != nullptr && std::string_view(speedInput->TextA.Data) == "8192",
          "Settings did not expose the default Raise/Lower speed.");
    editSpeed("4096");
    settingsButton(true);
    check(!dialogOpen(), "Valid Raise/Lower speed did not apply.");
    check(grid.GetSnapshot() == paintedSnapshot, "Changing brush speed regenerated the terrain.");
    selectMenuItem(0, 6, "Settings...");
    focusSpeed();
    speedInput = ImGui::GetInputTextState(speedId());
    check(speedInput != nullptr && std::string_view(speedInput->TextA.Data) == "4096",
          "Settings did not retain the configured Raise/Lower speed.");
    editSpeed("-1");
    settingsButton(true);
    check(dialogOpen() && grid.GetSnapshot() == paintedSnapshot,
          "Invalid Raise/Lower speed applied or changed the terrain.");
    settingsButton(false);
    check(!dialogOpen(), "Cancel did not close the Settings dialog.");
    selectMenuItem(0, 6, "Settings...");
    focusSpeed();
    speedInput = ImGui::GetInputTextState(speedId());
    check(speedInput != nullptr && std::string_view(speedInput->TextA.Data) == "4096",
          "Invalid or cancelled speed edits changed the configured speed.");
    settingsButton(false);
    const auto target = grid.GetSnapshot()->FindNearest({0.0, -1.0, 0.0});
    const auto point = grid.GetSnapshot()->GetVertices()[target].position;
    const auto display = ImGui::GetIO().DisplaySize;
    const float horizontal = 1.15F * display.x / display.y;
    const ImVec2 targetScreen((point.x / horizontal + 1.0F) * display.x * 0.5F,
                              (1.0F - point.z / 1.15F) * display.y * 0.5F);
    selectBrushCombo("Operation", 0, 1, "Minimum");
    {
        auto* panel = ImGui::FindWindowByName("###BrushParameters");
        const auto point = panelClick("Outer radius");
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
        click(panel->DC.CursorStartPos.x + panel->ItemWidthDefault * 0.5F, point.y);
        key(ImGuiKey_A);
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
        frame();
        ImGui::GetIO().AddInputCharactersUTF8("1500");
        frame();
        key(ImGuiKey_Enter);
    }
    auto elevationStroke = [&](int heldFrames) {
        ImGui::GetIO().AddMousePosEvent(targetScreen.x, targetScreen.y);
        frame();
        ImGui::GetIO().DeltaTime = 0.5F;
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        for (int held = 0; held < heldFrames; ++held) {
            frame();
        }
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
        ImGui::GetIO().DeltaTime = 1.0F / 60.0F;
        std::vector<float> elevations;
        for (const auto& vertex : grid.GetSnapshot()->GetVertices()) {
            elevations.push_back(vertex.elevation);
        }
        shortcut(ImGuiKey_Z);
        return elevations;
    };
    const auto clicked = elevationStroke(1);
    check(clicked[target] < 32767.0F, "Elevation brush click did not change the terrain.");
    check(elevationStroke(6) == clicked,
          "Holding the elevation brush still applied it more than once.");
    check(grid.GetSnapshot()->GetVertices()[target].elevation == 32767.0F,
          "Undo did not restore the elevation brush stroke.");
    selectMenuItem(3, 1, "Raise/Lower Brush");
    selectBrushCombo("Operation", 0, 1, "Lower");
    checkBrushSlider("Intensity (%)", 4, true, 0.999F);
    ImGui::GetIO().AddMousePosEvent(targetScreen.x, targetScreen.y);
    frame();
    ImGui::GetIO().DeltaTime = 0.5F;
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    frame();
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    frame();
    ImGui::GetIO().DeltaTime = 1.0F / 60.0F;
    check(std::abs(grid.GetSnapshot()->GetVertices()[target].elevation - 30719.0F) < 0.01F,
          "Raise/Lower stroke did not use the speed configured in Settings.");
    shortcut(ImGuiKey_Z);
    check(grid.GetSnapshot()->GetVertices()[target].elevation == 32767.0F,
          "Undo did not restore the Raise/Lower stroke.");
    shortcut(ImGuiKey_Y);
    check(std::abs(grid.GetSnapshot()->GetVertices()[target].elevation - 30719.0F) < 0.01F,
          "Redo did not restore the Raise/Lower stroke.");
    shortcut(ImGuiKey_Z);
    shortcut(ImGuiKey_Z);
    check(grid.GetSnapshot()->GetVertices()[0].elevation == 0.0F,
          "Ctrl+Z did not undo the raster import.");
    shortcut(ImGuiKey_Y);
    check(grid.GetSnapshot()->GetVertices()[0].elevation == 32767.0F,
          "Ctrl+Y did not redo the raster import.");
    openDialog();
    for (int i = 0; i < 30; ++i) {
        frame();
    }
    const auto rasterRow = picker.row(2); // broken.png, unsupported.xyz, white raster##1.PPM
    check(dialogOpen(), "Single-click opened a raster instead of selecting it.");
    picker.click(rasterRow);
    check(!dialogOpen(), "Double-click did not open the selected raster.");
    openDialog();
    key(ImGuiKey_Escape);
    check(!dialogOpen(),
          "Escape did not cancel the dialog.");
    check(grid.GetSnapshot()->GetVertices()[0].elevation == 32767.0F,
          "Cancel changed the loaded raster.");

    for (const int tool : {0, 1}) {
        selectMenuItem(2, tool, tool == 0 ? "Radius Selection" : "Polygon Selection");
        const auto restoreSelection = [&] {
            const std::vector<float> weights(grid.GetSnapshot()->GetVertices().size(), 0.25F);
            grid.SetSelectionWeights(weights);
            renderer.UpdateSelection(grid.GetSnapshot()->GetVertices(), true);
        };
        restoreSelection();
        const ImVec2 viewportBackground(1270.0F, 790.0F);
        for (const auto button : {ImGuiMouseButton_Middle, ImGuiMouseButton_Right}) {
            ImGui::GetIO().AddMousePosEvent(viewportBackground.x, viewportBackground.y);
            frame();
            ImGui::GetIO().AddMouseButtonEvent(button, true);
            frame();
            ImGui::GetIO().AddMouseButtonEvent(button, false);
            frame();
            check(grid.GetSnapshot()->HasSelection() &&
                  grid.GetSnapshot()->GetVertices()[0].selectionWeight == 0.25F,
                  "Middle or right click on the viewport background cleared selection.");
        }
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
        click(viewportBackground.x, viewportBackground.y);
        check(grid.GetSnapshot()->HasSelection() &&
              grid.GetSnapshot()->GetVertices()[0].selectionWeight == 0.25F,
              "Shift-click on the viewport background changed selection.");
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
        frame();
        click(viewportBackground.x, viewportBackground.y);
        check(!grid.GetSnapshot()->HasSelection(),
              "A viewport-background click did not clear the selection.");
        for (const auto& vertex : grid.GetSnapshot()->GetVertices()) {
            check(vertex.selectionWeight == 0.0F,
                  "A viewport-background click left nonzero selection weights.");
        }
        shortcut(ImGuiKey_Z);
        check(grid.GetSnapshot()->HasSelection() &&
              grid.GetSnapshot()->GetVertices()[0].selectionWeight == 0.25F,
              "Undo did not restore the selection cleared from the viewport.");
        shortcut(ImGuiKey_Y);
        check(!grid.GetSnapshot()->HasSelection(),
              "Redo did not clear the selection again.");
        check(ui.IsBrushActive(), "Clearing selection deactivated the Select tool.");

        for (const auto position : {ImVec2(1200.0F, 8.0F), ImVec2(-10.0F, 400.0F),
                                    ImVec2(1290.0F, 400.0F)}) {
            restoreSelection();
            const auto beforeClick = grid.GetSnapshot();
            click(position.x, position.y);
            check(grid.GetSnapshot() == beforeClick,
                  "A click on the menu bar or outside the viewport changed selection.");
        }

        restoreSelection();
        const auto beforeMenu = grid.GetSnapshot();
        selectMenuItem(2, 2, "By value...");
        check(dialogOpen() && grid.GetSnapshot() == beforeMenu,
              "Opening a menu item changed the selection.");
        key(ImGuiKey_Escape);
        check(!dialogOpen() && grid.GetSnapshot() == beforeMenu,
              "Cancelling a menu dialog changed the selection.");

        auto* panel = ImGui::FindWindowByName("###SelectionOptions");
        check(panel != nullptr && panel->Active, "Selection options panel is not visible.");
        const float height = ImGui::GetFrameHeight();
        const ImVec2 widgetPosition(
            panel->DC.CursorStartPos.x + panel->ItemWidthDefault * 0.25F,
            panel->DC.CursorStartPos.y +
                (tool == 0 ? 2.0F * (height + ImGui::GetStyle().ItemSpacing.y) : 0.0F) +
                height * 0.5F);
        ImGui::GetIO().AddMousePosEvent(widgetPosition.x, widgetPosition.y);
        frame();
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame();
        if (tool == 0) {
            check(ImGui::GetCurrentContext()->ActiveId == panel->GetID("Falloff (%)"),
                  "Selection falloff slider was not activated.");
        }
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
        check(grid.GetSnapshot() == beforeMenu,
              "Clicking the selection options panel changed the selection.");
        selectMenuItem(2, 3, "Clear Selection");
        check(!grid.GetSnapshot()->HasSelection(),
              "The Clear Selection menu command did not clear the selection.");
        shortcut(ImGuiKey_Z);
        check(grid.GetSnapshot()->HasSelection() &&
              grid.GetSnapshot()->GetVertices()[0].selectionWeight == 0.25F,
              "Undo did not restore the selection cleared by the menu command.");
    }

    for (const int tool : {0, 1}) {
        for (const bool additive : {false, true}) {
            selectMenuItem(2, tool, tool == 0 ? "Radius Selection" : "Polygon Selection");
            const std::vector<float> original(grid.GetSnapshot()->GetVertices().size(), 0.25F);
            grid.SetSelectionWeights(original);
            renderer.UpdateSelection(grid.GetSnapshot()->GetVertices(), true);
            const auto globeClick = [&](float x, float y) {
                for (int i = 0; i < 25; ++i) {
                    frame();
                }
                click(x, y);
            };
            ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, additive);
            globeClick(640.0F, 350.0F);
            ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
            frame();
            if (tool == 1) {
                globeClick(700.0F, 450.0F);
                selectMenuItem(2, 2, "By value...");
                key(ImGuiKey_Escape);
                globeClick(580.0F, 450.0F);
                key(ImGuiKey_Enter);
            }
            const auto selected = grid.GetSnapshot();
            bool added = false;
            bool outside = false;
            for (const auto& vertex : selected->GetVertices()) {
                added |= vertex.selectionWeight > 0.25F;
                outside |= vertex.selectionWeight == (additive ? 0.25F : 0.0F);
                if (additive) {
                    check(vertex.selectionWeight >= 0.25F,
                          "Shift selection reduced an existing selection weight.");
                }
            }
            check(added && outside, "Selection did not preserve the requested add/replace mode.");
            shortcut(ImGuiKey_Z);
            for (const auto& vertex : grid.GetSnapshot()->GetVertices()) {
                check(vertex.selectionWeight == 0.25F,
                      "Undo did not restore the selection before add/replace.");
            }
            shortcut(ImGuiKey_Y);
            const auto redone = grid.GetSnapshot();
            for (std::size_t i = 0; i < original.size(); ++i) {
                check(redone->GetVertices()[i].selectionWeight ==
                          selected->GetVertices()[i].selectionWeight,
                      "Redo did not restore the add/replace selection.");
            }
            if (tool == 0) {
                selectMenuItem(2, 0, "Radius Selection");
            }
        }
    }

    std::vector<float> valueElevations(grid.GetSnapshot()->GetVertices().size(), 0.0F);
    valueElevations[0] = -100.0F;
    valueElevations[1] = -75.0F;
    valueElevations[2] = 50.0F;
    valueElevations[3] = 100.0F;
    valueElevations[4] = 120.0F;
    grid.SetElevations(valueElevations);
    renderer.UpdateElevations(grid.GetSnapshot()->GetVertices());
    const auto beforeValueSelection = grid.GetSnapshot();
    const auto valueDialog = [&] {
        auto* dialog = ImGui::FindWindowByName("Select By Value");
        check(dialog != nullptr && dialog->Active, "By value dialog did not open.");
        return dialog;
    };
    const auto editValueBound = [&](int row, const char* text) {
        auto* dialog = valueDialog();
        click(dialog->DC.CursorStartPos.x + ImGui::CalcTextSize("Between").x +
                  ImGui::GetStyle().ItemSpacing.x + 30.0F,
              dialog->DC.CursorStartPos.y + row * rowHeight +
                  ImGui::GetFrameHeight() * 0.5F);
        shortcut(ImGuiKey_A);
        ImGui::GetIO().AddInputCharactersUTF8(text);
        frame();
        key(ImGuiKey_Enter);
    };
    const auto valueDialogButton = [&](bool ok) {
        frame();
        frame();
        auto* dialog = valueDialog();
        const float okWidth = ImGui::CalcTextSize("OK").x +
                              ImGui::GetStyle().FramePadding.x * 2.0F;
        const float x = ok ? okWidth * 0.5F :
            okWidth + ImGui::GetStyle().ItemSpacing.x +
                ImGui::CalcTextSize("Cancel").x * 0.5F + ImGui::GetStyle().FramePadding.x;
        click(dialog->DC.CursorStartPos.x + x,
              dialog->DC.CursorPosPrevLine.y + ImGui::GetFrameHeight() * 0.5F);
    };
    selectMenuItem(2, 2, "By value...");
    editValueBound(0, "-100");
    editValueBound(1, "100");
    valueDialogButton(false);
    check(!dialogOpen() && grid.GetSnapshot() == beforeValueSelection,
          "Cancelling By value changed the model or left the dialog open.");
    selectMenuItem(2, 2, "By value...");
    editValueBound(0, "40000");
    valueDialogButton(true);
    check(dialogOpen() && grid.GetSnapshot() == beforeValueSelection,
          "Invalid value bounds changed selection or closed the dialog.");
    editValueBound(0, "100");
    editValueBound(1, "-100");
    valueDialogButton(true);
    check(!dialogOpen(), "OK did not close the By value dialog.");
    const auto byValue = grid.GetSnapshot();
    check(byValue->HasSelection() &&
          byValue->GetVertices()[0].selectionWeight == 0.0F &&
          byValue->GetVertices()[1].selectionWeight == 0.5F &&
          byValue->GetVertices()[2].selectionWeight == 1.0F &&
          byValue->GetVertices()[3].selectionWeight == 0.0F &&
          byValue->GetVertices()[4].selectionWeight == 0.0F,
          "By value dialog did not swap reversed bounds and apply the requested range.");
    shortcut(ImGuiKey_Z);
    check(grid.GetSnapshot()->HasSelection() == beforeValueSelection->HasSelection(),
          "Undo did not restore the previous selection active state.");
    for (std::size_t i = 0; i < valueElevations.size(); ++i) {
        check(grid.GetSnapshot()->GetVertices()[i].selectionWeight ==
                  beforeValueSelection->GetVertices()[i].selectionWeight &&
              grid.GetSnapshot()->GetVertices()[i].elevation == valueElevations[i],
              "Undo By value did not restore selection or changed elevation.");
    }
    shortcut(ImGuiKey_Y);
    for (std::size_t i = 0; i < valueElevations.size(); ++i) {
        check(grid.GetSnapshot()->GetVertices()[i].selectionWeight ==
                  byValue->GetVertices()[i].selectionWeight,
              "Redo did not restore By value selection.");
    }
    selectMenuItem(2, 2, "By value...");
    editValueBound(0, "-100");
    auto* betweenInput = ImGui::GetInputTextState(valueDialog()->GetID("##LowerBound"));
    check(betweenInput != nullptr, "Between label did not precede the lower-bound input.");
    valueDialogButton(false);

    // These filter assertions require bit-exact CPU results, not CPU/GPU numerical parity.
    if (gpuBackend) UIManagerTestAccess::setBackend(ui, ComputeBackendPreference::Cpu);
    const auto fillDialog = [&] {
        auto* dialog = ImGui::FindWindowByName("Fill Filter");
        check(dialog != nullptr && dialog->Active, "Fill filter dialog did not open.");
        return dialog;
    };
    const auto setFillValueToMaximum = [&] {
        auto* dialog = fillDialog();
        ImGui::GetIO().AddMousePosEvent(
            dialog->DC.CursorStartPos.x + dialog->ItemWidthDefault - 1.0F,
            dialog->DC.CursorStartPos.y + rowHeight + ImGui::GetFrameHeight() * 0.5F);
        frame();
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame();
        check(ImGui::GetCurrentContext()->ActiveId == dialog->GetID("Fill value"),
              "Fill value is not controlled by an interactive slider.");
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
    };
    const auto fillDialogApply = [&] {
        frame();
        frame();
        auto* dialog = fillDialog();
        const float buttonWidth = ImGui::CalcTextSize("Apply").x +
                                  ImGui::GetStyle().FramePadding.x * 2.0F;
        click(dialog->DC.CursorStartPos.x + buttonWidth * 0.5F,
              dialog->DC.CursorPosPrevLine.y + ImGui::GetFrameHeight() * 0.5F);
    };
    selectMenuItem(4, 0, "Fill...");
    setFillValueToMaximum();
    fillDialogApply();
    check(!dialogOpen(), "Valid Fill filter did not close its dialog.");
    const auto afterFill = grid.GetSnapshot();
    check(afterFill->GetVertices()[0].elevation == valueElevations[0] &&
          afterFill->GetVertices()[1].elevation == 16346.0F &&
          afterFill->GetVertices()[2].elevation == 32767.0F &&
          afterFill->GetVertices()[4].elevation == valueElevations[4],
          "Fill filter dialog did not blend using selection weights.");
    shortcut(ImGuiKey_Z);
    check(grid.GetSnapshot()->GetVertices()[1].elevation == valueElevations[1] &&
          grid.GetSnapshot()->GetVertices()[2].elevation == valueElevations[2],
          "Undo did not restore terrain after Fill filter.");
    shortcut(ImGuiKey_Y);
    check(grid.GetSnapshot()->GetVertices()[1].elevation == 16346.0F &&
          grid.GetSnapshot()->GetVertices()[2].elevation == 32767.0F,
          "Redo did not reapply the Fill filter.");

    const auto noiseDialog = [&] {
        auto* dialog = ImGui::FindWindowByName("Absolute Magnitude Noise");
        check(dialog != nullptr && dialog->Active, "Absolute Magnitude Noise dialog did not open.");
        return dialog;
    };
    const auto setNoiseAmplitude = [&](bool maximum) {
        auto* dialog = noiseDialog();
        click(dialog->DC.CursorStartPos.x + (maximum ? dialog->ItemWidthDefault - 1.0F : 1.0F),
              dialog->DC.CursorStartPos.y + ImGui::GetFrameHeight() * 0.5F);
    };
    const auto noiseDialogButton = [&](bool apply) {
        frame();
        frame();
        auto* dialog = noiseDialog();
        const float width = ImGui::CalcTextSize("Apply").x +
                            ImGui::GetStyle().FramePadding.x * 2.0F;
        const float x = apply ? width * 0.5F :
            width + ImGui::GetStyle().ItemSpacing.x +
                ImGui::CalcTextSize("Cancel").x * 0.5F + ImGui::GetStyle().FramePadding.x;
        click(dialog->DC.CursorStartPos.x + x,
              dialog->DC.CursorPosPrevLine.y + ImGui::GetFrameHeight() * 0.5F);
    };
    const auto beforeNoiseDialog = grid.GetSnapshot();
    selectMenuItem(4, 2, "Absolute Magnitude Noise...");
    setNoiseAmplitude(true);
    noiseDialogButton(false);
    check(!dialogOpen() && grid.GetSnapshot() == beforeNoiseDialog,
          "Cancelling noise changed terrain or left the dialog open.");
    selectMenuItem(4, 2, "Absolute Magnitude Noise...");
    setNoiseAmplitude(false);
    noiseDialogButton(true);
    check(!dialogOpen() && grid.GetSnapshot() == beforeNoiseDialog,
          "Zero-amplitude noise changed terrain.");
    std::vector<float> noiseTerrain(grid.GetSnapshot()->GetVertices().size(), -1000.0F);
    std::vector<float> noiseWeights(noiseTerrain.size());
    for (std::size_t i = 0; i < noiseWeights.size(); ++i) {
        noiseWeights[i] = i % 3 == 0 ? 0.0F : i % 3 == 1 ? 0.25F : 1.0F;
    }
    for (const bool selected : {false, true}) {
        grid.SetElevations(noiseTerrain);
        grid.SetSelectionWeights(noiseWeights, selected);
        renderer.UploadGrid(*grid.GetSnapshot());
        const auto before = grid.GetSnapshot();
        selectMenuItem(4, 2, "Absolute Magnitude Noise...");
        check(grid.GetSnapshot() == before, "Opening noise applied random variation before Apply.");
        setNoiseAmplitude(true);
        noiseDialogButton(true);
        check(!dialogOpen(), "Noise Apply did not close the dialog.");
        const auto after = grid.GetSnapshot();
        bool positive = false;
        bool negative = false;
        for (std::size_t i = 0; i < noiseTerrain.size(); ++i) {
            const float delta = after->GetVertices()[i].elevation - noiseTerrain[i];
            const double weight = selected ? noiseWeights[i] : 1.0;
            check(std::abs(delta) <= 152.4 * weight + 0.0001,
                  "Noise dialog ignored its amplitude, feet conversion, or selection feathering.");
            positive |= delta > 0.0F;
            negative |= delta < 0.0F;
            check(after->GetVertices()[i].selectionWeight == before->GetVertices()[i].selectionWeight,
                  "Noise changed selection weights.");
        }
        check(positive && negative, "Noise did not apply signed variation.");
        shortcut(ImGuiKey_Z);
        for (std::size_t i = 0; i < noiseTerrain.size(); ++i) {
            check(grid.GetSnapshot()->GetVertices()[i].elevation == noiseTerrain[i],
                  "Undo did not restore terrain before noise.");
        }
        shortcut(ImGuiKey_Y);
        for (std::size_t i = 0; i < noiseTerrain.size(); ++i) {
            check(grid.GetSnapshot()->GetVertices()[i].elevation == after->GetVertices()[i].elevation,
                  "Redo regenerated noise instead of restoring the exact result.");
        }
        check(grid.GetSnapshot()->HasSelection() == selected, "Noise changed selection state.");
        renderer.Draw(256, 256);
        check(glGetError() == GL_NO_ERROR, "Rendering noise produced an OpenGL error.");
    }

    const auto selectErosionItem = [&](int row, const char* label) {
        selectMenuItem(4, 1, "Erosion");
        frame();
        auto& popups = ImGui::GetCurrentContext()->OpenPopupStack;
        check(popups.Size >= 2 && popups.back().Window != nullptr,
              "Filter Erosion did not open a submenu.");
        auto* menu = popups.back().Window;
        ImGui::GetIO().AddMousePosEvent(menu->DC.CursorStartPos.x + 30.0F,
            menu->DC.CursorStartPos.y + row * ImGui::GetTextLineHeightWithSpacing() +
            ImGui::GetTextLineHeight() * 0.5F);
        frame();
        check(ImGui::GetCurrentContext()->HoveredId == menu->GetID(label),
              "Erosion submenu did not contain the expected filter.");
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame();
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
        frame();
    };
    const auto fillBasins = [&] { selectErosionItem(0, "Fill basins..."); };
    std::vector<float> basinTerrain(grid.GetSnapshot()->GetVertices().size(), -20.0F);
    const auto& basinEdges = grid.GetSnapshot()->GetHalfEdges();
    for (const auto& edge : basinEdges) {
        if (edge.originVertex == 0) {
            basinTerrain[static_cast<std::size_t>(
                basinEdges[static_cast<std::size_t>(edge.nextEdge)].originVertex)] = 100.0F;
        }
    }
    basinTerrain[0] = 1.0F;
    std::vector<float> basinSelection(basinTerrain.size(), 0.0F);
    for (const bool selected : {false, true}) {
        basinSelection[0] = selected ? 0.5F : 0.0F;
        grid.SetSelectionWeights(basinSelection, selected);
        grid.SetElevations(basinTerrain);
        renderer.UploadGrid(*grid.GetSnapshot());
        fillBasins();
        check(!dialogOpen(), "Fill basins should run immediately without a settings dialog.");
        const auto filled = grid.GetSnapshot();
        const float expected = selected ? 1.0F + ((100.0F + 1.0e-4F) - 1.0F) * 0.5F
                                        : 100.0F + 1.0e-4F;
        check(filled->GetVertices()[0].elevation == expected &&
              filled->GetVertices()[1].elevation == basinTerrain[1],
              "Fill basins menu did not fill the basin using the current selection.");
        shortcut(ImGuiKey_Z);
        for (std::size_t i = 0; i < basinTerrain.size(); ++i) {
            check(grid.GetSnapshot()->GetVertices()[i].elevation == basinTerrain[i],
                  "Undo did not restore the terrain before Fill basins.");
        }
        shortcut(ImGuiKey_Y);
        check(grid.GetSnapshot()->GetVertices()[0].elevation == expected &&
              grid.GetSnapshot()->HasSelection() == selected &&
              grid.GetSnapshot()->GetVertices()[0].selectionWeight == basinSelection[0],
              "Redo did not restore filled basins or changed the selection.");
        renderer.Draw(256, 256);
        check(glGetError() == GL_NO_ERROR, "Rendering filled basins produced an OpenGL error.");
    }
    std::fill(basinTerrain.begin(), basinTerrain.end(), 32767.0F);
    basinTerrain[0] = 1.0F;
    grid.SetElevations(basinTerrain);
    renderer.UploadGrid(*grid.GetSnapshot());
    fillBasins();
    const auto* basinError = ImGui::FindWindowByName("Fill Basins Error");
    check(dialogOpen() && basinError != nullptr && basinError->Active,
          "Fill basins did not display an error for unrepresentable drainage.");
    for (std::size_t i = 0; i < basinTerrain.size(); ++i) {
        check(grid.GetSnapshot()->GetVertices()[i].elevation == basinTerrain[i],
              "Failed Fill basins partially modified terrain.");
    }
    key(ImGuiKey_Escape);
    check(!dialogOpen(), "Fill basins error could not be dismissed.");

    const auto inciseDialog = [&] {
        auto* dialog = ImGui::FindWindowByName("Incise Flow");
        check(dialog != nullptr && dialog->Active, "Incise Flow parameter dialog did not open.");
        return dialog;
    };
    const auto editInciseParameter = [&](int row, const char* label, const char* text) {
        auto* dialog = inciseDialog();
        click(dialog->DC.CursorStartPos.x + 30.0F,
              dialog->DC.CursorStartPos.y + row * rowHeight + ImGui::GetFrameHeight() * 0.5F);
        check(ImGui::GetCurrentContext()->ActiveId == dialog->GetID(label),
              "Incise Flow parameter is not an editable numeric input.");
        shortcut(ImGuiKey_A);
        ImGui::GetIO().AddInputCharactersUTF8(text);
        frame();
        key(ImGuiKey_Enter);
    };
    const auto inciseDialogButton = [&](bool apply) {
        frame();
        frame();
        auto* dialog = inciseDialog();
        const float applyWidth = ImGui::CalcTextSize("Apply").x +
                                 ImGui::GetStyle().FramePadding.x * 2.0F;
        const float x = apply ? applyWidth * 0.5F :
            applyWidth + ImGui::GetStyle().ItemSpacing.x +
                ImGui::CalcTextSize("Cancel").x * 0.5F + ImGui::GetStyle().FramePadding.x;
        click(dialog->DC.CursorStartPos.x + x,
              dialog->DC.CursorPosPrevLine.y + ImGui::GetFrameHeight() * 0.5F);
    };
    std::vector<float> incisionTerrain(basinTerrain.size(), -20.0F);
    for (std::size_t i = 0; i < incisionTerrain.size(); ++i) {
        if (i % 7 != 0) incisionTerrain[i] = 100.0F + static_cast<float>((i * 193) % 4000);
    }
    grid.SetElevations(incisionTerrain);
    renderer.UploadGrid(*grid.GetSnapshot());
    const auto beforeIncisionDialog = grid.GetSnapshot();
    selectErosionItem(1, "Incise flow...");
    editInciseParameter(0, "Incision rate (m/pass)", "20");
    inciseDialogButton(false);
    check(!dialogOpen() && grid.GetSnapshot() == beforeIncisionDialog,
          "Cancelling Incise Flow changed terrain or left the dialog open.");
    selectErosionItem(1, "Incise flow...");
    editInciseParameter(1, "Reference area (runoff)", "0");
    inciseDialogButton(true);
    check(dialogOpen() && grid.GetSnapshot() == beforeIncisionDialog,
          "Invalid Incise Flow parameters changed terrain or closed the dialog.");
    key(ImGuiKey_Escape);
    check(!dialogOpen(), "Escape did not cancel the incision dialog.");

    grid.SetPlanetRadius(3000.0);
    const InciseFlowSettings incisionSettings{8.0, 4.0, 0.6, 1.2, 2.0};
    InciseFlowFilter incisionFilter;
    incisionFilter.SetSettings(incisionSettings);
    std::vector<float> incisionWeights(incisionTerrain.size(), 0.0F);
    for (std::size_t i = 0; i < incisionWeights.size(); ++i) {
        incisionWeights[i] = i % 5 == 0 ? 0.0F : i % 3 == 0 ? 0.5F : 1.0F;
    }
    for (const bool selected : {false, true}) {
        grid.SetSelectionWeights(incisionWeights, selected);
        grid.SetElevations(incisionTerrain);
        renderer.UploadGrid(*grid.GetSnapshot());
        const auto before = grid.GetSnapshot();
        const auto expected = incisionFilter.Apply(*before, incisionTerrain);
        selectErosionItem(1, "Incise flow...");
        check(grid.GetSnapshot() == before, "Opening Incise Flow ran the filter before Apply.");
        if (!selected) {
            editInciseParameter(0, "Incision rate (m/pass)", "8");
            editInciseParameter(1, "Reference area (runoff)", "4");
            editInciseParameter(2, "Flow exponent (m)", "0.6");
            editInciseParameter(3, "Slope exponent (n)", "1.2");
            editInciseParameter(4, "Precipitation (per vertex)", "2");
        }
        inciseDialogButton(true);
        check(!dialogOpen(), "Valid Incise Flow did not close the dialog.");
        const auto checkIncision = [&](const std::vector<float>& values) {
            const auto snapshot = grid.GetSnapshot();
            for (std::size_t i = 0; i < values.size(); ++i) {
                check(snapshot->GetVertices()[i].elevation == values[i],
                      "Incise Flow dialog, undo or redo produced incorrect elevations.");
                check(snapshot->GetVertices()[i].selectionWeight == before->GetVertices()[i].selectionWeight,
                      "Incise Flow changed selection weights.");
            }
            check(snapshot->HasSelection() == selected, "Incise Flow changed selection state.");
        };
        checkIncision(expected);
        shortcut(ImGuiKey_Z);
        checkIncision(incisionTerrain);
        shortcut(ImGuiKey_Y);
        checkIncision(expected);
        renderer.Draw(256, 256);
        check(glGetError() == GL_NO_ERROR, "Rendering incised flow produced an OpenGL error.");
    }

        const auto precipitonDialog = [&] {
          auto* dialog = ImGui::FindWindowByName("Precipiton Diffusion");
          check(dialog != nullptr && dialog->Active,
              "Precipiton diffusion parameter dialog did not open.");
          return dialog;
        };
        const auto editPrecipitonCoefficient = [&](const char* text) {
          auto* dialog = precipitonDialog();
          click(dialog->DC.CursorStartPos.x + 30.0F,
              dialog->DC.CursorStartPos.y + ImGui::GetFrameHeight() * 0.5F);
          check(ImGui::GetCurrentContext()->ActiveId ==
                dialog->GetID("Diffusion coefficient (km/pass)"),
              "Precipiton coefficient is not an editable numeric input.");
          shortcut(ImGuiKey_A);
          ImGui::GetIO().AddInputCharactersUTF8(text);
          frame();
          key(ImGuiKey_Enter);
        };
        const auto precipitonDialogButton = [&](bool apply) {
          frame();
          frame();
          auto* dialog = precipitonDialog();
          const float applyWidth = ImGui::CalcTextSize("Apply").x +
                           ImGui::GetStyle().FramePadding.x * 2.0F;
          const float x = apply ? applyWidth * 0.5F :
            applyWidth + ImGui::GetStyle().ItemSpacing.x +
                ImGui::CalcTextSize("Cancel").x * 0.5F + ImGui::GetStyle().FramePadding.x;
          click(dialog->DC.CursorStartPos.x + x,
              dialog->DC.CursorPosPrevLine.y + ImGui::GetFrameHeight() * 0.5F);
        };
        grid.SetSelectionWeights(incisionWeights, false);
        grid.SetElevations(incisionTerrain);
        renderer.UploadGrid(*grid.GetSnapshot());
        const auto beforePrecipitonDialog = grid.GetSnapshot();
        selectErosionItem(2, "Precipiton diffusion...");
        editPrecipitonCoefficient("8");
        precipitonDialogButton(false);
        check(!dialogOpen() && grid.GetSnapshot() == beforePrecipitonDialog,
            "Cancelling Precipiton diffusion changed terrain or left the dialog open.");
        selectErosionItem(2, "Precipiton diffusion...");
        editPrecipitonCoefficient("-1");
        precipitonDialogButton(true);
        check(dialogOpen() && grid.GetSnapshot() == beforePrecipitonDialog,
            "Invalid Precipiton diffusion parameters changed terrain or closed the dialog.");
        key(ImGuiKey_Escape);
        check(!dialogOpen(), "Escape did not cancel the Precipiton diffusion dialog.");

        grid.SetPlanetRadius(3000.0);
        PrecipitonFilter precipitonFilter;
        precipitonFilter.SetSettings({0.75});
        for (const bool selected : {false, true}) {
          grid.SetSelectionWeights(incisionWeights, selected);
          grid.SetElevations(incisionTerrain);
          renderer.UploadGrid(*grid.GetSnapshot());
          const auto before = grid.GetSnapshot();
          const auto expected = precipitonFilter.Apply(*before, incisionTerrain);
          selectErosionItem(2, "Precipiton diffusion...");
          check(grid.GetSnapshot() == before,
              "Opening Precipiton diffusion ran the filter before Apply.");
          editPrecipitonCoefficient("0.75");
          precipitonDialogButton(true);
          check(!dialogOpen(), "Valid Precipiton diffusion did not close the dialog.");
          const auto checkPrecipiton = [&](const std::vector<float>& values) {
            const auto snapshot = grid.GetSnapshot();
            for (std::size_t i = 0; i < values.size(); ++i) {
                check(snapshot->GetVertices()[i].elevation == values[i],
                    "Precipiton diffusion dialog, undo or redo produced incorrect elevations.");
                check(snapshot->GetVertices()[i].selectionWeight ==
                      before->GetVertices()[i].selectionWeight,
                    "Precipiton diffusion changed selection weights.");
            }
            check(snapshot->HasSelection() == selected,
                "Precipiton diffusion changed selection state.");
          };
          checkPrecipiton(expected);
          shortcut(ImGuiKey_Z);
          checkPrecipiton(incisionTerrain);
          shortcut(ImGuiKey_Y);
          checkPrecipiton(expected);
          renderer.Draw(256, 256);
          check(glGetError() == GL_NO_ERROR,
              "Rendering precipiton diffusion produced an OpenGL error.");
        }
    grid.SetPlanetRadius(0.001);
    const auto beforeOverflow = grid.GetSnapshot();
    selectErosionItem(1, "Incise flow...");
    editInciseParameter(0, "Incision rate (m/pass)", "1e308");
    inciseDialogButton(true);
    check(dialogOpen() && grid.GetSnapshot() == beforeOverflow,
          "Failed incision did not keep its dialog open and leave terrain unchanged.");
    key(ImGuiKey_Escape);
    check(!dialogOpen(), "Could not dismiss incision after numeric overflow.");
    grid.SetPlanetRadius(6371.0);

    std::vector<float> glacialTerrain(grid.GetSnapshot()->GetVertices().size(), 2600.0F);
    glacialTerrain[0] = -1.0F;
    std::vector<std::uint8_t> glacialMask(glacialTerrain.size(), 1);
    for (std::size_t i = 3; i < glacialMask.size(); i += 5) {
        glacialMask[i] = 0;
        glacialTerrain[i] = -30000.0F;
    }
    grid.SetSelectionWeights(std::vector<float>(glacialTerrain.size(), 1.0F), false);
    grid.SetElevations(glacialTerrain);
    grid.GetElevationLayer().SetValidity(glacialMask);
    renderer.UploadGrid(*grid.GetSnapshot());
    GlacialErosionFilter glacialFilter;
    const auto glacialBefore = grid.GetSnapshot();
    const auto glacialExpected = glacialFilter.Apply(*glacialBefore, glacialTerrain, glacialMask);
    check(glacialExpected != glacialTerrain,
          "Glacial preview fixture did not produce an erosion result.");
    const auto glacialHistoryBefore = ui.GetUndoStack().Size();
    const auto clickGlacialButton = [&](const char* label) {
        frame();
        auto* dialog = ImGui::FindWindowByName("Glacial Erosion");
        check(dialog && dialog->Active, "Glacial Erosion dialog is not active.");
        const auto id = dialog->GetID(label);
        const float y = dialog->DC.CursorPosPrevLine.y + ImGui::GetFrameHeight() * 0.5F;
        for (float x = dialog->InnerRect.Min.x; x < dialog->InnerRect.Max.x; x += 3.0F) {
            ImGui::GetIO().AddMousePosEvent(x, y);
            frame();
            if (ImGui::GetCurrentContext()->HoveredId == id) {
                click(x, y);
                return;
            }
        }
        throw std::runtime_error(std::string("Glacial dialog button was not interactive: ") + label);
    };
    selectErosionItem(4, "Glacial erosion...");
    check(grid.GetSnapshot() == glacialBefore,
          "Opening Glacial erosion changed terrain before Preview.");
    clickGlacialButton("Preview");
    check(grid.GetSnapshot()->GetVertices().size() == glacialExpected.size() &&
          ui.GetUndoStack().Size() == glacialHistoryBefore,
          "Glacial Preview changed history or returned an invalid mesh.");
    for (std::size_t i = 0; i < glacialExpected.size(); ++i) {
        check(grid.GetSnapshot()->GetVertices()[i].elevation == glacialExpected[i],
              "Glacial Preview did not display the CPU filter result.");
    }
    replaceDialogText("Glacial Erosion", "Equator ELA (m)", "2000");
    for (std::size_t i = 0; i < glacialTerrain.size(); ++i) {
        check(grid.GetSnapshot()->GetVertices()[i].elevation == glacialTerrain[i],
              "Changing Glacial parameters did not remove the stale preview.");
    }
    clickGlacialButton("Cancel");
    check(!dialogOpen() && ui.GetUndoStack().Size() == glacialHistoryBefore,
          "Cancelling Glacial preview left the dialog open or changed history.");
    for (std::size_t i = 0; i < glacialTerrain.size(); ++i) {
        check(grid.GetSnapshot()->GetVertices()[i].elevation == glacialTerrain[i],
              "Cancelling Glacial preview did not restore the original terrain.");
    }

    selectErosionItem(4, "Glacial erosion...");
    clickGlacialButton("Preview");
    clickGlacialButton("Apply");
    check(!dialogOpen() && ui.GetUndoStack().Size() == glacialHistoryBefore + 1,
          "Applying Glacial preview did not create one undoable edit.");
    for (std::size_t i = 0; i < glacialExpected.size(); ++i) {
        check(grid.GetSnapshot()->GetVertices()[i].elevation == glacialExpected[i],
              "Applying Glacial preview changed its displayed result.");
    }
    shortcut(ImGuiKey_Z);
    for (std::size_t i = 0; i < glacialTerrain.size(); ++i) {
        check(grid.GetSnapshot()->GetVertices()[i].elevation == glacialTerrain[i],
              "Undo did not restore the terrain before Glacial preview.");
    }
    shortcut(ImGuiKey_Y);
    for (std::size_t i = 0; i < glacialExpected.size(); ++i) {
        check(grid.GetSnapshot()->GetVertices()[i].elevation == glacialExpected[i],
              "Redo did not restore the exact Glacial preview result.");
    }
    grid.GetElevationLayer().SetValidity(std::vector<std::uint8_t>(glacialMask.size(), 1));
    if (gpuBackend) UIManagerTestAccess::setBackend(ui, ComputeBackendPreference::Gpu);

        std::vector<float> meshSelection(grid.GetSnapshot()->GetVertices().size(), 1.0F);
        std::vector<float> uniformTerrain(meshSelection.size(), 250.0F);
        std::vector<std::uint8_t> meshValidity(meshSelection.size(), 1);
        for (std::size_t i = 0; i < meshValidity.size(); ++i) {
            if (grid.GetSnapshot()->GetVertices()[i].position.x < 0.0F) {
                meshValidity[i] = 0;
                uniformTerrain[i] = -3000.0F;
            }
        }
        grid.SetSelectionWeights(meshSelection, true);
        grid.SetElevations(uniformTerrain);
        grid.GetElevationLayer().SetValidity(meshValidity);
        renderer.UploadGrid(*grid.GetSnapshot());
        const auto layersBeforeRefinement = grid.GetLayerStates();
        const auto checkLayerData = [&](const auto& states) {
            const auto actual = grid.GetLayerStates();
            check(actual.size() == states.size(), "Adaptive mesh history changed the layer count.");
            for (std::size_t i = 0; i < actual.size(); ++i) {
                check(actual[i].name == states[i].name && actual[i].values == states[i].values &&
                      actual[i].validity == states[i].validity,
                      "Adaptive mesh history did not restore all layers exactly.");
            }
        };
        const auto beforeRefinement = grid.GetSnapshot()->GetVertices().size();
        selectMenuItem(5, 0, "Refine Selection");
        const auto afterRefinement = grid.GetSnapshot()->GetVertices().size();
        check(afterRefinement > beforeRefinement * 2,
            "Mesh menu did not refine the selected region.");
        const auto refinedValuesSpan = grid.GetElevationLayer().GetValues();
        const std::vector<float> refinedValues(refinedValuesSpan.begin(), refinedValuesSpan.end());
        const auto refinedMaskSpan = grid.GetElevationLayer().GetValidity();
        const std::vector<std::uint8_t> refinedMask(refinedMaskSpan.begin(), refinedMaskSpan.end());
        const auto layersAfterRefinement = grid.GetLayerStates();
        check(std::count(refinedMask.begin(), refinedMask.end(), 0) > 0,
              "Refinement lost no-data coverage.");
        for (std::size_t i = 0; i < refinedValues.size(); ++i) {
            if (refinedMask[i]) {
                check(std::abs(refinedValues[i] - 250.0F) < 0.01F,
                      "Refinement interpolated a no-data placeholder.");
            }
        }
        shortcut(ImGuiKey_Z);
        check(grid.GetSnapshot()->GetVertices().size() == beforeRefinement,
            "Undo did not restore the mesh before refinement.");
        check(std::equal(meshValidity.begin(), meshValidity.end(),
                         grid.GetElevationLayer().GetValidity().begin()) &&
              std::equal(uniformTerrain.begin(), uniformTerrain.end(),
                         grid.GetElevationLayer().GetValues().begin()),
              "Undo did not restore pre-refinement layer values and validity.");
        checkLayerData(layersBeforeRefinement);
        shortcut(ImGuiKey_Y);
            check(grid.GetSnapshot()->GetVertices().size() == afterRefinement,
            "Redo did not restore the refined mesh.");
        check(std::equal(refinedMask.begin(), refinedMask.end(),
                         grid.GetElevationLayer().GetValidity().begin()) &&
              std::equal(refinedValues.begin(), refinedValues.end(),
                         grid.GetElevationLayer().GetValues().begin()),
              "Redo did not restore refined layer values and validity.");
        checkLayerData(layersAfterRefinement);
        selectMenuItem(5, 1, "Coarsen Flat Selection");
                check(grid.GetSnapshot()->GetVertices().size() == beforeRefinement,
                    "Coarsening after refinement did not restore the prior sampling density.");
        shortcut(ImGuiKey_Z);
            check(grid.GetSnapshot()->GetVertices().size() == afterRefinement,
            "Undo did not restore the mesh before coarsening.");
        check(std::equal(refinedMask.begin(), refinedMask.end(),
                         grid.GetElevationLayer().GetValidity().begin()) &&
              std::equal(refinedValues.begin(), refinedValues.end(),
                         grid.GetElevationLayer().GetValues().begin()),
              "Undo did not restore values and validity before coarsening.");
        checkLayerData(layersAfterRefinement);
        grid.GetElevationLayer().SetValidity(std::vector<std::uint8_t>(afterRefinement, 1));

    const auto selectExport = [&](bool image = false) {
        selectMenuItem(0, 3, "Export");
        frame();
        const auto& popups = ImGui::GetCurrentContext()->OpenPopupStack;
        check(popups.Size >= 2 && popups.back().Window != nullptr,
              "File Export did not open a submenu.");
        auto* menu = popups.back().Window;
        const auto* label = image ? "Export Image..." : "Export data...";
        const float x = menu->DC.CursorStartPos.x + 20;
        const float y = menu->DC.CursorStartPos.y +
            (image ? ImGui::GetTextLineHeightWithSpacing() : 0) +
            ImGui::GetTextLineHeight() * 0.5F;
        ImGui::GetIO().AddMousePosEvent(x, y);
        frame();
        check(ImGui::GetCurrentContext()->HoveredId == menu->GetID(label),
              "Export submenu is missing the requested export action.");
        click(x, y);
        frame();
    };
    const auto beforePlanet = grid.GetSnapshot();
    selectMenuItem(0, 4, "Planet...");
    planetTab("Geometry");
    replaceDialogText("Planet", "Planet radius (km)", "0");
    clickDialogItem("Planet", "Apply");
    check(dialogOpen() && grid.GetSnapshot() == beforePlanet,
          "Invalid planet radius was accepted or changed terrain.");
    replaceDialogText("Planet", "Planet radius (km)", "3000");
    planetTab("Metadata");
    replaceDialogText("Planet", "Description", "Project description");
    replaceDialogText("Planet", "Author", "Project author");
    clickDialogItem("Planet", "Apply");
    check(grid.GetMetadata().author == "Project author" &&
          grid.GetMetadata().description == "Project description" &&
          grid.GetMetadata().savedAt.empty(),
          "Metadata dialog did not apply author/description or changed the save date.");
    check(grid.GetSnapshot()->GetOptions().planetRadius == 3000.0 &&
          grid.GetSnapshot()->GetTriangleIndices() == beforePlanet->GetTriangleIndices(),
          "Planet geometry did not apply radius without regenerating the grid.");
    for (std::size_t i = 0; i < beforePlanet->GetVertices().size(); ++i) {
        const auto& before = beforePlanet->GetVertices()[i];
        const auto& after = grid.GetSnapshot()->GetVertices()[i];
        check(before.position == after.position && before.elevation == after.elevation &&
              before.selectionWeight == after.selectionWeight,
              "Changing planet radius modified terrain or selection.");
    }
    shortcut(ImGuiKey_Z);
    check(grid.GetSnapshot()->GetOptions().planetRadius == 3000.0,
          "Undoing a mesh edit reverted the planet radius.");
    shortcut(ImGuiKey_Y);
    check(grid.GetSnapshot()->GetOptions().planetRadius == 3000.0,
          "Redoing a mesh edit reverted the planet radius.");
    grid.GetElevationLayer().SetValidity(
        std::vector<std::uint8_t>(grid.GetSnapshot()->GetVertices().size(), 1));
    selectMenuItem(0, 4, "Planet...");
    planetTab("Metadata");
    replaceDialogText("Planet", "Author", "Cancelled author");
    planetTab("Geometry");
    replaceDialogText("Planet", "Planet radius (km)", "2000");
    key(ImGuiKey_Escape);
    check(grid.GetMetadata().author == "Project author" &&
          grid.GetSnapshot()->GetOptions().planetRadius == 3000.0,
          "Cancelling metadata edits changed the project.");
    shortcut(ImGuiKey_S);
    check(ImGui::FindWindowByName("Project File")->Active,
          "Saving an untitled project did not request a filename.");
        picker.button(ImGui::FindWindowByName("Project File"), "Browse...");
        check(ImGui::GetCurrentContext()->OpenPopupStack.Size == 2,
            "Project picker did not open above the project dialog.");
        picker.text(picker.top(), "##file_input", "chosen##project.OSWALD");
        picker.button(picker.top(), "Save");
        check(ImGui::GetCurrentContext()->OpenPopupStack.Size == 1 &&
            UIManagerTestAccess::projectDirectory(ui) == temporary.path.string() &&
            UIManagerTestAccess::projectFileName(ui) == "chosen##project.OSWALD",
            "Project picker did not preserve the chosen folder and filename.");
        picker.button(ImGui::FindWindowByName("Project File"), "Browse...");
        picker.button(picker.top(), "Cancel");
        check(ImGui::GetCurrentContext()->OpenPopupStack.Size == 1 &&
            UIManagerTestAccess::projectFileName(ui) == "chosen##project.OSWALD",
            "Cancelling the project picker changed the filename or closed its parent.");
    replaceDialogText("Project File", "File name", "ui.oswald");
    clickDialogItem("Project File", "Save");
    check(!dialogOpen() && std::filesystem::exists(temporary.path / "ui.oswald"),
          "Save dialog failed to write the selected project.");
    const auto savedSnapshot = grid.GetSnapshot();
    auto saved = ProjectFile::Load(temporary.path / "ui.oswald");
    check(saved->GetMetadata().author == "Project author" &&
          saved->GetSnapshot()->GetOptions().planetRadius == 3000.0 &&
          !saved->GetMetadata().savedAt.empty(),
          "UI save failed to persist metadata and the save date.");
    auto updatedMetadata = grid.GetMetadata();
    updatedMetadata.author = "Updated author";
    grid.SetMetadata(std::move(updatedMetadata));
    shortcut(ImGuiKey_S);
    check(!dialogOpen() &&
          ProjectFile::Load(temporary.path / "ui.oswald")->GetMetadata().author == "Updated author",
          "Save did not reuse the existing project filename.");
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
    shortcut(ImGuiKey_S);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
    frame();
    clickDialogItem("Project File", "Save");
    check(ImGui::FindWindowByName("Overwrite File?") &&
          ImGui::FindWindowByName("Overwrite File?")->Active,
          "Save As did not ask before replacing an existing file.");
    key(ImGuiKey_Escape);
    check(ImGui::FindWindowByName("Project File")->Active,
          "Cancelling overwrite unexpectedly closed Save As.");
    replaceDialogText("Project File", "File name", "copy.oswald");
    clickDialogItem("Project File", "Save");
    check(std::filesystem::exists(temporary.path / "copy.oswald"), "Save As did not write a copy.");
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
    shortcut(ImGuiKey_S);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
    frame();
    clickDialogItem("Project File", "Save");
    clickDialogItem("Overwrite File?", "Replace");
    check(!dialogOpen() && ProjectFile::Load(temporary.path / "copy.oswald")->GetMetadata().author ==
          "Updated author", "Confirmed overwrite did not save and close both dialogs.");
        std::filesystem::copy_file(temporary.path / "ui.oswald", temporary.path / "ui##picked.oswald");
        shortcut(ImGuiKey_O);
        picker.button(ImGui::FindWindowByName("Project File"), "Browse...");
        picker.row(2); // images, copy.oswald, ui##picked.oswald, ui.oswald
        picker.button(picker.top(), "Open");
        check(ImGui::GetCurrentContext()->OpenPopupStack.Size == 1 &&
            UIManagerTestAccess::projectDirectory(ui) == temporary.path.string() &&
            UIManagerTestAccess::projectFileName(ui) == "ui##picked.oswald",
            "Project Open picker did not transfer the selected filename to its parent.");
            picker.button(ImGui::FindWindowByName("Project File"), "Cancel");
    shortcut(ImGuiKey_O);
    replaceDialogText("Project File", "File name", "images/broken.png");
    clickDialogItem("Project File", "Open");
    check(dialogOpen() && grid.GetSnapshot() == savedSnapshot,
          "Opening an invalid project closed the dialog or changed the model.");
    replaceDialogText("Project File", "File name", "ui.oswald");
    clickDialogItem("Project File", "Open");
    check(!dialogOpen() && grid.GetMetadata().author == "Updated author" &&
          grid.GetSnapshot()->GetVertices().size() == savedSnapshot->GetVertices().size(),
          "Project Open did not restore the saved model and metadata.");
    const auto openedSnapshot = grid.GetSnapshot();
    shortcut(ImGuiKey_Z);
    check(grid.GetSnapshot() == openedSnapshot, "Project Open retained the previous undo history.");
    selectExport();
    replaceDialogText("Project File", "File name", "ui.png");
    replaceDialogText("Project File", "Width (pixels)", "64");
    clickDialogItem("Project File", "Export");
    check(!dialogOpen() && std::filesystem::exists(temporary.path / "ui.png") &&
          ElevationRaster::Load(temporary.path / "ui.png").GetWidth() == 2048,
          "Export dialog did not write a loadable image.");
    const auto tiff = temporary.path / "ui.TIFF";
    const auto tiffOutputs = ElevationRaster::ExportPaths(tiff);
    std::ofstream(tiffOutputs[1]) << "Existing world file";
    selectExport();
    replaceDialogText("Project File", "File name", "ui.TIFF");
    clickDialogItem("Project File", "Export");
    check(ImGui::FindWindowByName("Overwrite File?")->Active && !std::filesystem::exists(tiff),
          "TIFF export did not ask before replacing an existing sidecar alone.");
    key(ImGuiKey_Escape);
    check(ImGui::FindWindowByName("Project File")->Active && !std::filesystem::exists(tiff),
          "Cancelling TIFF overwrite wrote output or closed the export dialog.");
    clickDialogItem("Project File", "Export");
    clickDialogItem("Overwrite File?", "Replace");
    check(!dialogOpen() && ElevationRaster::Load(tiff).GetWidth() == 2048 &&
          std::filesystem::exists(tiffOutputs[1]) && std::filesystem::exists(tiffOutputs[2]),
          "Confirmed TIFF export did not write the image and both georeferencing sidecars.");
    selectExport();
    replaceDialogText("Project File", "File name", "no-extension");
    clickDialogItem("Project File", "Export");
    check(!dialogOpen() && std::filesystem::exists(temporary.path / "no-extension.tif") &&
          std::filesystem::exists(temporary.path / "no-extension.tif.aux.xml"),
          "TIFF filename editing did not retain the selected export format.");
    check(grid.GetSnapshot() == openedSnapshot, "TIFF export changed the project.");
    grid.SetElevations(std::vector<float>(grid.GetSnapshot()->GetVertices().size(), -1234.75F));
    const auto precisionSnapshot = grid.GetSnapshot();
    renderer.UploadGrid(*grid.GetSnapshot());
    for (int type = 0; type < 3; ++type) {
        selectExport();
        clickDialogItem("Project File", "TIFF samples");
        frame();
        ImGuiWindow* sampleCombo = nullptr;
        for (auto* window : ImGui::GetCurrentContext()->Windows) {
            if (window->Active && std::string_view(window->Name).starts_with("##Combo_")) {
                sampleCombo = window;
                break;
            }
        }
        check(sampleCombo != nullptr, "TIFF sample selection did not open a combo.");
        click(sampleCombo->DC.CursorStartPos.x + 10,
              sampleCombo->DC.CursorStartPos.y + type * ImGui::GetTextLineHeightWithSpacing() +
              ImGui::GetTextLineHeight() * 0.5F);
        const auto name = std::string("sample-type-") + std::to_string(type) + ".tif";
        replaceDialogText("Project File", "File name", name.c_str());
        clickDialogItem("Project File", "Export");
        check(!dialogOpen(), "Choosing TIFF sample precision did not allow export.");
        const auto values = ElevationRaster::Load(temporary.path / name)
                                .SampleElevations(*grid.GetSnapshot());
        const float expected = type == 0 ?
            -32767.0F + std::round((-1234.75F + 32767.0F) / 65534.0F * 255) / 255 * 65534.0F :
            type == 1 ? -1235.0F : -1234.75F;
        check(std::abs(values.front() - expected) < 0.001F,
              "TIFF precision combo did not export the chosen sample representation.");
    }
    check(grid.GetSnapshot() == precisionSnapshot, "TIFF precision export changed the project.");
    grid.SetSelectionWeights(std::vector<float>(grid.GetSnapshot()->GetVertices().size(), 0.25F), true);
    const auto imageSnapshot = grid.GetSnapshot();
    renderer.UploadGrid(*imageSnapshot);
    const auto& activeLayer = grid.GetActiveLayer();
    const auto maps = std::filesystem::path(OSWALD_RESOURCE_DIR) / "assets/colormaps";
    const auto map = ColorMap::Load(maps / activeLayer.GetColorMap());
    const auto selectionMap = ColorMap::Load(maps / activeLayer.GetSelectionColorMap());
    const auto exportedImage = temporary.path / "map-image.png";
    const auto expectedImage = temporary.path / "expected-image.png";
    const auto checkExportedImage = [&](bool selection) {
        ElevationRaster::ExportImage(expectedImage, grid, map, selection ? &selectionMap : nullptr, 64, 32);
        std::ifstream actual(exportedImage, std::ios::binary);
        std::ifstream expected(expectedImage, std::ios::binary);
        check(actual && expected &&
              std::string((std::istreambuf_iterator<char>(actual)), {}) ==
              std::string((std::istreambuf_iterator<char>(expected)), {}),
              "Image export dialog did not use active colourmaps and the selection option.");
    };
    selectExport(true);
    replaceDialogText("Project File", "File name", "map-image.png");
    clickDialogItem("Project File", "Export");
    check(!dialogOpen(), "Export Image did not write and close its dialog.");
    checkExportedImage(false);
    selectExport(true);
    clickDialogItem("Project File", "Include selection highlighting");
    replaceDialogText("Project File", "File name", "map-image.png");
    clickDialogItem("Project File", "Export");
    check(ImGui::FindWindowByName("Overwrite File?")->Active,
          "Image export did not confirm replacement of an existing image.");
    clickDialogItem("Overwrite File?", "Replace");
    check(!dialogOpen(), "Confirmed image export did not close its dialogs.");
    checkExportedImage(true);
    selectExport();
    replaceDialogText("Project File", "File name", "data-after-image.tif");
    clickDialogItem("Project File", "Export");
    check(!dialogOpen() && ElevationRaster::Load(temporary.path / "data-after-image.tif")
              .SampleElevations(*imageSnapshot).front() == -1234.75F,
          "Image export changed the data export precision or output mode.");
    check(grid.GetSnapshot() == imageSnapshot, "Image export changed the project or selection.");
    selectMenuItem(0, 0, "Open");
    check(ImGui::FindWindowByName("Project File")->Active,
          "File menu Open did not open the project browser.");
    key(ImGuiKey_Escape);
    check(grid.GetSnapshot() == imageSnapshot, "Cancelling Open changed the project.");

    // Scripted brush library: load, save, overwrite, export and import.
    const auto library = temporary.path / "brushes";
    std::filesystem::create_directories(library);
    BrushScriptFile libraryFile{"ridges", "Ridged relief",
                                "ridged(x, y, z, 3, 2, 0.5, 5)"};
    libraryFile.Save(library / "ridges.toml");
    BrushScriptFile importedFile{"imported", "From elsewhere", "simplex(x, y, z)\n* 0.5",
                                 ScriptedBrushSettings::Output::Elevation};
    importedFile.Save(temporary.path / "outside.toml");
    ui.SetBrushScriptDirectory(library);
    selectMenuItem(3, 8, "Custom");
    ImGui::SetWindowPos("###BrushParameters", ImVec2(40.0F, 40.0F));
    ImGui::SetWindowSize("###BrushParameters", ImVec2(560.0F, 720.0F));
    const auto replacePanelText = [&](const char* label, const char* text, int parameterIndex = -1) {
        panelClick(label, parameterIndex);
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
        key(ImGuiKey_A);
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
        ImGui::GetIO().AddInputCharactersUTF8(text);
        frame();
        if (std::string_view(label) != "##BrushScript") {
            key(ImGuiKey_Tab);
        }
    };
    panelClick("##ScriptLibrary");
    frame();
    frame();
    {
        const auto& popups = ImGui::GetCurrentContext()->OpenPopupStack;
        check(!popups.empty() && popups.back().Window != nullptr,
              "Script library list did not open.");
        auto* list = popups.back().Window;
        click(list->DC.CursorStartPos.x + 10.0F,
              list->DC.CursorStartPos.y + ImGui::GetTextLineHeight() * 0.5F);
    }
    // Choosing an item from the dropdown immediately loads it; saving a copy checks the script.
    replacePanelText("Name", "ridges copy");
    panelClick("Save to library");
    const auto copy = BrushScriptFile::Load(library / "ridges_copy.toml");
    check(copy.name == "ridges copy" && copy.description == "Ridged relief" &&
          copy.script == "ridged(x, y, z, 3, 2, 0.5, 5)" &&
          copy.output == ScriptedBrushSettings::Output::Normalized,
          "Loading from the library and saving under a new name lost the script.");
    replacePanelText("Description", "Changed");
    panelClick("Save to library");
    check(ImGui::FindWindowByName("Replace Brush Script?")->Active,
          "Saving over a library script did not ask for confirmation.");
    clickDialogItem("Replace Brush Script?", "Replace");
    check(BrushScriptFile::Load(library / "ridges_copy.toml").description == "Changed",
          "Confirmed library overwrite did not save.");

    panelClick("Export...");
    check(ImGui::FindWindowByName("Project File")->Active, "Export did not open a file browser.");
    replaceDialogText("Project File", "File name", "exported");
    clickDialogItem("Project File", "Export");
    check(!dialogOpen() && BrushScriptFile::Load(library / "exported.toml").name == "ridges copy",
          "Exporting a brush script did not write a .toml file.");

    panelClick("Import...");
    replaceDialogText("Project File", "File name", (temporary.path / "outside.toml").string().c_str());
    clickDialogItem("Project File", "Import");
    check(!dialogOpen(), "Importing a brush script did not close the browser.");
    panelClick("Save to library");
    const auto imported = BrushScriptFile::Load(library / "imported.toml");
    check(imported.description == "From elsewhere" && imported.script == "simplex(x, y, z)\n* 0.5" &&
          imported.output == ScriptedBrushSettings::Output::Elevation,
          "Imported brush script did not replace the editor contents and output mode.");

    const auto parameterized = BrushScriptFile::Parse(
        "name='parameterized'\noutput='elevation'\nscript=\"frequency + octaves + offset\"\n"
        "[[parameter]]\nname='frequency'\ntype='float'\ncontrol='slider'\n"
        "min=0.1\nmax=100\nscale='log'\ndefault=4\n"
        "[[parameter]]\nname='octaves'\ntype='integer'\ncontrol='spin'\n"
        "min=0\nmax=30\ndefault=5\n"
        "[[parameter]]\nname='mode'\ntype='choice'\nchoices=['one','two']\ndefault='one'\n"
        "[[parameter]]\nname='offset'\ntype='float'\ncontrol='text'\n"
        "min=-10\nmax=10\ndefault=0.25\n");
    const auto importScript = [&](const BrushScriptFile& file) {
        file.Save(temporary.path / "outside.toml");
        panelClick("Import...");
        replaceDialogText("Project File", "File name", (temporary.path / "outside.toml").string().c_str());
        clickDialogItem("Project File", "Import");
        check(!dialogOpen(), "Importing a parameterized script did not close the browser.");
    };
    importScript(parameterized);
    panelClick("Script output");
    frame();
    {
        const auto* list = ImGui::FindWindowByName("##Combo_00");
        check(list && list->Active, "Script output choice did not open.");
        click(list->DC.CursorStartPos.x + 10.0F,
              list->DC.CursorStartPos.y + ImGui::GetTextLineHeight() * 0.5F);
    }
    check(UIManagerTestAccess::scriptedBrush(ui).GetSettings().output ==
              ScriptedBrushSettings::Output::Normalized, "Script output did not select normalized.");
    CameraController scriptCamera;
    RouteScroll(&ui, scriptCamera, 0.0, 1.0, true, false, false, false);
    frame();
    check(UIManagerTestAccess::scriptedBrush(ui).GetSettings().output ==
              ScriptedBrushSettings::Output::Elevation, "Script output did not respond to Shift+wheel.");
    const auto sliderPoint = panelClick("###ScriptParameter", 0);
    auto* panel = ImGui::FindWindowByName("###BrushParameters");
    const float midpoint = panel->DC.CursorStartPos.x + panel->ItemWidthDefault * 0.5F;
    click(midpoint, sliderPoint.y);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
    click(midpoint, sliderPoint.y);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
    frame();
    const int parameterIndex = 0;
    const auto sliderId = ImHashStr("###ScriptParameter", 0,
        ImHashData(&parameterIndex, sizeof(parameterIndex), panel->IDStack.back()));
    const auto* sliderInput = ImGui::GetInputTextState(sliderId);
    check(sliderInput != nullptr, "Parameterized slider did not allow numeric input.");
    const auto midpointValue = std::stod(sliderInput->TextA.Data);
    check(midpointValue > 2.8 && midpointValue < 3.6,
          "Logarithmic slider midpoint was not the geometric mean of its bounds.");
    key(ImGuiKey_Escape);
    panelClick("###ScriptParameter", 1);
    panelClick("###ScriptParameter", 2);
    {
        const auto& popups = ImGui::GetCurrentContext()->OpenPopupStack;
        check(!popups.empty() && popups.back().Window != nullptr,
              "Choice parameter did not open a dropdown.");
        const auto* list = popups.back().Window;
        click(list->DC.CursorStartPos.x + 10.0F,
              list->DC.CursorStartPos.y + ImGui::GetTextLineHeightWithSpacing() +
                  ImGui::GetTextLineHeight() * 0.5F);
    }
    replacePanelText("###ScriptParameter", "8", 3);
    const char* editedScript = "mode == 'two' ? offset + octaves : frequency";
    replacePanelText("##BrushScript", editedScript);
    panelClick("Compile");
    replacePanelText("##BrushScript", "unknownParameter");
    panelClick("Compile");
    panelClick("Revert");
    panelClick("Save to library");
    auto savedParameters = BrushScriptFile::Load(library / "parameterized.toml");
    check(savedParameters.parameters == parameterized.parameters &&
          savedParameters.script == editedScript,
          "Editing/compiling/reverting the script lost definitions or changed file defaults.");

    auto replacement = BrushScriptFile::Parse(
        "name='parameterized'\nscript='replacement'\n"
        "[[parameter]]\nname='replacement'\ntype='integer'\ncontrol='slider'\n"
        "min=-2147483648\nmax=2147483647\ndefault=9\n"
        "[[parameter]]\nname='amount'\ntype='float'\ncontrol='spin'\nmin=0\nmax=1\ndefault=0.5\n");
    replacement.Save(library / "parameterized.toml");
    panelClick("Load");
    panelClick("###ScriptParameter", 0);
    panelClick("###ScriptParameter", 1);
    replacePanelText("Name", "reloaded");
    panelClick("Save to library");
    const auto reloaded = BrushScriptFile::Load(library / "reloaded.toml");
    check(reloaded.parameters == replacement.parameters && reloaded.script == replacement.script,
          "Reload did not replace custom controls using externally edited definitions.");

    auto failed = parameterized;
    failed.name = "failed";
    failed.script = "unknownParameter";
    importScript(failed);
    panelClick("Revert");
    panelClick("Save to library");
    const auto reverted = BrushScriptFile::Load(library / "failed.toml");
    check(reverted.parameters == reloaded.parameters && reverted.script == reloaded.script,
          "Reverting a failed load did not restore the active script and parameter definitions.");

    importScript(BrushScriptFile{"legacy", "", "1"});
    panelClick("Save to library");
    check(BrushScriptFile::Load(library / "legacy.toml").parameters.empty(),
          "Loading a legacy script did not remove the previous custom controls.");

    auto menuBrush = BrushScriptFile::Parse(
        "name='File brush'\napplication='elevation'\nscript='amount'\n"
        "[[parameter]]\nname='amount'\ntype='float'\ncontrol='slider'\nmin=0\nmax=100\ndefault=20");
    menuBrush.Save(library / "menu.toml");
    BrushScriptFile{"Broken expression", "", "unknownFunction(1)"}.Save(library / "bad_expression.toml");
    BrushScriptFile{"Custom", "", "999"}.Save(library / "reserved.toml");
    std::ofstream(library / "invalid.toml") << "name = ";
    selectMenuItem(3, 0, "Refresh brushes");
    selectMenuItem(3, 0, "File brush");
    check(ImGui::FindWindowByName("###BrushParameters")->Active,
          "A TOML-defined tool did not open its parameter panel.");
    panelClick("###ScriptParameter", 0);
    selectMenuItem(3, 0, "Custom");
    panelClick("Export...");
    replaceDialogText("Project File", "File name", (library / "custom_preserved.toml").string().c_str());
    clickDialogItem("Project File", "Export");
    const auto preserved = BrushScriptFile::Load(library / "custom_preserved.toml");
    check(preserved.name == "legacy" && preserved.script == "1" && preserved.parameters.empty(),
          "Refreshing the menu or using a preset replaced the Custom editor.");

    menuBrush.name = "Renamed file brush";
    menuBrush.Save(library / "menu.toml");
    selectMenuItem(3, 0, "Refresh brushes");
    selectMenuItem(3, 0, "Renamed file brush");
    const auto toolsMenuHas = [&](const char* label) {
        auto* bar = ImGui::FindWindowByName("##MainMenuBar");
        float x = bar->DC.CursorStartPos.x + ImGui::GetStyle().ItemSpacing.x * 0.5F;
        for (const auto* name : {"File", "Automation", "Help", "Edit", "Select"}) {
            x += ImGui::CalcTextSize(name).x + ImGui::GetStyle().ItemSpacing.x * 2.0F;
        }
        click(x + ImGui::CalcTextSize("Brushes").x * 0.5F, bar->Pos.y + bar->Size.y * 0.5F);
        frame();
        auto* popup = ImGui::GetCurrentContext()->OpenPopupStack.back().Window;
        bool found = false;
        for (float y = popup->InnerRect.Min.y + 1; y < popup->InnerRect.Max.y; y += 2) {
            ImGui::GetIO().AddMousePosEvent(popup->DC.CursorStartPos.x + 20, y);
            frame();
            if (ImGui::GetCurrentContext()->HoveredId == popup->GetID(label)) {
                found = true;
                break;
            }
        }
        ImGui::GetIO().AddMousePosEvent(1200, 750);
        ImGui::ClosePopupsOverWindow(nullptr, false);
        frame();
        return found;
    };
    check(!toolsMenuHas("File brush") && !toolsMenuHas("Broken expression") &&
          toolsMenuHas("Brush errors"),
          "Brushes retained a removed name, exposed a broken script, or hid library errors.");

    std::vector<float> original(grid.GetSnapshot()->GetVertices().size(), 100.0F);
    std::vector<float> feather(original.size());
    for (std::size_t i = 0; i < feather.size(); ++i) {
        feather[i] = static_cast<float>(i % 5) / 4.0F;
    }
    grid.SetElevations(original);
    grid.SetSelectionWeights(feather);
    renderer.UploadGrid(*grid.GetSnapshot());
    std::vector<std::vector<float>> otherLayers;
    for (const auto& layer : grid.GetLayers()) {
        if (layer.get() != &grid.GetElevationLayer()) {
            const auto values = layer->GetValues();
            otherLayers.emplace_back(values.begin(), values.end());
        }
    }
    // The library brush must use current controls, not its file defaults.
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
    panelClick("###ScriptParameter", 0);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
    key(ImGuiKey_A);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
    ImGui::GetIO().AddInputCharactersUTF8("80");
    key(ImGuiKey_Enter);
    panelClick("Fill selection");
    const auto filled = grid.GetSnapshot();
    for (std::size_t i = 0; i < original.size(); ++i) {
        check(filled->GetVertices()[i].elevation == 100.0F - 20.0F * feather[i] &&
              filled->GetVertices()[i].selectionWeight == feather[i],
              "Library fill did not use current parameters or preserve selection feathering.");
    }
    std::size_t otherIndex = 0;
    for (const auto& layer : grid.GetLayers()) {
        if (layer.get() != &grid.GetElevationLayer()) {
            check(std::ranges::equal(layer->GetValues(), otherLayers[otherIndex++]),
                  "Selection fill modified an inactive layer.");
        }
    }
    shortcut(ImGuiKey_Z);
    for (std::size_t i = 0; i < original.size(); ++i) {
        check(grid.GetSnapshot()->GetVertices()[i].elevation == original[i],
              "Selection fill was not undone in one action.");
    }
    shortcut(ImGuiKey_Y);
    for (std::size_t i = 0; i < original.size(); ++i) {
        check(grid.GetSnapshot()->GetVertices()[i].elevation == filled->GetVertices()[i].elevation,
              "Redo did not restore the selection fill.");
    }

    selectMenuItem(3, 0, "Custom");
    auto customFill = BrushScriptFile::Parse(
        "name='Custom fill'\napplication='delta'\ncontinuous=true\nscript='rate * elapsed'");
    importScript(customFill);
    grid.SetSelectionWeights(feather, false);
    grid.SetElevations(original);
    renderer.UploadGrid(*grid.GetSnapshot());
    panelClick("Fill selection");
    for (const auto& vertex : grid.GetSnapshot()->GetVertices()) {
        check(vertex.elevation == 4196.0F,
              "Custom fill without selection did not apply one second over the whole layer.");
    }
    shortcut(ImGuiKey_Z);
    for (const auto& vertex : grid.GetSnapshot()->GetVertices()) {
        check(vertex.elevation == 100.0F, "Custom fill undo did not restore the layer.");
    }
    customFill.script = "sqrt(-1)";
    importScript(customFill);
    panelClick("Fill selection");
    for (const auto& vertex : grid.GetSnapshot()->GetVertices()) {
        check(vertex.elevation == 100.0F, "Failed Custom fill changed the layer.");
    }
    const auto optimisationSource = grid.GetSnapshot();
    std::vector<float> optimisationValues;
    std::vector<std::uint8_t> optimisationMask;
    for (const auto& vertex : optimisationSource->GetVertices()) {
        const bool valid = vertex.position.x > 0.0F;
        optimisationMask.push_back(valid ? 1 : 0);
        optimisationValues.push_back(valid ? 2000.0F + 700.0F * std::sin(12.0F * vertex.position.z)
                                           : -30000.0F);
    }
    grid.SetElevations(optimisationValues);
    grid.GetElevationLayer().SetValidity(optimisationMask);
    grid.SetSelectionWeights(std::vector<float>(optimisationValues.size(), 0.0F), false);
    renderer.UploadGrid(*grid.GetSnapshot());
    const auto beforeOptimisation = grid.GetLayerStates();
    const auto historyBeforeOptimisation = ui.GetUndoStack().UndoCount();
    selectMenuItem(5, 2, "Optimise...");
    clickDialogItem("Optimise Grid", "Optimise");
    const auto optimisationDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(25);
    while (ui.GetUndoStack().UndoCount() == historyBeforeOptimisation &&
           std::chrono::steady_clock::now() < optimisationDeadline) {
        frame();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    check(ui.GetUndoStack().UndoCount() == historyBeforeOptimisation + 1,
          "Masked optimisation did not complete as an undoable edit.");
    const auto afterOptimisation = grid.GetLayerStates();
    shortcut(ImGuiKey_Z);
    const auto undoneOptimisation = grid.GetLayerStates();
    check(undoneOptimisation.size() == beforeOptimisation.size(),
          "Optimisation undo changed the layer count.");
    for (std::size_t i = 0; i < undoneOptimisation.size(); ++i) {
        check(undoneOptimisation[i].values == beforeOptimisation[i].values &&
              undoneOptimisation[i].validity == beforeOptimisation[i].validity,
              "Optimisation undo did not restore values and validity.");
    }
    shortcut(ImGuiKey_Y);
    const auto redoneOptimisation = grid.GetLayerStates();
    check(redoneOptimisation.size() == afterOptimisation.size(),
          "Optimisation redo changed the layer count.");
    for (std::size_t i = 0; i < redoneOptimisation.size(); ++i) {
        check(redoneOptimisation[i].values == afterOptimisation[i].values &&
              redoneOptimisation[i].validity == afterOptimisation[i].validity,
              "Optimisation redo did not restore values and validity.");
    }
    const auto optimisedCount = grid.GetSnapshot()->GetVertices().size();
    grid.SetElevations(std::vector<float>(optimisedCount, 100.0F));
    grid.GetElevationLayer().SetValidity(std::vector<std::uint8_t>(optimisedCount, 1));
    verifyDensityChange();
}

void testNoDataEditing() {
    const GlfwSession glfw;
    const auto window = createTestWindow();
    const ImGuiSession imgui;
    GlobeRenderer renderer(std::filesystem::path(OSWALD_RESOURCE_DIR) / "shaders");
    SphericalGrid grid({1000, 0.0, 42});
    renderer.UploadGrid(*grid.GetSnapshot());
    UIManager ui(grid.GetSnapshot()->GetOptions(),
                 std::filesystem::path(OSWALD_RESOURCE_DIR) / "assets/colormaps");
    auto& layer = grid.AddElevationLayer("Empty", "default.map", "grayscale.map");
    const auto count = layer.GetValueCount();
    std::vector<float> placeholders(count, 500.0F);
    placeholders[2] = 0.0F;
    grid.SetElevations(placeholders);
    std::vector<float> selection(count, 0.0F);
    selection[1] = 0.25F;
    selection[2] = 1.0F;
    grid.SetSelectionWeights(selection);
    UIManagerTestAccess::syncLayers(ui, grid, renderer);
    auto& script = UIManagerTestAccess::scriptedBrush(ui);
    script.GetSettings().application = BrushApplication::Elevation;
    script.SetScript("0");
    UIManagerTestAccess::fillSelection(ui, grid, renderer);
    check(!layer.HasData(0) && layer.HasData(1) && layer.HasData(2) &&
          layer.GetValues()[0] == 500.0F && layer.GetValues()[1] == 0.0F &&
          layer.GetValues()[2] == 0.0F,
          "Zero selection fill did not create exactly the selected data points.");
    auto& history = UIManagerTestAccess::history(ui);
    check(history.Undo() && !layer.HasAnyData() && layer.GetValues()[1] == 500.0F,
          "Undo did not restore no-data placeholders after selection fill.");
    check(history.Redo() && layer.HasData(1) && layer.GetValues()[1] == 0.0F,
          "Redo did not restore zero-valued data.");
    check(history.Undo(), "Selection fill undo failed.");
    script.SetScript("sqrt(-1)");
    const auto beforeFailedFill = history.UndoCount();
    UIManagerTestAccess::fillSelection(ui, grid, renderer);
    check(!layer.HasAnyData() && history.UndoCount() == beforeFailedFill &&
          layer.GetValues()[1] == 500.0F && layer.GetValues()[2] == 0.0F,
          "A failed brush fill changed data, validity, or history.");
    script.SetScript("0");

    FillFilter filter;
    filter.SetSettings({FillOperation::Replace, 100.0F});
    UIManagerTestAccess::applyFilter(ui, filter, grid, renderer);
    check(!layer.HasData(0) && layer.HasData(1) && layer.HasData(2) &&
          layer.GetValues()[1] == 25.0F && layer.GetValues()[2] == 100.0F &&
          layer.GetValues()[0] == 500.0F,
          "Fill filter did not write selected no-data points from a zero baseline.");
    check(history.Undo() && !layer.HasAnyData() && layer.GetValues()[1] == 500.0F,
          "Undo did not restore the fill filter mask.");
    check(history.Redo() && layer.HasData(1) && layer.GetValues()[1] == 25.0F,
          "Redo did not restore the fill filter mask.");
    check(history.Undo(), "Fill filter undo failed.");
    AbsoluteMagnitudeNoiseFilter noise;
    noise.SetAmplitudeFeet(0.0F);
    const auto historySize = history.UndoCount();
    UIManagerTestAccess::applyFilter(ui, noise, grid, renderer);
    check(!layer.HasAnyData() && history.UndoCount() == historySize,
          "Zero-amplitude noise created data.");

    const auto target = grid.GetSnapshot()->FindNearest({0.0, -1.0, 0.0});
    std::fill(selection.begin(), selection.end(), 0.0F);
    selection[target] = 1.0F;
    grid.SetSelectionWeights(selection);
    UIManagerTestAccess::brush(ui).radius = 3000.0;
    UIManagerTestAccess::brush(ui).falloffPercent = 0.0;
    UIManagerTestAccess::setBrushActive(ui, true);
    UIManagerTestAccess::syncLayers(ui, grid, renderer);
    auto& io = ImGui::GetIO();
    const auto frame = [&] {
        ImGui::NewFrame();
        UIManagerTestAccess::processBrush(ui, grid, renderer);
        ImGui::Render();
    };
    io.AddMousePosEvent(io.DisplaySize.x * 0.5F, io.DisplaySize.y * 0.5F);
    frame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    frame();
    check(!layer.HasAnyData() && layer.GetValues()[target] == 500.0F,
          "Stroke preview mutated the stored layer.");
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    frame();
    UIManagerTestAccess::awaitBrush(ui, grid, renderer);
    check(layer.HasData(target) && layer.GetValues()[target] == 0.0F,
          "A zero-valued brush stroke did not create data.");
    grid.SetActiveLayer("Elevation");
    const auto baseBeforeUndo = grid.GetSnapshot()->GetVertices()[target].elevation;
    check(history.Undo() && !layer.HasData(target) && layer.GetValues()[target] == 500.0F,
          "Undo did not restore brush validity and placeholder.");
    check(grid.GetActiveLayer().GetName() == "Elevation" &&
          grid.GetSnapshot()->GetVertices()[target].elevation == baseBeforeUndo,
          "Undo changed the newly active layer instead of the edited layer.");
    check(history.Redo() && layer.HasData(target) && layer.GetValues()[target] == 0.0F,
          "Redo did not restore brush validity and elevation.");
    check(history.Undo(), "Brush undo before stamp failed.");
    grid.SetActiveLayer("Empty");
    const TemporaryDirectory temporary;
    UIManagerTestAccess::setBrushActive(ui, false);
    UIManagerTestAccess::setStamp(ui, StampRaster::Load(
        temporary.path / "images" / "white raster##1.PPM"));
    auto& stamp = UIManagerTestAccess::stamp(ui);
    stamp.kilometresPerPixel = 3000.0;
    stamp.rangeBetween = 0.0F;
    stamp.rangeAnd = 0.0F;
    UIManagerTestAccess::syncLayers(ui, grid, renderer);
    const auto stampFrame = [&] {
        ImGui::NewFrame();
        UIManagerTestAccess::processStamp(ui, grid, renderer);
        ImGui::Render();
    };
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    stampFrame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    stampFrame();
    UIManagerTestAccess::awaitStamp(ui, grid, renderer);
    check(layer.HasData(target) && layer.GetValues()[target] == 0.0F,
          "A zero-valued stamp did not create data.");
    check(history.Undo() && !layer.HasData(target) && layer.GetValues()[target] == 500.0F,
          "Undo did not restore stamp validity and placeholder.");
    check(history.Redo() && layer.HasData(target) && layer.GetValues()[target] == 0.0F,
          "Redo did not restore stamp validity and elevation.");
    grid.RenameLayer("Empty", "Renamed");
    const auto states = grid.GetLayerStates();
    grid.MergeDown();
    grid.RestoreLayerStates(states, "Renamed");
    renderer.UploadGrid(*grid.GetSnapshot());
    UIManagerTestAccess::syncLayers(ui, grid, renderer);
    check(history.Undo() && !grid.GetElevationLayer().HasData(target) &&
          grid.GetElevationLayer().GetValues()[target] == 500.0F,
          "Undo did not find the renamed layer after a layer-stack restore.");
    check(history.Redo() && grid.GetElevationLayer().HasData(target) &&
          grid.GetElevationLayer().GetValues()[target] == 0.0F,
          "Redo did not find the renamed layer after a layer-stack restore.");
}

void testBackgroundGpu() {
    const GlfwSession glfw;
    const auto window = createTestWindow();
    const ImGuiSession imgui;
    const TemporaryDirectory temporary;
    GlobeRenderer renderer(std::filesystem::path(OSWALD_RESOURCE_DIR) / "shaders");
    renderer.SetColorMap(ColorMap::Load(std::filesystem::path(OSWALD_RESOURCE_DIR) /
                                        "assets/colormaps/default.map"));
    const auto shaders = std::filesystem::path(OSWALD_RESOURCE_DIR) / "shaders/compute";
    for (const auto* outcome : {"commit", "discard", "stale", "revision", "target", "failure"}) {
        SphericalGrid grid({1000, 0.0, 42});
        renderer.UploadGrid(*grid.GetSnapshot());
        UIManager ui(grid.GetSnapshot()->GetOptions());
        CameraController camera;
        ui.SetCameraController(&camera);
        const auto owner = std::this_thread::get_id();
        auto* context = glfwGetCurrentContext();
        std::promise<void> entered, release;
        auto enteredFuture = entered.get_future();
        auto released = release.get_future().share();
        struct Release {
            std::promise<void>* promise;
            ~Release() { if (promise) promise->set_value(); }
        } guard{&release};
        int committed = 0;
        UIManagerTestAccess::heldGpu(ui, grid,
            [&, released](ComputeContext& compute) {
                check(std::this_thread::get_id() != owner && glfwGetCurrentContext() &&
                      glfwGetCurrentContext() != context, "GPU work did not own an isolated worker context.");
                entered.set_value();
                released.wait();
                if (std::string_view(outcome) == "failure") throw std::runtime_error("Expected GPU failure.");
                const auto bins = compute.Histogram(std::vector<float>{0, 100, -100}, shaders);
                check(std::accumulate(bins.begin(), bins.end(), 0.0F) > 0, "Worker GPU dispatch failed.");
            },
            [&] {
                check(std::this_thread::get_id() == owner && glfwGetCurrentContext() == context,
                      "GPU completion ran outside the owner context.");
                ++committed;
            });
        check(enteredFuture.wait_for(std::chrono::seconds(5)) == std::future_status::ready,
              "GPU preparation worker did not start.");
        if (std::string_view(outcome) == "discard") UIManagerTestAccess::discardGpu(ui);
        if (std::string_view(outcome) == "stale") grid.AdvanceMeshRevision();
        if (std::string_view(outcome) == "revision") grid.AdvanceDocumentRevision();
        if (std::string_view(outcome) == "target") grid.AddElevationLayer("Other", "default.map", "grayscale.map");
        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < 10; ++i) {
            ImGui::NewFrame();
            check(!ui.Render(grid, renderer), "Background GPU operation requested exit.");
            ImGui::Render();
        }
        check(std::chrono::steady_clock::now() - start < std::chrono::seconds(1) &&
              committed == 0 && !ui.TryBeginAutomationEdit(),
              "GPU calculation blocked frames, committed early or admitted conflicting edits.");
        const auto zoom = camera.GetZoom();
        RouteScroll(&ui, camera, 0, 1, false, false, false, false);
        check(camera.GetZoom() != zoom, "GPU preparation blocked navigation.");
        release.set_value();
        guard.promise = nullptr;
        UIManagerTestAccess::awaitGpu(ui, grid, renderer);
        check(committed == (std::string_view(outcome) == "commit" ? 1 : 0) &&
              glfwGetCurrentContext() == context, "GPU completion/discard damaged the owner context.");
        if (std::string_view(outcome) != "commit" && std::string_view(outcome) != "discard") {
            check(!UIManagerTestAccess::gpuError(ui).empty(), "GPU failure was not surfaced.");
        }
        renderer.Draw(640, 480);
        check(glGetError() == GL_NO_ERROR, "Worker GPU context damaged rendering.");
    }

    SphericalGrid grid({1000, 0.0, 42});
    renderer.UploadGrid(*grid.GetSnapshot());
    UIManager ui(grid.GetSnapshot()->GetOptions(),
                 std::filesystem::path(OSWALD_RESOURCE_DIR) / "assets/colormaps");
    UIManagerTestAccess::setBackend(ui, ComputeBackendPreference::Gpu);
    auto& history = UIManagerTestAccess::history(ui);
    const auto count = grid.GetSnapshot()->GetVertices().size();
    std::vector<float> elevations(count, 100);
    elevations[0] = -100;
    grid.SetElevations(elevations);
    auto validity = std::vector<std::uint8_t>(count, 1);
    validity[1] = 0;
    grid.GetElevationLayer().SetValidity(validity);
    UIManagerTestAccess::syncLayers(ui, grid, renderer);
    const auto verifySelection = [&](std::vector<float> expected, bool active) {
        UIManagerTestAccess::awaitGpu(ui, grid, renderer);
        check(grid.GetSnapshot()->HasSelection() == active, "GPU selection active state changed.");
        std::vector<float> actual;
        for (const auto& vertex : grid.GetSnapshot()->GetVertices()) actual.push_back(vertex.selectionWeight);
        check(actual.size() == expected.size(), "GPU selection result size changed.");
        for (std::size_t i = 0; i < expected.size(); ++i) {
            check(std::abs(actual[i] - expected[i]) < 0.0001F, "GPU selection weights differ from CPU.");
        }
    };
    auto expected = SelectByValue(*grid.GetSnapshot(), -200, 200, 100);
    expected[1] = 0;
    UIManagerTestAccess::gpuSelection(ui, grid, SelectionComputeOperation::ByValue, -200, 200, 100);
    verifySelection(expected, true);
    check(history.Undo() && !grid.GetSnapshot()->HasSelection() && history.Redo(),
          "Asynchronous GPU selection undo/redo failed.");
    for (auto& weight : expected) weight = 1 - weight;
    UIManagerTestAccess::gpuSelection(ui, grid, SelectionComputeOperation::Invert);
    verifySelection(expected, true);
    UIManagerTestAccess::gpuSelection(ui, grid, SelectionComputeOperation::Clear);
    verifySelection(std::vector<float>(count, 0), false);
    const auto noOpHistory = history.Size();
    UIManagerTestAccess::gpuSelection(ui, grid, SelectionComputeOperation::Clear);
    check(!UIManagerTestAccess::gpuBusy(ui) && history.Size() == noOpHistory,
          "No-op GPU clear created work/history.");
    UIManagerTestAccess::gpuSelection(ui, grid, SelectionComputeOperation::Invert);
    verifySelection(std::vector<float>(count, 1), true);
    const std::vector<glm::dvec3> polygon{
        glm::normalize(glm::dvec3(-1, -2, -1)), glm::normalize(glm::dvec3(1, -2, -1)),
        glm::normalize(glm::dvec3(0, -2, 1))};
    expected = SelectSphericalPolygon(*grid.GetSnapshot(), polygon);
    UIManagerTestAccess::gpuSelection(ui, grid, SelectionComputeOperation::ByValue, 0, 0, 0, polygon);
    verifySelection(expected, true);
    grid.SetSelectionWeights(std::vector<float>(count, 0.25F));
    for (auto& weight : expected) weight = std::max(weight, 0.25F);
    UIManagerTestAccess::gpuSelection(ui, grid, SelectionComputeOperation::ByValue, 0, 0, 0, polygon, true);
    verifySelection(expected, true);
    grid.DeactivateActiveLayer();
    UIManagerTestAccess::gpuSelection(ui, grid, SelectionComputeOperation::Clear);
    verifySelection(std::vector<float>(count, 0), false);
    UIManagerTestAccess::gpuSelection(ui, grid, SelectionComputeOperation::Invert);
    verifySelection(std::vector<float>(count, 1), true);
    grid.SetActiveLayer("Elevation");
    UIManagerTestAccess::gpuSelection(ui, grid, SelectionComputeOperation::ByValue, 200, -200);
    UIManagerTestAccess::awaitGpu(ui, grid, renderer);
    check(!UIManagerTestAccess::valueError(ui).empty(), "Invalid GPU selection error was hidden.");

    const auto importPath = temporary.path / "images" / "white raster##1.PPM";
    const auto beforeImport = grid.GetSnapshot();
    const auto beforeValidity = grid.GetElevationLayer().GetValidity();
    const std::vector<std::uint8_t> savedValidity(beforeValidity.begin(), beforeValidity.end());
    UIManagerTestAccess::gpuImport(ui, grid, importPath);
    UIManagerTestAccess::awaitGpu(ui, grid, renderer);
    const auto loaded = ElevationRaster::Load(importPath);
    const auto imported = loaded.SampleElevations(*beforeImport);
    check(grid.GetElevationLayer().GetValues()[0] == imported[0] &&
          history.Undo() && grid.GetSnapshot()->GetVertices()[0].elevation == -100 &&
          grid.GetElevationLayer().GetValidity()[1] == savedValidity[1] &&
          history.Redo() && grid.GetElevationLayer().GetValues()[0] == imported[0],
          "GPU raster import values/validity/undo/redo changed.");
    const auto importHistory = history.Size();
    UIManagerTestAccess::gpuImport(ui, grid, temporary.path / "missing.png");
    UIManagerTestAccess::awaitGpu(ui, grid, renderer);
    check(!UIManagerTestAccess::rasterError(ui).empty() && history.Size() == importHistory,
          "GPU raster failure changed history or hid its error.");

    grid.SetElevations(std::vector<float>(count, 100.0F));
    auto& exportLayer = grid.AddElevationLayer("Export top", "default.map", "grayscale.map");
    grid.SetElevations(std::vector<float>(count, 1234.75F));
    exportLayer.SetBlendMode(LayerBlendMode::Add);
    for (std::size_t i = 0; i < validity.size(); ++i) validity[i] = i % 3 != 0;
    exportLayer.SetValidity(validity);
    grid.SetSelectionWeights(std::vector<float>(count, 0.25F));
    const auto exportSnapshot = grid.GetSnapshot();
    const auto exportHistory = history.Size();
    const auto maps = std::filesystem::path(OSWALD_RESOURCE_DIR) / "assets/colormaps";
    const auto map = ColorMap::Load(maps / grid.GetActiveLayer().GetColorMap());
    const auto selectionMap = ColorMap::Load(maps / grid.GetActiveLayer().GetSelectionColorMap());
    const auto identical = [](const std::filesystem::path& a, const std::filesystem::path& b) {
        std::ifstream left(a, std::ios::binary), right(b, std::ios::binary);
        return left && right && std::string(std::istreambuf_iterator<char>(left), {}) ==
                                   std::string(std::istreambuf_iterator<char>(right), {});
    };
    for (int type = 0; type < 3; ++type) {
        const auto actual = temporary.path / ("gpu-" + std::to_string(type) + ".tif");
        const auto reference = temporary.path / ("cpu-" + std::to_string(type) + ".tif");
        UIManagerTestAccess::gpuExport(ui, grid, actual, 0, type);
        UIManagerTestAccess::awaitGpu(ui, grid, renderer);
        ElevationRaster::Export(reference, grid, 64, 32, static_cast<ElevationRaster::TiffSampleType>(type));
        check(identical(actual, reference), "Worker GPU TIFF export differs from CPU reference.");
        for (const auto& output : ElevationRaster::ExportPaths(actual)) {
            check(std::filesystem::exists(output), "GPU TIFF sidecars missing.");
        }
    }
    for (bool selection : {false, true}) {
        const auto actual = temporary.path / (selection ? "gpu-selected.png" : "gpu-image.png");
        const auto reference = temporary.path / "cpu-image.png";
        UIManagerTestAccess::gpuExport(ui, grid, actual, 1, 2, false, selection);
        UIManagerTestAccess::awaitGpu(ui, grid, renderer);
        ElevationRaster::ExportImage(reference, grid, map, selection ? &selectionMap : nullptr, 64, 32);
        check(identical(actual, reference), "Worker GPU image export lost colourmaps/selection.");
    }
    for (int type = 0; type < 3; ++type) {
        const bool color = type == 2;
        const auto actual = temporary.path / ("gpu-layer-" + std::to_string(type) + ".png");
        const auto reference = temporary.path / "cpu-layer.png";
        UIManagerTestAccess::gpuExport(ui, grid, actual, 2, type, color);
        UIManagerTestAccess::awaitGpu(ui, grid, renderer);
        ElevationRaster::ExportLayer(reference, grid, color ? &map : nullptr, 64, 32, nullptr, {},
            type == 1 ? ElevationRaster::LayerBitDepth::Grayscale16 : ElevationRaster::LayerBitDepth::Grayscale8);
        check(identical(actual, reference), "Worker GPU layer export lost depth/colour/validity.");
    }
    UIManagerTestAccess::gpuExport(ui, grid, temporary.path / "bad.xyz", 0);
    UIManagerTestAccess::awaitGpu(ui, grid, renderer);
    check(UIManagerTestAccess::gpuError(ui).find("Export supports") != std::string::npos &&
          grid.GetSnapshot() == exportSnapshot && history.Size() == exportHistory,
          "GPU export failure or successful export changed model/history or hid its error.");
    const auto frozen = temporary.path / "captured-layer.png";
    const auto reference = temporary.path / "captured-reference.png";
    ElevationRaster::ExportLayer(reference, grid, nullptr, 64, 32);
    UIManagerTestAccess::gpuExport(ui, grid, frozen, 2, 0);
    grid.SetElevations(std::vector<float>(count, -3000.0F));
    UIManagerTestAccess::awaitGpu(ui, grid, renderer);
    check(identical(frozen, reference) && grid.GetElevationLayer().GetValues()[0] == -3000.0F &&
          history.Size() == exportHistory, "Export read a live model or published stale captured data.");
}

void testBackgroundPaste() {
    const GlfwSession glfw;
    const auto window = createTestWindow();
    const ImGuiSession imgui;
    const auto maps = std::filesystem::path(OSWALD_RESOURCE_DIR) / "assets/colormaps";
    GlobeRenderer renderer(std::filesystem::path(OSWALD_RESOURCE_DIR) / "shaders");
    const auto select = [](SphericalGrid& grid) {
        std::vector<float> weights;
        for (const auto& vertex : grid.GetSnapshot()->GetVertices()) {
            weights.push_back(vertex.position.y < -0.75F ? (vertex.position.x > 0 ? 1.0F : 0.4F) : 0);
        }
        grid.SetSelectionWeights(weights);
        grid.SetElevations(std::vector<float>(weights.size(), 1200));
    };
    const auto frame = [&](UIManager& ui, SphericalGrid& grid) {
        ImGui::NewFrame();
        check(!ui.Render(grid, renderer), "Background paste requested exit.");
        ImGui::Render();
    };
    struct Release {
        std::promise<void>* promise;
        ~Release() { if (promise) promise->set_value(); }
    };
    for (const std::string_view mode : {"complete", "discard", "mesh", "revision", "document", "target",
                                       "deactivate", "failure"}) {
        SphericalGrid grid({1000, 0.0, 42});
        select(grid);
        renderer.UploadGrid(*grid.GetSnapshot());
        UIManager ui(grid.GetSnapshot()->GetOptions(), maps);
        CameraController camera;
        ui.SetCameraController(&camera);
        const auto owner = std::this_thread::get_id();
        std::promise<void> entered, released;
        const auto releaseFuture = released.get_future().share();
        int committed = 0;
        UIManagerTestAccess::heldEdit(ui, grid, [&, releaseFuture] {
            check(std::this_thread::get_id() != owner, "Paste preparation ran on the UI thread.");
            entered.set_value();
            releaseFuture.wait();
            if (mode == "failure") throw std::runtime_error("Expected paste preparation failure.");
        }, [&] {
            check(std::this_thread::get_id() == owner, "Paste commit did not run on the owner thread.");
            ++committed;
        });
        Release release{&released};
        check(entered.get_future().wait_for(std::chrono::seconds(5)) == std::future_status::ready,
              "Paste worker did not start.");
        if (mode == "discard") UIManagerTestAccess::discardEdit(ui);
        if (mode == "mesh") grid.AdvanceMeshRevision();
        if (mode == "revision") grid.AdvanceDocumentRevision();
        if (mode == "target") grid.AddElevationLayer("Other", "default.map", "grayscale.map");
        if (mode == "deactivate") grid.DeactivateActiveLayer();
        if (mode == "document") {
            SphericalGrid replacement(grid.GetSnapshot()->GetOptions());
            ProjectFile::Install(grid, replacement);
            renderer.UploadGrid(*grid.GetSnapshot());
        }
        const auto before = grid.GetSnapshot();
        const auto revision = grid.GetDocumentRevision();
        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < 10; ++i) frame(ui, grid);
        check(std::chrono::steady_clock::now() - start < std::chrono::seconds(1) &&
              committed == 0 && UIManagerTestAccess::editBusy(ui) && !ui.TryBeginAutomationEdit() &&
              grid.GetSnapshot() == before && grid.GetDocumentRevision() == revision &&
              ui.GetUndoStack().Size() == 0, "Held paste blocked frames or published state/admitted editing.");
        const auto zoom = camera.GetZoom();
        RouteScroll(&ui, camera, 0, 1, false, false, false, false);
        check(camera.GetZoom() != zoom, "Paste worker blocked navigation.");
        bool rejectedBrush = false, rejectedFilter = false, rejectedStamp = false,
             rejectedSelection = false, rejectedGpu = false, rejectedClipboard = false;
        try { UIManagerTestAccess::startBrush(ui, grid); } catch (const std::logic_error&) { rejectedBrush = true; }
        try { UIManagerTestAccess::startFilter(ui, FillFilter{}, grid, renderer); }
        catch (const std::logic_error&) { rejectedFilter = true; }
        try { UIManagerTestAccess::startStamp(ui, grid); } catch (const std::logic_error&) { rejectedStamp = true; }
        try { UIManagerTestAccess::startSelection(ui, grid); } catch (const std::logic_error&) { rejectedSelection = true; }
        try { UIManagerTestAccess::gpuSelection(ui, grid, SelectionComputeOperation::Invert); }
        catch (const std::logic_error&) { rejectedGpu = true; }
        try { UIManagerTestAccess::startClipboard(ui, grid, 0); }
        catch (const std::logic_error&) { rejectedClipboard = true; }
        check(rejectedBrush && rejectedFilter && rejectedStamp && rejectedSelection && rejectedGpu && rejectedClipboard,
              "Pending paste did not gate other editors.");
        released.set_value();
        release.promise = nullptr;
        UIManagerTestAccess::awaitEdit(ui, grid, renderer);
        check(committed == (mode == "complete" ? 1 : 0) && grid.GetSnapshot() == before &&
              grid.GetDocumentRevision() == revision && ui.GetUndoStack().Size() == 0,
              "Cancelled/stale/failed paste published its completion.");
        if (mode != "complete" && mode != "discard") {
            check(!UIManagerTestAccess::editError(ui).empty() && !UIManagerTestAccess::gpuError(ui).empty(),
                  "Paste worker rejection did not report an error.");
        } else {
            check(ui.TryBeginAutomationEdit(), "Paste worker did not release its edit gate.");
            ui.EndAutomationEdit();
        }
    }
    for (int operation = 0; operation < 3; ++operation) {
        SphericalGrid grid({1000, 0.0, 42});
        select(grid);
        auto& layer = grid.GetElevationLayer();
        std::vector<std::uint8_t> validity(layer.GetValueCount(), 1);
        for (std::size_t i = 0; i < validity.size(); ++i) validity[i] = i % 3 != 0;
        layer.SetValidity(validity);
        renderer.UploadGrid(*grid.GetSnapshot());
        UIManager ui(grid.GetSnapshot()->GetOptions(), maps);
        const auto before = grid.GetSnapshot();
        const auto original = std::vector<float>(layer.GetValues().begin(), layer.GetValues().end());
        auto expected = original;
        if (operation != 0) {
            for (std::size_t i = 0; i < expected.size(); ++i) {
                if (validity[i]) expected[i] *= 1 - before->GetVertices()[i].selectionWeight;
            }
        }
        UIManagerTestAccess::startClipboard(ui, grid, operation);
        check(grid.GetSnapshot() == before && !UIManagerTestAccess::clipboard(ui),
              "Clipboard preparation published before owner-thread polling.");
        UIManagerTestAccess::awaitEdit(ui, grid, renderer);
        check(std::ranges::equal(layer.GetValues(), expected) &&
              std::ranges::equal(layer.GetValidity(), validity) &&
              ui.GetUndoStack().Size() == (operation == 0 ? 0 : 1),
              "Copy/Cut/Clear changed feathering, validity, or history semantics.");
        if (operation != 2) {
            EditBuffer reference;
            reference.Capture(*before, original, validity);
            const auto buffer = UIManagerTestAccess::clipboard(ui);
            check(buffer && buffer->GetCentre() == reference.GetCentre() &&
                  buffer->GetWidth() == reference.GetWidth() && buffer->GetHeight() == reference.GetHeight(),
                  "Worker capture changed clipboard bounds or center.");
            std::vector<unsigned char> pixels(256 * 256 * 4);
            glGetTextureImage(UIManagerTestAccess::editBufferTexture(ui), 0, GL_RGBA, GL_UNSIGNED_BYTE,
                              pixels.size(), pixels.data());
            for (int y = 0; y < 256; ++y) {
                for (int x = 0; x < 256; ++x) {
                    const auto sample = reference.GetSample({
                        std::lerp(reference.GetMinimumX(), reference.GetMinimumX() + reference.GetWidth(), (x + .5) / 256),
                        std::lerp(reference.GetMinimumY() + reference.GetHeight(), reference.GetMinimumY(), (y + .5) / 256)});
                    const auto offset = static_cast<std::size_t>(y * 256 + x) * 4;
                    if (!sample || sample->weight <= 0) {
                        check(pixels[offset] == 0 && pixels[offset + 3] == 0, "Worker preview filled a clipboard hole.");
                    } else {
                        const auto value = std::clamp(static_cast<double>(sample->weightedValue / sample->weight),
                                                       -32767.0, 32767.0);
                        check(pixels[offset] == std::lround((value + 32767) / 65534 * 255) &&
                              pixels[offset + 3] == std::lround(220 * std::clamp(sample->weight, 0.0F, 1.0F)),
                              "Worker preview pixels differed from the captured clipboard.");
                    }
                }
            }
        }
        if (operation != 0) {
            auto& history = UIManagerTestAccess::history(ui);
            check(history.Undo() && std::ranges::equal(layer.GetValues(), original) &&
                  history.Redo() && std::ranges::equal(layer.GetValues(), expected),
                  "Worker Cut/Clear undo/redo failed.");
        }
    }
    for (const std::string_view mode : {"place", "discard", "stale", "failure", "release", "advanced-release",
                                       "capture-discard", "capture-failure", "capture-stale", "texture-stale",
                                       "transform", "transform-copy", "transform-discard", "transform-stale"}) {
        SphericalGrid grid({1000, 0.0, 42});
        select(grid);
        renderer.UploadGrid(*grid.GetSnapshot());
        UIManager ui(grid.GetSnapshot()->GetOptions(), maps);
        UIManagerTestAccess::startClipboard(ui, grid, 0);
        UIManagerTestAccess::awaitEdit(ui, grid, renderer);
        const auto originalBuffer = UIManagerTestAccess::clipboard(ui);
        const auto before = grid.GetSnapshot();
        if (mode == "texture-stale") {
            grid.SetElevations(std::vector<float>(grid.GetElevationLayer().GetValueCount(), -32000));
            UIManagerTestAccess::beginTransform(ui, grid, false);
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (UIManagerTestAccess::editBusy(ui)) {
                check(std::chrono::steady_clock::now() < deadline, "Transform capture did not complete.");
                UIManagerTestAccess::pollEdit(ui, grid, renderer);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            UIManagerTestAccess::updateEditTexture(ui);
            std::promise<void> entered, released;
            UIManagerTestAccess::holdEditTexture(ui, released.get_future().share(), entered);
            Release release{&released};
            check(entered.get_future().wait_for(std::chrono::seconds(5)) == std::future_status::ready,
                  "Clipboard preview worker did not start.");
            UIManagerTestAccess::endPaste(ui);
            const auto start = std::chrono::steady_clock::now();
            for (int i = 0; i < 5; ++i) frame(ui, grid);
            check(std::chrono::steady_clock::now() - start < std::chrono::seconds(1) &&
                  UIManagerTestAccess::editBufferTexture(ui) == 0,
                  "Clipboard preview worker blocked frames or published a superseded texture.");
            released.set_value();
            release.promise = nullptr;
            UIManagerTestAccess::awaitEdit(ui, grid, renderer);
            check(UIManagerTestAccess::clipboard(ui) == originalBuffer &&
                  UIManagerTestAccess::editBufferTexture(ui) != 0,
                  "Cancelled transform lost the original clipboard or failed to rebuild its preview.");
            std::vector<unsigned char> pixels(256 * 256 * 4);
            glGetTextureImage(UIManagerTestAccess::editBufferTexture(ui), 0, GL_RGBA, GL_UNSIGNED_BYTE,
                              pixels.size(), pixels.data());
            bool visible = false;
            for (std::size_t i = 0; i < pixels.size(); i += 4) {
                if (pixels[i + 3] == 0) continue;
                check(pixels[i] > 120, "Restored clipboard texture published superseded terrain pixels.");
                visible = true;
            }
            check(visible, "Restored clipboard preview contained no visible pixels.");
            continue;
        }
        if (mode == "capture-failure") {
            grid.SetSelectionWeights(std::vector<float>(grid.GetElevationLayer().GetValueCount(), 0), true);
        }
        const bool capture = mode == "release" || mode == "advanced-release" ||
                             mode == "capture-discard" || mode == "capture-failure" || mode == "capture-stale";
        const bool advanced = mode.starts_with("transform");
        const auto destination = glm::normalize(glm::dvec3{0.3, -1, 0});
        if (capture) {
            UIManagerTestAccess::beginTransform(ui, grid, false, mode == "advanced-release");
            UIManagerTestAccess::pastePointer(ui);
        } else if (advanced) {
            UIManagerTestAccess::beginTransform(ui, grid, mode == "transform-copy");
            UIManagerTestAccess::awaitEdit(ui, grid, renderer);
            UIManagerTestAccess::pasteSettings(ui, 1.3, 30, destination, true, false);
            UIManagerTestAccess::placePaste(ui, grid);
        } else {
            UIManagerTestAccess::beginPaste(ui);
            UIManagerTestAccess::pasteSettings(ui, mode == "failure" ? -1 : 1, 0, {0, -1, 0}, false, false);
            UIManagerTestAccess::placePaste(ui, grid, destination);
        }
        std::promise<void> entered, released;
        UIManagerTestAccess::holdEdit(ui, released.get_future().share(), entered);
        Release release{&released};
        check(entered.get_future().wait_for(std::chrono::seconds(5)) == std::future_status::ready,
              "Captured paste worker did not start.");
        if (mode == "discard" || mode == "capture-discard" || mode == "transform-discard") {
            UIManagerTestAccess::discardEdit(ui);
        }
        if (mode == "stale" || mode == "transform-stale" || mode == "capture-stale") grid.AdvanceDocumentRevision();
        ImGui::GetIO().AddMousePosEvent(850, 400);
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        for (int i = 0; i < 5; ++i) frame(ui, grid);
        UIManagerTestAccess::pasteSettings(ui, 0.01, 123, {1, 0, 0}, true, true);
        released.set_value();
        release.promise = nullptr;
        UIManagerTestAccess::awaitEdit(ui, grid, renderer);
        if (mode == "place" || mode == "transform" || mode == "transform-copy") {
            check(ui.GetUndoStack().Size() == 1 && !UIManagerTestAccess::pasteActive(ui),
                  "Paste placement lost its captured settings or did not finish as one edit.");
            auto expected = std::vector<float>(before->GetVertices().size(), 1200);
            std::vector<float> expectedSelection(expected.size(), 0);
            const StampProjectionTransform transform(StampProjection::AzimuthalEquidistant,
                destination, before->GetOptions().planetRadius, advanced ? 30 : 0);
            for (std::size_t i = 0; i < expected.size(); ++i) {
                if (advanced && mode != "transform-copy") {
                    expected[i] *= 1.0F - before->GetVertices()[i].selectionWeight;
                }
                const auto point = transform.Project(glm::dvec3(before->GetVertices()[i].position));
                if (!point) continue;
                const auto sample = originalBuffer->GetSample({
                    advanced ? -point->x / 1.3 :
                        originalBuffer->GetMinimumX() + originalBuffer->GetWidth() / 2 + point->x,
                    advanced ? point->y / 1.3 :
                        originalBuffer->GetMinimumY() + originalBuffer->GetHeight() / 2 + point->y});
                if (!sample || sample->weight <= 0) continue;
                const double value = sample->weightedValue / sample->weight;
                const double weight = std::clamp(sample->weight, 0.0F, 1.0F);
                expectedSelection[i] = static_cast<float>(weight);
                expected[i] = static_cast<float>(std::clamp(expected[i] + weight * (value - expected[i]),
                                                           -32767.0, 32767.0));
            }
            check(std::ranges::equal(grid.GetElevationLayer().GetValues(), expected),
                  "Paste worker changed captured position/scale/rotation/flip or sampling results.");
            const auto matchesSelection = [&](bool original) {
                const auto& vertices = grid.GetSnapshot()->GetVertices();
                for (std::size_t i = 0; i < vertices.size(); ++i) {
                    const auto weight = original ? before->GetVertices()[i].selectionWeight : expectedSelection[i];
                    if (vertices[i].selectionWeight != weight) return false;
                }
                return true;
            };
            if (advanced) check(matchesSelection(false), "Advanced worker paste did not transform the selection mask.");
            auto& history = UIManagerTestAccess::history(ui);
            check(history.Undo() && std::ranges::all_of(grid.GetElevationLayer().GetValues(),
                      [](float value) { return value == 1200; }) && matchesSelection(true) &&
                  history.Redo() && std::ranges::equal(grid.GetElevationLayer().GetValues(), expected),
                  "Background paste undo/redo failed.");
            if (advanced) check(matchesSelection(false), "Advanced paste redo did not restore transformed selection.");
        } else if (mode == "release" || mode == "advanced-release") {
            UIManagerTestAccess::pasteSettings(ui, 1, 0, originalBuffer->GetCentre(), false, false);
            frame(ui, grid);
            UIManagerTestAccess::awaitEdit(ui, grid, renderer);
            if (mode == "release") {
                check(!UIManagerTestAccess::pasteActive(ui), "Release during selection capture left paste stuck.");
            } else {
                check(UIManagerTestAccess::pasteActive(ui) && grid.GetSnapshot() == before,
                      "Advanced transform committed on a release during capture.");
                UIManagerTestAccess::endPaste(ui);
            }
        } else {
            check(ui.GetUndoStack().Size() == 0 && !UIManagerTestAccess::pasteActive(ui) &&
                  UIManagerTestAccess::clipboard(ui) == originalBuffer,
                  "Discarded, stale or failed capture/paste changed history or lost the old clipboard.");
        }
    }
    for (const std::string_view mode : {"noop", "nodata", "footprint-failure"}) {
        SphericalGrid grid({1000, 0.0, 42});
        select(grid);
        const auto count = grid.GetElevationLayer().GetValueCount();
        grid.SetElevations(std::vector<float>(count, 0));
        renderer.UploadGrid(*grid.GetSnapshot());
        UIManager ui(grid.GetSnapshot()->GetOptions(), maps);
        UIManagerTestAccess::startClipboard(ui, grid, 0);
        UIManagerTestAccess::awaitEdit(ui, grid, renderer);
        if (mode == "nodata") grid.GetElevationLayer().SetValidity(std::vector<std::uint8_t>(count, 0));
        UIManagerTestAccess::beginPaste(ui);
        if (mode == "footprint-failure") {
            UIManagerTestAccess::pasteSettings(ui, 1e-12, 0, {0, 1, 0}, false, false);
        }
        UIManagerTestAccess::placePaste(ui, grid, {0, -1, 0});
        UIManagerTestAccess::awaitEdit(ui, grid, renderer);
        check(ui.GetUndoStack().Size() == (mode == "nodata" ? 1 : 0) &&
              std::ranges::all_of(grid.GetElevationLayer().GetValues(), [](float v) { return v == 0; }) &&
              !UIManagerTestAccess::pasteActive(ui),
              "Zero/no-op/failed-footprint paste changed history or terrain semantics.");
        if (mode == "nodata") {
            check(grid.GetElevationLayer().HasAnyData() && UIManagerTestAccess::history(ui).Undo() &&
                  !grid.GetElevationLayer().HasAnyData() && UIManagerTestAccess::history(ui).Redo() &&
                  grid.GetElevationLayer().HasAnyData(), "Zero paste did not commit/undo/redo created validity.");
        } else if (mode == "footprint-failure") {
            check(!UIManagerTestAccess::editError(ui).empty(), "Empty paste footprint failed silently.");
        }
    }
    for (int operation = 0; operation < 3; ++operation) {
        SphericalGrid grid({1000, 0.0, 42});
        select(grid);
        const auto before = grid.GetSnapshot();
        {
            UIManager ui(grid.GetSnapshot()->GetOptions(), maps);
            if (operation == 0) {
                UIManagerTestAccess::startClipboard(ui, grid, 1);
            } else {
                UIManagerTestAccess::startClipboard(ui, grid, 0);
                UIManagerTestAccess::awaitEdit(ui, grid, renderer);
                if (operation == 1) {
                    UIManagerTestAccess::beginPaste(ui);
                    UIManagerTestAccess::placePaste(ui, grid);
                } else {
                    UIManagerTestAccess::beginTransform(ui, grid, false);
                    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
                    while (UIManagerTestAccess::editBusy(ui)) {
                        check(std::chrono::steady_clock::now() < deadline, "Shutdown fixture capture did not complete.");
                        UIManagerTestAccess::pollEdit(ui, grid, renderer);
                        std::this_thread::sleep_for(std::chrono::milliseconds(1));
                    }
                    UIManagerTestAccess::updateEditTexture(ui);
                }
            }
        }
        check(grid.GetSnapshot() == before, "Shutdown committed pending clipboard work.");
    }
}

void testBackgroundStamps() {
    const GlfwSession glfw;
    const auto window = createTestWindow();
    const ImGuiSession imgui;
    const TemporaryDirectory temporary;
    const auto imagePath = temporary.path / "alpha.tga";
    {
        std::ofstream output(imagePath, std::ios::binary);
        const std::array<unsigned char, 18> header{
            0,0,2,0,0,0,0,0,0,0,0,0,2,0,2,0,32,0x28};
        const std::array<unsigned char, 16> pixels{
            255,255,255,128, 128,128,128,255, 0,0,0,64, 64,64,64,192};
        output.write(reinterpret_cast<const char*>(header.data()), header.size());
        output.write(reinterpret_cast<const char*>(pixels.data()), pixels.size());
        check(static_cast<bool>(output), "Cannot create stamp worker fixture.");
    }
    const auto image = StampRaster::Load(imagePath);
    const auto maps = std::filesystem::path(OSWALD_RESOURCE_DIR) / "assets/colormaps";
    GlobeRenderer renderer(std::filesystem::path(OSWALD_RESOURCE_DIR) / "shaders");
    struct Release {
        std::promise<void>* promise;
        ~Release() { if (promise) promise->set_value(); }
    };
    for (const std::string_view mode : {"apply", "discard", "noop", "failure", "mesh", "revision",
                                       "document", "target", "deactivate", "closed-failure", "nodata",
                                       "zero-nodata"}) {
        SphericalGrid grid({1000, 0.0, 42});
        grid.AddElevationLayer("Stamp target", "default.map", "grayscale.map");
        const auto count = grid.GetSnapshot()->GetVertices().size();
        const std::vector<float> original(count, 50.0F);
        grid.SetElevations(original);
        const bool noData = mode == "nodata" || mode == "zero-nodata";
        const std::vector<std::uint8_t> originalValidity(count, noData ? 0 : 1);
        grid.GetElevationLayer().SetValidity(originalValidity);
        grid.SetSelectionWeights(std::vector<float>(count, 0.5F), mode != "noop");
        renderer.UploadGrid(*grid.GetSnapshot());
        UIManager ui(grid.GetSnapshot()->GetOptions(), maps);
        CameraController camera;
        ui.SetCameraController(&camera);
        UIManagerTestAccess::setStamp(ui, image);
        auto& settings = UIManagerTestAccess::stamp(ui);
        settings.kilometresPerPixel = 3000;
        settings.mask = StampMask::Alpha;
        settings.rangeBetween = -100;
        settings.rangeAnd = 200;
        if (mode == "noop") settings.rangeBetween = settings.rangeAnd = 50;
        if (mode == "zero-nodata") settings.rangeBetween = settings.rangeAnd = 0;
        const auto before = grid.GetSnapshot();
        auto expected = original;
        auto expectedValidity = originalValidity;
        const RasterStamp reference(image, nullptr, settings, {0, -1, 0}, before->GetOptions().planetRadius);
        for (const auto i : reference.Apply(*before, expected, originalValidity)) expectedValidity[i] = 1;
        if (mode == "failure" || mode == "closed-failure") settings.kilometresPerPixel = -1;
        UIManagerTestAccess::startStamp(ui, grid);
        std::promise<void> entered, released;
        UIManagerTestAccess::holdStamp(ui, released.get_future().share(), entered);
        Release release{&released};
        check(entered.get_future().wait_for(std::chrono::seconds(5)) == std::future_status::ready,
              "Held stamp preparation did not start.");
        if (mode == "closed-failure") UIManagerTestAccess::closeStamp(ui);
        if (mode == "discard") UIManagerTestAccess::discardStamp(ui);
        if (mode == "mesh") grid.AdvanceMeshRevision();
        if (mode == "revision") grid.AdvanceDocumentRevision();
        if (mode == "target") grid.SetActiveLayer("Elevation");
        if (mode == "deactivate") grid.DeactivateActiveLayer();
        if (mode == "document") {
            SphericalGrid replacement(before->GetOptions());
            ProjectFile::Install(grid, replacement);
            renderer.UploadGrid(*grid.GetSnapshot());
        }
        const auto beforeCompletion = grid.GetSnapshot();
        const auto revision = grid.GetDocumentRevision();
        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < 10; ++i) {
            ImGui::NewFrame();
            check(!ui.Render(grid, renderer), "Background stamp requested exit.");
            ImGui::Render();
        }
        auto& history = UIManagerTestAccess::history(ui);
        check(std::chrono::steady_clock::now() - start < std::chrono::seconds(1) &&
              UIManagerTestAccess::stampBusy(ui) && grid.GetSnapshot() == beforeCompletion &&
              grid.GetDocumentRevision() == revision && history.Size() == 0 && !ui.TryBeginAutomationEdit(),
              "Pending stamp blocked frames, mutated model/history or released the automation gate.");
        const auto zoom = camera.GetZoom();
        RouteScroll(&ui, camera, 0, 1, false, false, false, false);
        check(camera.GetZoom() != zoom, "Background stamp blocked navigation.");
        check(!ui.HandleStampScroll(1, true, false) && !ui.HandleBrushScroll(1, true, false, false),
              "Pending stamp allowed shortcuts to change its disabled controls.");
        bool brushRejected = false, filterRejected = false, selectionRejected = false, gpuRejected = false;
        try { UIManagerTestAccess::startBrush(ui, grid); } catch (const std::logic_error&) { brushRejected = true; }
        try { UIManagerTestAccess::startFilter(ui, FillFilter{}, grid, renderer); }
        catch (const std::logic_error&) { filterRejected = true; }
        try { UIManagerTestAccess::startSelection(ui, grid); }
        catch (const std::logic_error&) { selectionRejected = true; }
        try { UIManagerTestAccess::gpuSelection(ui, grid, SelectionComputeOperation::Invert); }
        catch (const std::logic_error&) { gpuRejected = true; }
        check(brushRejected && filterRejected && selectionRejected && gpuRejected,
              "Stamp preparation did not gate other editors.");
        settings.rangeAnd = -30000;
        settings.mask = StampMask::Image;
        UIManagerTestAccess::setStamp(ui, StampRaster::Load(
            temporary.path / "images" / "white raster##1.PPM"));
        if (mode == "closed-failure") UIManagerTestAccess::closeStamp(ui);
        released.set_value();
        release.promise = nullptr;
        UIManagerTestAccess::awaitStamp(ui, grid, renderer);
        const bool success = mode == "apply" || noData;
        if (success) {
            check(history.Size() == 1 && std::ranges::equal(grid.GetElevationLayer().GetValues(), expected) &&
                  std::ranges::equal(grid.GetElevationLayer().GetValidity(), expectedValidity),
                  "Stamp worker did not preserve captured image/settings, selection or NoData behavior.");
            check(history.Undo() && std::ranges::equal(grid.GetElevationLayer().GetValues(), original) &&
                  std::ranges::equal(grid.GetElevationLayer().GetValidity(), originalValidity) &&
                  history.Redo() && std::ranges::equal(grid.GetElevationLayer().GetValues(), expected) &&
                  std::ranges::equal(grid.GetElevationLayer().GetValidity(), expectedValidity),
                  "Background stamp undo/redo did not restore values and validity.");
        } else {
            check(grid.GetSnapshot() == beforeCompletion && history.Size() == 0 &&
                  grid.GetDocumentRevision() == revision, "Rejected or no-op stamp changed model/history.");
            if (mode != "discard" && mode != "noop") {
                check(!UIManagerTestAccess::stampError(ui).empty(), "Stamp worker failure or stale result hid its error.");
            }
        }
        if (mode == "closed-failure") {
            check(UIManagerTestAccess::gpuError(ui).find("Raster stamp failed") != std::string::npos,
                  "Closing the stamp panel hid its worker failure.");
        } else {
            check(ui.TryBeginAutomationEdit(), "Stamp completion did not release its edit gate.");
            ui.EndAutomationEdit();
        }
    }
    for (const auto projection : {StampProjection::Orthographic, StampProjection::AzimuthalEquidistant,
                                  StampProjection::Equirectangular}) {
        for (const auto operation : {NoiseSettings::Operation::Replace, NoiseSettings::Operation::Add,
                                     NoiseSettings::Operation::Subtract, NoiseSettings::Operation::Minimum,
                                     NoiseSettings::Operation::Maximum}) {
            for (const auto mask : {StampMask::None, StampMask::Alpha, StampMask::Image, StampMask::Falloff}) {
                SphericalGrid grid({1000, 0.0, 42});
                const auto count = grid.GetSnapshot()->GetVertices().size();
                grid.SetElevations(std::vector<float>(count, 75));
                grid.SetSelectionWeights(std::vector<float>(count, 0.3F));
                renderer.UploadGrid(*grid.GetSnapshot());
                UIManager ui(grid.GetSnapshot()->GetOptions(), maps);
                UIManagerTestAccess::setStamp(ui, image);
                UIManagerTestAccess::setStampMask(ui, image);
                auto& settings = UIManagerTestAccess::stamp(ui);
                settings.projection = projection;
                settings.operation = operation;
                settings.mask = mask;
                settings.kilometresPerPixel = 4000;
                settings.clockwiseDegrees = 37;
                settings.rangeBetween = 500;
                settings.rangeAnd = -100;
                const auto before = grid.GetSnapshot();
                const glm::dvec3 centre{0, -1, 0};
                auto expected = std::vector<float>(count, 75);
                const RasterStamp reference(image, &image, settings, centre, before->GetOptions().planetRadius);
                reference.Apply(*before, expected, grid.GetElevationLayer().GetValidity());
                UIManagerTestAccess::startStamp(ui, grid, centre);
                settings.kilometresPerPixel = 1;
                UIManagerTestAccess::awaitStamp(ui, grid, renderer);
                check(std::ranges::equal(grid.GetElevationLayer().GetValues(), expected) &&
                      UIManagerTestAccess::stampError(ui).empty(),
                      "Worker stamp changed projection, mask, blend, rotation, range or selection semantics.");
            }
        }
    }
    {
        SphericalGrid grid({1000, 0.0, 42});
        UIManager ui(grid.GetSnapshot()->GetOptions(), maps);
        UIManagerTestAccess::setStamp(ui, image);
        UIManagerTestAccess::loadStamp(ui, false, imagePath);
        std::promise<void> entered, released;
        UIManagerTestAccess::holdStampAsset(ui, true, released.get_future().share(), entered);
        Release release{&released};
        check(entered.get_future().wait_for(std::chrono::seconds(5)) == std::future_status::ready,
              "Stamp asset worker did not start.");
        for (int i = 0; i < 5; ++i) {
            ImGui::NewFrame();
            ui.Render(grid, renderer);
            ImGui::Render();
        }
        check(UIManagerTestAccess::stampAssetsBusy(ui), "Stamp image load blocked rendering.");
        released.set_value();
        release.promise = nullptr;
        UIManagerTestAccess::awaitStampAssets(ui);
        check(UIManagerTestAccess::stampLoaded(ui) && UIManagerTestAccess::stampTexture(ui) != 0 &&
              UIManagerTestAccess::stampError(ui).empty(), "Worker stamp load/preview did not publish.");
        auto& settings = UIManagerTestAccess::stamp(ui);
        settings.mask = StampMask::Alpha;
        UIManagerTestAccess::updateStampTexture(ui, true);
        std::promise<void> textureEntered, textureReleased;
        UIManagerTestAccess::holdStampAsset(ui, false, textureReleased.get_future().share(), textureEntered);
        Release textureRelease{&textureReleased};
        check(textureEntered.get_future().wait_for(std::chrono::seconds(5)) == std::future_status::ready,
              "Stamp texture preparation did not start.");
        settings.mask = StampMask::Image;
        UIManagerTestAccess::setStampMask(ui, image);
        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < 5; ++i) {
            ImGui::NewFrame();
            ui.Render(grid, renderer);
            ImGui::Render();
        }
        check(std::chrono::steady_clock::now() - start < std::chrono::seconds(1) &&
              UIManagerTestAccess::stampAssetsBusy(ui) && UIManagerTestAccess::stampTexture(ui) == 0,
              "Pending preview pixels blocked frames or published a superseded texture.");
        textureReleased.set_value();
        textureRelease.promise = nullptr;
        UIManagerTestAccess::awaitStampAssets(ui);
        std::array<unsigned char, 16> pixels;
        glGetTextureImage(UIManagerTestAccess::stampTexture(ui), 0, GL_RGBA, GL_UNSIGNED_BYTE,
                          pixels.size(), pixels.data());
        const RasterStamp reference(image, &image, settings, {0, -1, 0}, 6371);
        for (int y = 0; y < 2; ++y) {
            for (int x = 0; x < 2; ++x) {
                const double u = (x + 0.5) / 2, v = (y + 0.5) / 2;
                const auto offset = static_cast<std::size_t>(y * 2 + x) * 4;
                check(pixels[offset] == std::lround(255 * reference.Value(u, v)) &&
                      pixels[offset + 1] == pixels[offset] && pixels[offset + 2] == pixels[offset] &&
                      pixels[offset + 3] == std::lround(200 * reference.Weight(u, v)),
                      "Worker preview pixels differed from the current stamp or published superseded mask settings.");
            }
        }
        UIManagerTestAccess::loadStamp(ui, false, temporary.path / "missing.png");
        UIManagerTestAccess::awaitStampAssets(ui);
        check(!UIManagerTestAccess::stampLoaded(ui) && UIManagerTestAccess::stampTexture(ui) == 0 &&
              !UIManagerTestAccess::stampError(ui).empty(), "Image load failure hid its error or retained an invalid preview.");
        UIManagerTestAccess::loadStamp(ui, false, imagePath);
        UIManagerTestAccess::awaitStampAssets(ui);
        check(UIManagerTestAccess::stampLoaded(ui) && UIManagerTestAccess::stampTexture(ui) != 0 &&
              UIManagerTestAccess::stampError(ui).empty(), "Stamp asset worker did not recover from a failed load.");
        UIManagerTestAccess::loadStamp(ui, true, temporary.path / "missing-mask.png", true);
        UIManagerTestAccess::awaitStampAssets(ui);
        check(UIManagerTestAccess::stampBrowserError(ui) && !UIManagerTestAccess::stampError(ui).empty(),
              "Failed browser stamp load did not reopen its error dialog.");
        ImGui::NewFrame();
        ui.Render(grid, renderer);
        check(ImGui::IsPopupOpen("Open Raster") &&
              UIManagerTestAccess::rasterSelection(ui) == temporary.path / "missing-mask.png" &&
              !UIManagerTestAccess::rasterError(ui).empty(),
              "Stamp load error did not preserve the raster browser selection and visible error.");
        ImGui::Render();
    }
    {
        SphericalGrid grid({1000, 0.0, 42});
        const auto before = grid.GetSnapshot();
        {
            UIManager ui(grid.GetSnapshot()->GetOptions(), maps);
            UIManagerTestAccess::setStamp(ui, image);
            UIManagerTestAccess::startStamp(ui, grid);
            UIManagerTestAccess::loadStamp(ui, false, imagePath);
            UIManagerTestAccess::updateStampTexture(ui, true);
        }
        check(grid.GetSnapshot() == before, "Shutdown published a pending stamp.");
    }
}

void testBackgroundSelection() {
    const GlfwSession glfw;
    const auto window = createTestWindow();
    const ImGuiSession imgui;
    GlobeRenderer renderer(std::filesystem::path(OSWALD_RESOURCE_DIR) / "shaders");
    const auto maps = std::filesystem::path(OSWALD_RESOURCE_DIR) / "assets/colormaps";
    renderer.SetColorMap(ColorMap::Load(maps / "default.map"));
    renderer.SetSelectionColorMap(ColorMap::Load(maps / "grayscale.map"));
    renderer.SetGraticuleEnabled(false);
    const auto selectionFrame = [&] {
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        renderer.Draw(200, 200);
        std::vector<unsigned char> pixels(200 * 200 * 3);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, 200, 200, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
        return pixels;
    };
    for (const std::string_view mode : {"replace", "additive", "inactive", "noop", "discard", "failure", "drain",
                                       "mesh", "revision", "document", "target", "no-layer", "polygon",
                                       "polygon-additive", "polygon-additive-noop", "clear", "clear-zero"}) {
        SphericalGrid grid({1000, 0.0, 42});
        grid.AddElevationLayer("Other", "default.map", "grayscale.map");
        grid.SetActiveLayer("Elevation");
        const auto count = grid.GetSnapshot()->GetVertices().size();
        const bool active = mode != "inactive";
        const std::vector<float> original(count, mode == "noop" || mode == "polygon-additive-noop" ? 1.0F :
                                               mode == "clear-zero" || !active ? 0.0F : 0.25F);
        grid.SetSelectionWeights(original, active);
        if (mode == "no-layer") grid.DeactivateActiveLayer();
        renderer.UploadGrid(*grid.GetSnapshot());
        auto originalFrame = selectionFrame();
        UIManager ui(grid.GetSnapshot()->GetOptions(),
                     std::filesystem::path(OSWALD_RESOURCE_DIR) / "assets/colormaps");
        CameraController camera;
        ui.SetCameraController(&camera);
        auto& history = UIManagerTestAccess::history(ui);
        const auto before = grid.GetSnapshot();
        const bool additive = mode == "additive" || mode == "noop" || mode.starts_with("polygon-additive");
        const std::vector<glm::dvec3> polygon = mode.starts_with("polygon")
            ? std::vector<glm::dvec3>{{-0.3, -1, -0.3}, {0.3, -1, -0.3}, {0, -1, 0.3}}
            : std::vector<glm::dvec3>{};
        const bool clearing = mode.starts_with("clear");
        UIManagerTestAccess::startSelection(ui, grid, additive, polygon, clearing);
        if (polygon.empty() && !clearing) {
            ImGui::GetIO().AddMousePosEvent(-10, -10);
            ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
            const auto start = std::chrono::steady_clock::now();
            for (int i = 0; i < 10; ++i) {
                ImGui::NewFrame();
                check(!ui.Render(grid, renderer), "Background selection requested exit.");
                ImGui::Render();
            }
            check(std::chrono::steady_clock::now() - start < std::chrono::seconds(1) &&
                  UIManagerTestAccess::selectionBusy(ui) && !UIManagerTestAccess::selectionFinishing(ui),
                  "Selection worker blocked frames or finished before release.");
            const auto zoom = camera.GetZoom();
            RouteScroll(&ui, camera, 0, 1, false, false, false, false);
            check(camera.GetZoom() != zoom, "Selection worker blocked navigation.");
        }
        check(grid.GetSnapshot() == before && history.Size() == 0 && !ui.TryBeginAutomationEdit(),
              "Unfinished selection changed the model/history or released the automation gate.");
        bool rejectedBrush = false, rejectedFilter = false, rejectedGpu = false;
        try { UIManagerTestAccess::startBrush(ui, grid); } catch (const std::logic_error&) { rejectedBrush = true; }
        try { UIManagerTestAccess::startFilter(ui, FillFilter{}, grid, renderer); }
        catch (const std::logic_error&) { rejectedFilter = true; }
        try { UIManagerTestAccess::gpuSelection(ui, grid, SelectionComputeOperation::Invert); }
        catch (const std::logic_error&) { rejectedGpu = true; }
        check(rejectedBrush && rejectedFilter && rejectedGpu, "Selection worker did not gate other editors.");
        auto expected = additive && active ? original : std::vector<float>(count, 0);
        if (!polygon.empty()) {
            expected = SelectSphericalPolygon(*before, polygon);
            if (additive) {
                for (std::size_t i = 0; i < count; ++i) expected[i] = std::max(expected[i], original[i]);
            }
        } else if (!clearing) {
            RadiusSelectionTool tool;
            SelectionSettings settings;
            settings.radius = 3500;
            settings.falloffPercent = 80;
            for (const glm::dvec3 center : {glm::dvec3{0, -1, 0}, glm::dvec3{0.3, -1, 0.2},
                                            glm::dvec3{-0.2, -1, -0.1}}) {
                UIManagerTestAccess::queueSelection(ui, center, settings);
                tool.Apply(*before, center, expected, settings);
                settings.radius *= 0.7;
                settings.falloffPercent *= 0.5;
            }
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (mode != "drain" && UIManagerTestAccess::selectionPreview(ui) != expected) {
                check(std::chrono::steady_clock::now() < deadline, "Selection previews lost worker output.");
                UIManagerTestAccess::pollSelection(ui, grid, renderer);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            check(grid.GetSnapshot() == before && history.Size() == 0,
                  "Selection preview changed stored selection or history.");
            if (mode == "failure") {
                settings.radius = -1;
                UIManagerTestAccess::queueSelection(ui, {0, -1, 0}, settings);
            }
        }
        if (mode == "mesh") grid.AdvanceMeshRevision();
        if (mode == "revision") grid.AdvanceDocumentRevision();
        if (mode == "document") {
            SphericalGrid replacement(before->GetOptions());
            ProjectFile::Install(grid, replacement);
            renderer.UploadGrid(*grid.GetSnapshot());
            originalFrame = selectionFrame();
        }
        if (mode == "target") grid.SetActiveLayer("Other");
        const auto beforeCompletion = grid.GetSnapshot();
        UIManagerTestAccess::finishSelection(ui, mode == "discard");
        UIManagerTestAccess::awaitSelection(ui, grid, renderer);
        const bool stale = mode == "mesh" || mode == "revision" || mode == "document" || mode == "target";
        if (mode == "discard" || mode == "failure" || mode == "noop" || stale) {
            check(grid.GetSnapshot() == beforeCompletion && history.Size() == 0,
                  "Discarded, failed, stale or no-op selection changed model/history.");
            check(selectionFrame() == originalFrame, "Rejected or no-op selection did not restore its render preview.");
            if (mode == "failure" || stale) {
                check(!UIManagerTestAccess::selectionError(ui).empty(), "Rejected selection hid its error.");
            }
        } else {
            const auto matches = [&](const std::vector<float>& values, bool selected) {
                if (grid.GetSnapshot()->HasSelection() != selected) return false;
                const auto& vertices = grid.GetSnapshot()->GetVertices();
                for (std::size_t i = 0; i < count; ++i) if (vertices[i].selectionWeight != values[i]) return false;
                return true;
            };
            check(history.Size() == 1 && matches(expected, !clearing),
                  "Selection changed results, captured settings, or one-command commit.");
            check(history.Undo() && matches(original, active) && history.Redo() && matches(expected, !clearing),
                  "Background selection undo/redo did not restore weights and active state.");
        }
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        ImGui::NewFrame();
        ImGui::Render();
        UIManagerTestAccess::startSelection(ui, grid);
        UIManagerTestAccess::finishSelection(ui, true);
        UIManagerTestAccess::awaitSelection(ui, grid, renderer);
        check(ui.TryBeginAutomationEdit(), "Selection completion did not release the automation gate.");
        ui.EndAutomationEdit();
    }
    {
        SphericalGrid grid({1000, 0.0, 42});
        renderer.UploadGrid(*grid.GetSnapshot());
        UIManager ui(grid.GetSnapshot()->GetOptions());
        UIManagerTestAccess::checkSelectionQueue(ui);
    }
    {
        SphericalGrid grid({1000, 0.0, 42});
        renderer.UploadGrid(*grid.GetSnapshot());
        const auto before = grid.GetSnapshot();
        {
            UIManager ui(grid.GetSnapshot()->GetOptions());
            UIManagerTestAccess::startSelection(ui, grid);
            SelectionSettings settings;
            settings.radius = 20000;
            for (int i = 0; i < 64; ++i) UIManagerTestAccess::queueSelection(ui, {0, -1, 0}, settings);
        }
        check(grid.GetSnapshot() == before, "Selection shutdown committed pending input.");
    }
}

void testBackgroundBrushes() {
    const GlfwSession glfw;
    const auto window = createTestWindow();
    const ImGuiSession imgui;
    GlobeRenderer renderer(std::filesystem::path(OSWALD_RESOURCE_DIR) / "shaders");
    const auto maps = std::filesystem::path(OSWALD_RESOURCE_DIR) / "assets/colormaps";
    const auto brushFrame = [&] {
        renderer.SetGraticuleEnabled(false);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        renderer.Draw(200, 200);
        std::vector<unsigned char> pixels(200 * 200 * 3);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, 200, 200, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
        return pixels;
    };
    for (const bool continuous : {false, true}) {
        for (const bool noData : {false, true}) {
            SphericalGrid grid({1000, 0.0, 42});
            const auto count = grid.GetSnapshot()->GetVertices().size();
            grid.SetLayerData(grid.GetElevationLayer(), std::vector<float>(count, 0),
                              std::vector<std::uint8_t>(count, noData ? 0 : 1));
            renderer.UploadGrid(*grid.GetSnapshot());
            UIManager ui(grid.GetSnapshot()->GetOptions(), maps);
            UIManagerTestAccess::syncLayers(ui, grid, renderer);
            const auto before = grid.GetSnapshot();
            const auto originalFrame = brushFrame();
            const auto target = before->FindNearest({0, -1, 0});
            auto& history = UIManagerTestAccess::history(ui);
            ElevationBrushTool elevation;
            RaiseLowerBrushTool raise;
            const BrushTool& tool = continuous ? static_cast<const BrushTool&>(raise)
                                               : static_cast<const BrushTool&>(elevation);
            BrushSettings settings;
            settings.radius = 3500;
            settings.falloffPercent = 0;
            settings.value = 10000;
            settings.raiseLowerRate = 10000;
            UIManagerTestAccess::setBrushActive(ui, true);
            ImGui::GetIO().AddMousePosEvent(-10, -10);
            ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
            UIManagerTestAccess::startBrush(ui, grid);
            const auto frame = [&] {
                ImGui::NewFrame();
                check(!ui.Render(grid, renderer), "Painting preview requested exit.");
                ImGui::Render();
            };
            const auto awaitPreview = [&](float expected) {
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
                do {
                    check(std::chrono::steady_clock::now() < deadline,
                          "Brush preview did not publish while the mouse was held.");
                    frame();
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                } while (UIManagerTestAccess::brushPreview(ui, target) != expected);
            };
            UIManagerTestAccess::queueDab(ui, tool, settings, 1);
            awaitPreview(10000);
            const auto firstFrame = brushFrame();
            check(firstFrame != originalFrame, "First brush dab was not visible before release.");
            for (int i = 0; i < 3; ++i) frame();
            check(UIManagerTestAccess::brushPreview(ui, target) == 10000 &&
                  brushFrame() == firstFrame,
                  "Idle painting frames lost the initial brush preview.");
            settings.value = 20000;
            UIManagerTestAccess::queueDab(ui, tool, settings, 1);
            awaitPreview(20000);
            const auto secondFrame = brushFrame();
            check(secondFrame != firstFrame, "Later brush dab was not visible before release.");
            check(grid.GetSnapshot() == before && history.Size() == 0 &&
                  UIManagerTestAccess::brushBusy(ui) && !UIManagerTestAccess::brushFinishing(ui),
                  "Live brush preview committed or finished before release.");
            ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
            frame();
            UIManagerTestAccess::awaitBrush(ui, grid, renderer);
            check(grid.GetElevationLayer().GetValues()[target] == 20000 &&
                  grid.GetElevationLayer().HasData(target) && history.Size() == 1,
                  "Brush release did not commit the visible preview as one edit.");
            UIManagerTestAccess::syncLayers(ui, grid, renderer);
            check(brushFrame() == secondFrame, "Brush release changed the rendered preview.");
            check(history.Undo(), "Live brush preview undo failed.");
            UIManagerTestAccess::syncLayers(ui, grid, renderer);
            check(brushFrame() == originalFrame, "Undo did not restore the terrain before painting.");
            check(history.Redo(), "Live brush preview redo failed.");
            UIManagerTestAccess::syncLayers(ui, grid, renderer);
            check(brushFrame() == secondFrame, "Redo did not restore the painted terrain.");
        }
    }
    struct Barrier {
        std::promise<void> entered, release;
        std::shared_future<void> released = release.get_future().share();
        std::vector<double> elapsed;
    };
    class HeldBrush final : public BrushTool {
    public:
        std::shared_ptr<Barrier> barrier;
        std::thread::id owner;
        bool continuous = true, fail = false, invalid = false;
        float value = 1;
        std::unique_ptr<BrushTool> Clone() const override { return std::make_unique<HeldBrush>(*this); }
        std::string_view GetName() const override { return "Held brush"; }
        bool IsContinuous() const override { return continuous; }
        std::vector<std::size_t> Apply(const SphericalGridSnapshot&, glm::dvec3,
                                      std::vector<float>& values, const BrushSettings&,
                                      double elapsed) const override {
            check(std::this_thread::get_id() != owner, "Dab ran on the UI thread.");
            if (barrier->elapsed.empty()) {
                barrier->entered.set_value();
                barrier->released.wait();
            }
            barrier->elapsed.push_back(elapsed);
            if (fail) throw std::runtime_error("Expected dab failure.");
            if (invalid) return {values.size()};
            values[0] = values[0] * 2 + value * static_cast<float>(elapsed);
            return {0};
        }
    };
    struct Release {
        std::shared_ptr<Barrier> barrier;
        ~Release() { if (barrier) barrier->release.set_value(); }
    };
    for (const auto* outcome : {"continuous", "noncontinuous", "noop", "discard", "stale", "failure",
                                "invalid", "overload"}) {
        SphericalGrid grid({1000, 0.0, 42});
        renderer.UploadGrid(*grid.GetSnapshot());
        UIManager ui(grid.GetSnapshot()->GetOptions(),
                     std::filesystem::path(OSWALD_RESOURCE_DIR) / "assets/colormaps");
        CameraController camera;
        ui.SetCameraController(&camera);
        auto& history = UIManagerTestAccess::history(ui);
        const auto before = grid.GetSnapshot();
        HeldBrush tool;
        tool.barrier = std::make_shared<Barrier>();
        tool.owner = std::this_thread::get_id();
        tool.continuous = std::string_view(outcome) != "noncontinuous" &&
                          std::string_view(outcome) != "overload";
        const auto barrier = tool.barrier;
        UIManagerTestAccess::startBrush(ui, grid);
        Release release{barrier};
        UIManagerTestAccess::queueDab(ui, tool, {}, 0.1);
        check(barrier->entered.get_future().wait_for(std::chrono::seconds(5)) == std::future_status::ready,
              "Dab worker did not start.");
        if (std::string_view(outcome) == "overload") {
            for (std::size_t i = 0; i <= UIManagerTestAccess::brushQueueLimit(); ++i) {
                UIManagerTestAccess::queueDab(ui, tool, {}, 0.1);
            }
            check(UIManagerTestAccess::brushFinishing(ui) &&
                  UIManagerTestAccess::brushError(ui).find("pending-dab limit") != std::string::npos,
                  "Overloaded stroke did not finish with a visible warning.");
        } else {
            tool.value = std::string_view(outcome) == "noop" ? -1 : 2;
            tool.fail = std::string_view(outcome) == "failure";
            tool.invalid = std::string_view(outcome) == "invalid";
            UIManagerTestAccess::queueDab(ui, tool, {}, 0.2);
            tool.value = 3;
            tool.fail = tool.invalid = false;
            if (std::string_view(outcome) != "noop") UIManagerTestAccess::queueDab(ui, tool, {}, 0.3);
        }
        tool.value = 99;
        UIManagerTestAccess::finishBrush(ui, std::string_view(outcome) == "discard");
        if (std::string_view(outcome) == "stale") grid.AdvanceMeshRevision();
        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < 10; ++i) {
            ImGui::NewFrame();
            check(!ui.Render(grid, renderer), "Background brush requested exit.");
            const auto* layersWindow = ImGui::FindWindowByName("Layers");
            check(layersWindow != nullptr && layersWindow->Active,
                  "Layers panel disappeared while a brush stroke was active.");
            ImGui::Render();
        }
        check(std::chrono::steady_clock::now() - start < std::chrono::seconds(1),
              "UI frames waited for a dab worker.");
        check(grid.GetSnapshot() == before && history.Size() == 0 &&
              !ui.TryBeginAutomationEdit() && UIManagerTestAccess::brushBusy(ui),
              "Unfinished stroke mutated the model/history or released the edit gate.");
        const auto zoom = camera.GetZoom();
        RouteScroll(&ui, camera, 0, 1, false, false, false, false);
        check(camera.GetZoom() != zoom, "Background stroke blocked navigation.");
        barrier->release.set_value();
        release.barrier.reset();
        UIManagerTestAccess::awaitBrush(ui, grid, renderer);
        const std::string_view mode(outcome);
        if (mode == "discard" || mode == "stale" || mode == "invalid" || mode == "noop") {
            check(grid.GetSnapshot() == before && history.Size() == 0,
                  "Discarded or invalid stroke changed the model/history.");
            if (mode == "stale" || mode == "invalid") check(!UIManagerTestAccess::brushError(ui).empty(),
                                         "Rejected stroke did not surface an error.");
        } else {
            const auto expected = mode == "overload" ? 0.1F : mode == "noncontinuous" ? 0.9F :
                                  mode == "failure" ? 1.1F : 2.1F;
            check(std::abs(grid.GetElevationLayer().GetValues()[0] - expected) < 0.0001F &&
                  history.Size() == 1, "Dab ordering/settings/elapsed time or stroke history was lost.");
            if (mode == "overload") {
                check(barrier->elapsed.size() == UIManagerTestAccess::brushQueueLimit() + 1 &&
                      !UIManagerTestAccess::brushError(ui).empty(),
                      "Queue overflow dropped accepted dabs or lost its warning.");
            } else {
                check(barrier->elapsed == std::vector<double>{0.1, 0.2, 0.3},
                      "Dab elapsed times were not preserved.");
                if (mode == "failure") {
                    check(UIManagerTestAccess::brushError(ui).find("Expected dab failure") != std::string::npos,
                          "A later successful dab hid an unobserved worker failure.");
                }
            }
            check(history.Undo() && grid.GetElevationLayer().GetValues()[0] == 0 &&
                  history.Redo() && std::abs(grid.GetElevationLayer().GetValues()[0] - expected) < 0.0001F,
                  "Background stroke undo/redo failed.");
        }
        UIManagerTestAccess::startBrush(ui, grid);
        UIManagerTestAccess::finishBrush(ui);
        UIManagerTestAccess::awaitBrush(ui, grid, renderer);
        check(!UIManagerTestAccess::brushBusy(ui), "Stroke worker did not recover.");
    }
    {
        SphericalGrid grid({1000, 0.0, 42});
        grid.AddElevationLayer("Other", "default.map", "grayscale.map");
        grid.SetActiveLayer("Elevation");
        renderer.UploadGrid(*grid.GetSnapshot());
        UIManager ui(grid.GetSnapshot()->GetOptions(),
                     std::filesystem::path(OSWALD_RESOURCE_DIR) / "assets/colormaps");
        UIManagerTestAccess::syncLayers(ui, grid, renderer);
        HeldBrush tool;
        tool.barrier = std::make_shared<Barrier>();
        tool.owner = std::this_thread::get_id();
        UIManagerTestAccess::startBrush(ui, grid);
        Release release{tool.barrier};
        UIManagerTestAccess::queueDab(ui, tool, {}, 1);
        check(tool.barrier->entered.get_future().wait_for(std::chrono::seconds(5)) == std::future_status::ready,
              "Preview worker did not start.");
        tool.barrier->release.set_value();
        release.barrier.reset();
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (UIManagerTestAccess::brushPreview(ui) == 0) {
            check(std::chrono::steady_clock::now() < deadline,
                  "Worker preview was not published before changing the active layer.");
            UIManagerTestAccess::pollBrush(ui, grid, renderer);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        check(grid.GetElevationLayer().GetValues()[0] == 0, "Preview modified the stored layer.");
        grid.SetActiveLayer("Other");
        UIManagerTestAccess::pollBrush(ui, grid, renderer);
        UIManagerTestAccess::awaitBrush(ui, grid, renderer);
        for (const auto& layer : grid.GetLayers()) {
            check(layer->GetValues()[0] == 0, "Stale preview committed to the old or new target.");
        }
        renderer.Draw(640, 480);
        check(glGetError() == GL_NO_ERROR && UIManagerTestAccess::history(ui).Size() == 0 &&
              !UIManagerTestAccess::brushError(ui).empty(), "Stale preview cleanup failed.");
    }
    {
        SphericalGrid grid({1000, 0.0, 42});
        renderer.UploadGrid(*grid.GetSnapshot());
        auto ui = std::make_unique<UIManager>(grid.GetSnapshot()->GetOptions());
        HeldBrush tool;
        tool.barrier = std::make_shared<Barrier>();
        tool.owner = std::this_thread::get_id();
        UIManagerTestAccess::startBrush(*ui, grid);
        Release release{tool.barrier};
        UIManagerTestAccess::queueDab(*ui, tool, {}, 1);
        check(tool.barrier->entered.get_future().wait_for(std::chrono::seconds(5)) == std::future_status::ready,
              "Shutdown worker did not start.");
        std::jthread unblock([barrier = tool.barrier] {
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
            barrier->release.set_value();
        });
        release.barrier.reset();
        ui.reset();
        check(tool.barrier->elapsed == std::vector<double>{1} && grid.GetElevationLayer().GetValues()[0] == 0,
              "Shutdown did not join/discard the outstanding dab.");
    }
}

void testBackgroundFilters() {
    const GlfwSession glfw;
    const auto window = createTestWindow();
    const ImGuiSession imgui;
    GlobeRenderer renderer(std::filesystem::path(OSWALD_RESOURCE_DIR) / "shaders");
    SphericalGrid grid({1000, 0.0, 43});
    renderer.UploadGrid(*grid.GetSnapshot());
    UIManager ui(grid.GetSnapshot()->GetOptions(),
                 std::filesystem::path(OSWALD_RESOURCE_DIR) / "assets/colormaps");
    CameraController camera;
    ui.SetCameraController(&camera);
    auto& history = UIManagerTestAccess::history(ui);
    struct Barrier {
        std::promise<void> entered, release;
        std::shared_future<void> released = release.get_future().share();
    };
    class HeldFilter final : public Filter {
    public:
        std::shared_ptr<Barrier> barrier;
        std::thread::id uiThread;
        bool fail = false;
        bool invalidSize = false, invalidValue = false;
        float value = 42;
        std::unique_ptr<Filter> Clone() const override { return std::make_unique<HeldFilter>(*this); }
        std::string_view GetName() const override { return "Held test filter"; }
        std::vector<float> Apply(const SphericalGridSnapshot&, std::span<const float> input,
                                std::span<const std::uint8_t>) const override {
            check(std::this_thread::get_id() != uiThread, "Filter calculated on the UI thread.");
            barrier->entered.set_value();
            barrier->released.wait();
            if (fail) throw std::runtime_error("Expected filter failure.");
            if (invalidSize) return {};
            if (invalidValue) return std::vector<float>(input.size(), std::numeric_limits<float>::quiet_NaN());
            return std::vector<float>(input.size(), value);
        }
    };
    // Always release the worker before UIManager's joining destructor, even on assertion failure.
    struct Release {
        std::shared_ptr<Barrier> barrier;
        ~Release() { if (barrier) barrier->release.set_value(); }
    };
    for (const auto* outcome : {"commit", "cancel", "stale", "failure", "invalid size", "invalid value"}) {
        auto barrier = std::make_shared<Barrier>();
        HeldFilter filter;
        filter.barrier = barrier;
        filter.uiThread = std::this_thread::get_id();
        filter.fail = std::string_view(outcome) == "failure";
        filter.invalidSize = std::string_view(outcome) == "invalid size";
        filter.invalidValue = std::string_view(outcome) == "invalid value";
        const auto before = grid.GetSnapshot();
        const auto historySize = history.Size();
        UIManagerTestAccess::startFilter(ui, filter, grid, renderer);
        Release release{barrier};
        if (barrier->entered.get_future().wait_for(std::chrono::seconds(5)) != std::future_status::ready) {
            UIManagerTestAccess::awaitFilter(ui, grid, renderer);
            throw std::runtime_error(std::string("Filter worker did not start (") + outcome + "): " +
                                     UIManagerTestAccess::filterError(ui));
        }
        filter.value = 99;
        check(UIManagerTestAccess::filterBusy(ui) && grid.GetSnapshot() == before &&
              history.Size() == historySize && !ui.TryBeginAutomationEdit(),
              "Unfinished filter changed the model or admitted automation.");
        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < 10; ++i) {
            ImGui::NewFrame();
            check(!ui.Render(grid, renderer), "Background filter requested exit.");
            ImGui::Render();
        }
        check(std::chrono::steady_clock::now() - start < std::chrono::seconds(1),
              "UI frames waited for a filter worker.");
        const auto zoom = camera.GetZoom();
        RouteScroll(&ui, camera, 0, 1, false, false, false, false);
        check(camera.GetZoom() != zoom, "Filter blocked camera navigation.");
        if (std::string_view(outcome) == "cancel") UIManagerTestAccess::discardFilter(ui);
        check(UIManagerTestAccess::filterBusy(ui), "Cancellation released the gate before calculation stopped.");
        if (std::string_view(outcome) == "stale") grid.AdvanceMeshRevision();
        barrier->release.set_value();
        release.barrier.reset();
        UIManagerTestAccess::awaitFilter(ui, grid, renderer);
        if (std::string_view(outcome) == "commit") {
            check(grid.GetElevationLayer().GetValues()[0] == 42 && history.Size() == historySize + 1,
                  "Worker did not use cloned settings or create exactly one edit.");
            check(history.Undo() && grid.GetElevationLayer().GetValues()[0] == 0 &&
                  history.Redo() && grid.GetElevationLayer().GetValues()[0] == 42,
                  "Background filter undo/redo failed.");
        } else {
            check(history.Size() == historySize && grid.GetElevationLayer().GetValues()[0] == 42,
                  "Discarded/failed/stale worker changed data or history.");
            if (std::string_view(outcome) == "failure") {
                check(UIManagerTestAccess::filterError(ui).find("Expected filter failure") != std::string::npos,
                      "Background filter error was not surfaced.");
            } else if (filter.invalidSize || filter.invalidValue) {
                check(UIManagerTestAccess::filterError(ui).find(
                          filter.invalidSize ? "invalid result size" : "invalid elevation") != std::string::npos,
                      "Invalid worker output was not rejected explicitly.");
            }
        }
    }
    UIManagerTestAccess::setBackend(ui, ComputeBackendPreference::Gpu);
    auto* context = glfwGetCurrentContext();
    FillFilter fill;
    fill.SetSettings({FillOperation::Replace, 75});
    UIManagerTestAccess::applyFilter(ui, fill, grid, renderer);
    check(glfwGetCurrentContext() == context && grid.GetElevationLayer().GetValues()[0] == 75,
          "GPU filter changed the UI context binding or produced incorrect output.");
    auto curve = ValueMappingFilter::IdentityCurve();
    curve.Points[0].Points[ImCurvePointType_Start].Y = 100;
    curve.Points[1].Points[ImCurvePointType_Start].Y = 100;
    const auto historySize = history.Size();
    UIManagerTestAccess::applyFilter(ui, ValueMappingFilter(curve), grid, renderer);
    check(grid.GetElevationLayer().GetValues()[0] == 100 && history.Size() == historySize + 1,
          "Mapping failed with the GPU backend or did not record one history entry.");
    check(history.Undo() && grid.GetElevationLayer().GetValues()[0] == 75 &&
          history.Redo() && grid.GetElevationLayer().GetValues()[0] == 100,
          "Mapping undo/redo failed.");
    UIManagerTestAccess::syncLayers(ui, grid, renderer);
    renderer.Draw(640, 480);
    check(glGetError() == GL_NO_ERROR, "Worker context damaged UI rendering state.");
}

void testValueMappingDialog() {
    const GlfwSession glfw;
    const auto window = createTestWindow();
    const ImGuiSession imgui;
    GlobeRenderer renderer(std::filesystem::path(OSWALD_RESOURCE_DIR) / "shaders");
    SphericalGrid grid({1000, 0.0, 43});
    renderer.UploadGrid(*grid.GetSnapshot());
    UIManager ui(grid.GetSnapshot()->GetOptions(),
                 std::filesystem::path(OSWALD_RESOURCE_DIR) / "assets/colormaps");
    auto& io = ImGui::GetIO();
    const auto frame = [&] {
        ImGui::NewFrame();
        check(!ui.Render(grid, renderer), "Mapping dialog requested exit.");
        ImGui::Render();
    };
    const auto findItem = [&](ImGuiID id, const ImRect& rect, const char* name) {
        for (float y = rect.Min.y + 2; y < rect.Max.y; y += 4) {
            for (float x = rect.Min.x + 2; x < rect.Max.x; x += 4) {
                io.AddMousePosEvent(x, y);
                frame();
                if (ImGui::GetCurrentContext()->HoveredId == id) return ImVec2(x, y);
            }
        }
        throw std::runtime_error(std::string("Could not locate mapping dialog control: ") + name);
    };
    const auto click = [&](ImVec2 position) {
        io.AddMousePosEvent(position.x, position.y);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
    };
    frame();
    frame();
    auto* menuBar = ImGui::FindWindowByName("##MainMenuBar");
    check(menuBar && menuBar->Active, "Main menu bar was not rendered.");
    float menuX = menuBar->DC.CursorStartPos.x + ImGui::GetStyle().ItemSpacing.x * 0.5F;
    for (const auto* name : {"File", "Automation", "Help", "Edit", "Select", "Brushes"}) {
        menuX += ImGui::CalcTextSize(name).x + ImGui::GetStyle().ItemSpacing.x * 2.0F;
    }
    click(ImVec2(menuX + ImGui::CalcTextSize("Filter").x * 0.5F,
                 menuBar->Pos.y + menuBar->Size.y * 0.5F));
    frame();
    auto& popups = ImGui::GetCurrentContext()->OpenPopupStack;
    check(!popups.empty() && popups.back().Window, "Filter menu did not open.");
    auto* menu = popups.back().Window;
    const ImVec2 menuItem(menu->DC.CursorStartPos.x + 20.0F,
                          menu->DC.CursorStartPos.y + ImGui::GetTextLineHeight() * 0.5F);
    io.AddMousePosEvent(menuItem.x, menuItem.y);
    frame();
    check(ImGui::GetCurrentContext()->HoveredId == menu->GetID("Map values..."),
          "Map values menu item was not available.");
    click(menuItem);
    check(UIManagerTestAccess::valueMappingOpen(ui), "Map values menu item did not open the dialog.");
    check(!ui.TryBeginAutomationEdit(), "Mapping dialog did not block automation edits.");
    frame();
    frame();
    auto* dialog = ImGui::FindWindowByName("Map values");
    check(dialog && dialog->Active, "Mapping dialog was not rendered.");
    const auto previewId = ImHashStr("Canvas", 0, dialog->GetID("Value mapping curve"));
    click(findItem(previewId, dialog->InnerRect, "curve preview"));
    frame();
    auto* editor = ImGui::FindWindowByName("Value mapping curve");
    check(editor && editor->Active, "ImCurve editor did not open.");
    for (int i = 0; i < 25; ++i) frame();
    const ImVec2 point((editor->InnerRect.Min.x + editor->InnerRect.Max.x) * 0.5F,
                       editor->InnerRect.Min.y + editor->InnerRect.GetHeight() * 0.25F);
    io.AddMousePosEvent(point.x, point.y);
    io.AddMouseWheelEvent(0, 4);
    frame();
    click(point);
    click(point);
    click(findItem(editor->GetID("#CLOSE"), editor->OuterRectClipped, "curve close"));
    frame();
    click(findItem(dialog->GetID("Apply"), dialog->InnerRect, "Apply"));
    UIManagerTestAccess::awaitFilter(ui, grid, renderer);
    const auto mapped = grid.GetElevationLayer().GetValues()[0];
    check(mapped > 12000 && mapped < 22000 && ui.GetUndoStack().Size() == 1,
          "Curve editing or fixed axis scaling did not map the active layer correctly.");
    auto& history = UIManagerTestAccess::history(ui);
    check(history.Undo() && grid.GetElevationLayer().GetValues()[0] == 0 &&
          history.Redo() && grid.GetElevationLayer().GetValues()[0] > 1000,
          "Interactive mapping undo/redo failed.");

    UIManagerTestAccess::openValueMapping(ui);
    frame();
    frame();
    const auto revision = grid.GetDocumentRevision();
    click(findItem(dialog->GetID("Cancel"), dialog->InnerRect, "Cancel"));
    check(!UIManagerTestAccess::valueMappingOpen(ui) && grid.GetDocumentRevision() == revision &&
          ui.GetUndoStack().Size() == 1, "Cancel changed the document or history.");
}

void testAutomationUiGate() {
    const GlfwSession glfw;
    const auto window = createTestWindow();
    const ImGuiSession imgui;
    GlobeRenderer renderer(std::filesystem::path(OSWALD_RESOURCE_DIR) / "shaders");
    SphericalGrid grid({1000, 0.0, 43});
    renderer.UploadGrid(*grid.GetSnapshot());
    UIManager ui(grid.GetSnapshot()->GetOptions(),
                 std::filesystem::path(OSWALD_RESOURCE_DIR) / "assets/colormaps");
    CameraController camera;
    ui.SetCameraController(&camera);
    auto& history = UIManagerTestAccess::history(ui);
    class TestCommand final : public UndoableCommand {
    public:
        explicit TestCommand(int& value) : value_(value) {}
        void redo() override { value_ = 1; }
        void undo() override { value_ = 0; }
    private:
        int& value_;
    };
    int value = 0;
    history.Execute(std::make_unique<TestCommand>(value));
    auto& io = ImGui::GetIO();
    auto frame = [&] {
        ImGui::NewFrame();
        check(!ui.Render(grid, renderer), "UI requested exit during gate test.");
        ImGui::Render();
    };
    frame();
    UIManagerTestAccess::setPendingFill(ui, true);
    check(!ui.TryBeginAutomationEdit(), "Gate admitted a pending filter dialog.");
    UIManagerTestAccess::setPendingFill(ui, false);
    UIManagerTestAccess::setPendingLayer(ui, true);
    check(!ui.TryBeginAutomationEdit(), "Gate admitted a pending layer dialog.");
    UIManagerTestAccess::setPendingLayer(ui, false);
    UIManagerTestAccess::setNameEdit(ui, &grid.GetElevationLayer());
    check(!ui.TryBeginAutomationEdit(), "Gate admitted an unfinished layer name edit.");
    UIManagerTestAccess::setNameEdit(ui, nullptr);
    UIManagerTestAccess::setStroke(ui, true);
    check(!ui.TryBeginAutomationEdit(), "Gate admitted an active brush stroke.");
    UIManagerTestAccess::setStroke(ui, false);
    frame();

    auto* panel = ImGui::FindWindowByName("Layers");
    check(panel != nullptr, "Layers panel missing.");
    const auto buttonId = panel->GetID("New layer");
    ImVec2 button(-1, -1);
    for (float y = panel->InnerRect.Min.y + 2; y < panel->InnerRect.Max.y && button.x < 0; y += 3) {
        for (float x = panel->InnerRect.Min.x + 2; x < panel->InnerRect.Max.x; x += 3) {
            io.AddMousePosEvent(x, y);
            frame();
            if (ImGui::GetCurrentContext()->HoveredId == buttonId) {
                button = ImVec2(x, y);
                break;
            }
        }
    }
    check(button.x >= 0, "Could not locate new layer button.");
    io.AddMousePosEvent(-1, -1);
    frame();
    UIManagerTestAccess::setBrushActive(ui, true);
    check(ui.TryBeginAutomationEdit() && ui.IsAutomationEditActive(),
          "Gate could not be acquired.");
    check(!ui.TryBeginAutomationEdit(), "Gate allowed two simultaneous owners.");
    check(!ui.IsBrushActive() && !ui.HandleBrushScroll(1, true, false, false) &&
          !ui.HandleStampScroll(1, true, false),
          "Edit tools intercepted navigation while gated.");
    const auto zoomBefore = camera.GetZoom();
    RouteScroll(&ui, camera, 0, 1, false, false, false, false);
    check(camera.GetZoom() != zoomBefore, "Camera zoom was blocked during an automation edit.");
    io.AddMousePosEvent(button.x, button.y);
    frame();
    const auto disabledColor = ImGui::GetColorU32(ImGuiCol_Button,
                                                   ImGui::GetStyle().DisabledAlpha);
    check(std::ranges::any_of(panel->DrawList->VtxBuffer,
                              [&](const ImDrawVert& vertex) { return vertex.col == disabledColor; }),
          "Layer controls were not drawn with the disabled style.");
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    frame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    frame();
    check(grid.GetLayers().size() == 1 && ImGui::GetCurrentContext()->OpenPopupStack.empty(),
          "Disabled layer control opened a dialog or changed layers.");
    io.AddKeyEvent(ImGuiMod_Ctrl, true);
    io.AddKeyEvent(ImGuiKey_Z, true);
    frame();
    io.AddKeyEvent(ImGuiKey_Z, false);
    frame();
    io.AddKeyEvent(ImGuiKey_O, true);
    frame();
    io.AddKeyEvent(ImGuiKey_O, false);
    io.AddKeyEvent(ImGuiMod_Ctrl, false);
    frame();
    check(value == 1 && history.CanUndo() && ImGui::GetCurrentContext()->OpenPopupStack.empty(),
          "A gated history or project shortcut ran.");
    ui.EndAutomationEdit();
    check(!ui.IsAutomationEditActive(), "Gate did not release.");
    check(ui.IsBrushActive(), "Gate did not restore the previously selected editing tool.");
    UIManagerTestAccess::setBrushActive(ui, false);
    io.AddMousePosEvent(button.x, button.y);
    frame();
    frame();
    check(ImGui::GetCurrentContext()->HoveredId == buttonId,
          "Layer control was not re-enabled.");
    io.AddKeyEvent(ImGuiMod_Ctrl, true);
    io.AddKeyEvent(ImGuiKey_Z, true);
    frame();
    io.AddKeyEvent(ImGuiKey_Z, false);
    io.AddKeyEvent(ImGuiMod_Ctrl, false);
    frame();
    check(value == 0 && history.CanRedo(), "Undo did not resume after gate release.");
}

void testOperationsService() {
    const GlfwSession glfw;
    const auto window = createTestWindow();
    const ImGuiSession imgui;
    GlobeRenderer renderer(std::filesystem::path(OSWALD_RESOURCE_DIR) / "shaders");
    SphericalGrid grid({1000, 0.0, 43});
    renderer.UploadGrid(*grid.GetSnapshot());
    UIManager ui(grid.GetSnapshot()->GetOptions(),
                 std::filesystem::path(OSWALD_RESOURCE_DIR) / "assets/colormaps");
    const auto count = grid.GetSnapshot()->GetVertices().size();
    auto& lower = grid.GetElevationLayer();
    const auto lowerId = lower.GetIdentity()->value;
    auto& target = grid.AddElevationLayer("Target", "default.map", "grayscale.map");
    const auto targetId = target.GetIdentity()->value;
    grid.SetElevations(std::vector<float>(count, 10.0F));
    target.SetValidity(std::vector<std::uint8_t>(count, 1));
    UIManagerTestAccess::syncLayers(ui, grid, renderer);
    auto& history = UIManagerTestAccess::history(ui);
    OperationsService service(grid, renderer, history);
    FillFilter filter;
    filter.SetSettings({FillOperation::Replace, 100.0F});

    const auto queryRevision = grid.GetDocumentRevision();
    const auto project = service.DescribeProject();
    const auto descriptions = service.DescribeLayers();
    check(project.documentId == grid.GetDocumentId() &&
              project.activeLayerId == targetId && project.revision == queryRevision &&
              descriptions.size() == 2 && descriptions[0].id == targetId &&
              descriptions[0].validityCount == count &&
              grid.GetDocumentRevision() == queryRevision,
          "Project/layer queries changed state or returned incorrect descriptions.");
    const auto expectRejected = [&](auto action) {
        const auto revision = grid.GetDocumentRevision();
        const auto snapshot = grid.GetSnapshot();
        const auto historySize = history.Size();
        bool rejected = false;
        try { action(); } catch (const std::exception&) { rejected = true; }
        check(rejected && grid.GetDocumentRevision() == revision &&
                  grid.GetSnapshot() == snapshot && history.Size() == historySize,
              "Invalid operation changed the document or history.");
    };
    expectRejected([&] { service.ApplyFillFilter(filter, lowerId); });
    expectRejected([&] { service.ApplyFillFilter(filter, "foreign"); });
    expectRejected([&] { service.SelectByValue(2, 1, 0, {}, targetId); });
    expectRejected([&] {
        service.SelectByValue(0, 20, 0, [](auto, auto, double, double, double) {
            return std::vector<float>{1.0F};
        }, targetId);
    });
    expectRejected([&] {
        service.ApplyFillFilter(filter, targetId, [](const auto&, auto, auto) {
            return std::vector<float>{1.0F};
        });
    });
    const auto preparationBytes = service.SelectionPreparationBytes(targetId);
    check(preparationBytes > grid.GetSnapshot()->RetainedBytesUpperBound(),
          "Preparation estimate did not include the retained snapshot.");
    automation::MemoryBudget tooSmall(preparationBytes - 1);
    expectRejected([&] { (void)service.CaptureSelection(tooSmall, targetId); });
    check(tooSmall.Reserved() == 0, "Failed capture retained preparation budget.");
    automation::MemoryBudget preparationBudget(preparationBytes);
    auto selectionInput = service.CaptureSelection(preparationBudget, targetId);
    check(preparationBudget.Reserved() == preparationBytes,
          "Capture did not reserve the estimated preparation memory.");
    expectRejected([&] { (void)service.CaptureSelection(preparationBudget, targetId); });
    auto selectionFuture = std::async(std::launch::async,
        [input = std::move(selectionInput)]() mutable {
            return OperationsService::PrepareSelectionByValue(std::move(input), 0, 20, 0);
        });
    auto preparedSelection = selectionFuture.get();
    check(preparationBudget.Reserved() == preparationBytes,
          "Preparation did not retain the reservation.");
    const auto retainedBytes = OperationsService::SelectionHistoryBytes(preparedSelection);
    check(retainedBytes > count * sizeof(float) * 2,
          "Prepared selection history did not account for geometry and command storage.");
    check(service.CommitSelection(std::move(preparedSelection), retainedBytes).changed &&
              grid.GetSnapshot()->HasSelection() && history.AutomationRetainedBytes() == retainedBytes,
          "Prepared selection did not commit or account for history.");
    check(preparationBudget.Reserved() == 0, "Commit did not release preparation memory.");
    automation::MemoryBudget subsequentBudget(service.SelectionPreparationBytes(targetId));
    auto rejectedSelection = OperationsService::PrepareSelectionByValue(
        service.CaptureSelection(subsequentBudget, targetId), 0, 20, 0);
    expectRejected([&] { service.CommitSelection(std::move(rejectedSelection), retainedBytes); });
    check(subsequentBudget.Reserved() == 0, "Failed commit retained preparation memory.");
    automation::MemoryBudget clearBudget(service.SelectionPreparationBytes());
    auto preparedClear = OperationsService::PrepareClearSelection(
        service.CaptureSelection(clearBudget));
    const auto clearBytes = OperationsService::SelectionHistoryBytes(preparedClear);
    check(service.CommitSelection(std::move(preparedClear), retainedBytes + clearBytes).changed &&
              !grid.GetSnapshot()->HasSelection(), "Prepared clear did not commit.");
    check(history.Undo() && grid.GetSnapshot()->HasSelection(), "Prepared clear undo failed.");
    check(history.Undo() && !grid.GetSnapshot()->HasSelection(),
          "Prepared selection undo failed.");
    history.Clear();
    auto noSelection = OperationsService::PrepareClearSelection(
        service.CaptureSelection(preparationBudget));
    check(!service.CommitSelection(std::move(noSelection), 0).changed && history.Size() == 0,
          "Clearing an inactive selection unexpectedly recorded history.");
    auto staleSelection = OperationsService::PrepareSelectionByValue(
        service.CaptureSelection(preparationBudget, targetId), 0, 20, 0);
    grid.RenameLayer("Target", "Temporary");
    expectRejected([&] { service.CommitSelection(std::move(staleSelection), retainedBytes); });
    check(preparationBudget.Reserved() == 0, "Stale result retained preparation memory.");
    grid.RenameLayer("Temporary", "Target");
    {
        auto discarded = service.CaptureSelection(preparationBudget, targetId);
        check(preparationBudget.Reserved() == discarded.reservation.Bytes() &&
                  preparationBudget.Reserved() == service.SelectionPreparationBytes(targetId),
              "Captured input did not retain the preparation budget.");
    }
    check(preparationBudget.Reserved() == 0, "Discarded input retained preparation memory.");
    std::promise<void> workerStarted;
    std::promise<void> allowFinish;
    auto barrier = allowFinish.get_future();
    auto stoppedWorker = std::async(std::launch::async,
        [input = service.CaptureSelection(preparationBudget, targetId),
         &workerStarted, &barrier]() mutable {
            workerStarted.set_value();
            barrier.wait();
        });
    workerStarted.get_future().wait();
    check(preparationBudget.Reserved() == service.SelectionPreparationBytes(targetId),
          "Preparation memory was released while the worker still held its input.");
    allowFinish.set_value();
    stoppedWorker.get();
    check(preparationBudget.Reserved() == 0, "Stopped worker retained preparation memory.");

    std::vector<std::uint8_t> terrainValidity(count, 1);
    std::vector<float> terrainWeights(count, 1.0F);
    terrainValidity[0] = 0;
    terrainValidity[1] = 0;
    terrainWeights[0] = 0.0F;
    terrainWeights[1] = 0.5F;
    grid.SetLayerData(target, std::vector<float>(count, 10.0F), terrainValidity);
    grid.SetSelectionWeights(terrainWeights, true);
    UIManagerTestAccess::syncLayers(ui, grid, renderer);
    const auto terrainBytes = service.TerrainPreparationBytes(targetId);
    automation::MemoryBudget terrainBudget(terrainBytes);
    automation::MemoryBudget insufficientTerrain(terrainBytes - 1);
    expectRejected([&] { (void)service.CaptureTerrain(insufficientTerrain, targetId); });
    expectRejected([&] { (void)service.CaptureTerrain(terrainBudget, lowerId); });
    check(insufficientTerrain.Reserved() == 0 && terrainBudget.Reserved() == 0,
          "Rejected terrain capture retained memory.");

    check(service.ApplyFillFilter(filter, targetId).changed, "Baseline terrain fill failed.");
    const std::vector<float> filterExpected(target.GetValues().begin(), target.GetValues().end());
    const std::vector<std::uint8_t> filterValidity(target.GetValidity().begin(),
                                                   target.GetValidity().end());
    check(history.Undo(), "Baseline terrain fill undo failed.");
    history.Clear();
    auto fillFuture = std::async(std::launch::async,
        [input = service.CaptureTerrain(terrainBudget, targetId), filter]() mutable {
            return OperationsService::PrepareTerrainFill(std::move(input), filter);
        });
    auto terrainFill = fillFuture.get();
    check(terrainBudget.Reserved() == terrainBytes && terrainFill.changed &&
              terrainFill.after == filterExpected && terrainFill.afterValidity == filterValidity,
          "Prepared terrain filter differs from the native path.");
    const auto terrainHistory = OperationsService::TerrainHistoryBytes(terrainFill);
    check(service.CommitTerrain(std::move(terrainFill), terrainHistory).changed,
          "Prepared terrain filter did not report a change.");
    check(std::ranges::equal(target.GetValues(), filterExpected),
          "Committed terrain filter values differ.");
    check(std::ranges::equal(target.GetValidity(), filterValidity),
          "Committed terrain filter validity differs.");
    check(history.AutomationRetainedBytes() == terrainHistory,
          "Committed terrain filter history accounting differs.");
    check(terrainBudget.Reserved() == 0, "Committed terrain filter retained its reservation.");
    check(history.Undo() && target.GetValues()[0] == 10.0F &&
              std::ranges::equal(target.GetValidity(), terrainValidity),
          "Prepared terrain filter undo did not restore values and validity.");
    check(history.Redo() && std::ranges::equal(target.GetValues(), filterExpected) &&
              std::ranges::equal(target.GetValidity(), filterValidity),
          "Prepared terrain filter redo failed.");
    check(history.Undo(), "Could not restore terrain before brush test.");
    history.Clear();

    ScriptedBrushTool terrainBrush("Prepared test");
    terrainBrush.GetSettings().application = BrushApplication::Elevation;
    terrainBrush.SetScript("25");
    BrushSettings terrainSettings;
    check(service.FillElevation(terrainBrush, terrainSettings, 1.0, targetId).changed,
          "Baseline terrain brush failed.");
    const std::vector<float> brushExpected(target.GetValues().begin(), target.GetValues().end());
    const std::vector<std::uint8_t> brushValidity(target.GetValidity().begin(),
                                                  target.GetValidity().end());
    check(history.Undo(), "Baseline terrain brush undo failed.");
    history.Clear();
    auto brushFuture = std::async(std::launch::async,
        [input = service.CaptureTerrain(terrainBudget, targetId), &terrainBrush,
         terrainSettings]() mutable {
            return OperationsService::PrepareTerrainBrush(std::move(input), terrainBrush,
                                                           terrainSettings);
        });
    auto terrainBrushResult = brushFuture.get();
    check(terrainBrushResult.after == brushExpected &&
              terrainBrushResult.afterValidity == brushValidity,
          "Prepared scripted brush differs from the native path.");
    const auto brushBytes = OperationsService::TerrainHistoryBytes(terrainBrushResult);
    expectRejected([&] { service.CommitTerrain(std::move(terrainBrushResult), brushBytes - 1); });
    check(terrainBudget.Reserved() == 0, "Rejected terrain commit retained its reservation.");
    auto brushAgain = OperationsService::PrepareTerrainBrush(
        service.CaptureTerrain(terrainBudget, targetId), terrainBrush, terrainSettings);
    check(service.CommitTerrain(std::move(brushAgain), brushBytes).changed &&
              std::ranges::equal(target.GetValues(), brushExpected) &&
              std::ranges::equal(target.GetValidity(), brushValidity),
          "Prepared terrain brush did not commit.");
    check(history.Undo(), "Prepared terrain brush undo failed.");
    history.Clear();
    auto staleTerrain = OperationsService::PrepareTerrainFill(
        service.CaptureTerrain(terrainBudget, targetId), filter);
    grid.RenameLayer("Target", "Temporary");
    expectRejected([&] { service.CommitTerrain(std::move(staleTerrain), brushBytes); });
    check(terrainBudget.Reserved() == 0, "Stale terrain result retained its reservation.");
    grid.RenameLayer("Temporary", "Target");
    terrainBrush.SetScript("sqrt(-1)");
    expectRejected([&] {
        (void)OperationsService::PrepareTerrainBrush(
            service.CaptureTerrain(terrainBudget, targetId), terrainBrush, terrainSettings);
    });
    check(terrainBudget.Reserved() == 0, "Failed terrain preparation retained its reservation.");
    grid.SetSelectionWeights(std::vector<float>(count, 0.0F), true);
    auto emptyFill = OperationsService::PrepareTerrainFill(
        service.CaptureTerrain(terrainBudget, targetId), filter);
    check(!emptyFill.changed, "All-zero selection changed the prepared terrain.");
    check(!service.CommitTerrain(std::move(emptyFill), 0).changed,
          "No-op terrain fill reported a change.");
    check(history.Size() == 0 && terrainBudget.Reserved() == 0,
          "No-op terrain fill recorded history or retained its reservation.");
    grid.SetSelectionWeights(std::vector<float>(count, 0.0F), false);
    auto globalFill = OperationsService::PrepareTerrainFill(
        service.CaptureTerrain(terrainBudget, targetId), filter);
    check(globalFill.changed && globalFill.afterValidity[0] == 1 &&
              globalFill.afterValidity[1] == 1,
          "Global terrain fill did not create validity for NoData sites.");
    {
        auto discarded = std::move(globalFill);
    }
    check(terrainBudget.Reserved() == 0, "Discarded terrain result retained its reservation.");
    grid.SetLayerData(target, std::vector<float>(count, 10.0F),
                      std::vector<std::uint8_t>(count, 1));
    grid.SetSelectionWeights(std::vector<float>(count, 0.0F), false);
    UIManagerTestAccess::syncLayers(ui, grid, renderer);
    const auto initialHistory = history.Size();
    bool staleRejected = false;
    try {
        service.ApplyFillFilter(filter, targetId, [&](const auto& operation, auto snapshot,
                                                      auto values) {
            grid.RenameLayer("Target", "Renamed");
            return operation.Apply(*snapshot, values);
        });
    } catch (const std::exception&) {
        staleRejected = true;
    }
    check(staleRejected && history.Size() == initialHistory && target.GetValues()[0] == 10.0F,
          "A stale prepared result was committed.");
    grid.RenameLayer("Renamed", "Target");
    const auto selected = service.SelectByValue(0, 20, 0, {}, targetId);
    check(selected.changed && grid.GetSnapshot()->HasSelection(), "By-value selection failed.");
    const auto revision = grid.GetDocumentRevision();
    const auto repeated = service.SelectByValue(0, 20, 0, {}, targetId);
    check(!repeated.changed && grid.GetDocumentRevision() > revision,
          "Repeated selection did not distinguish state change from history.");
    check(service.ApplyFillFilter(filter, targetId).changed && target.GetValues()[0] == 100.0F &&
              lower.GetValues()[0] == 0.0F, "Explicit-target fill changed the wrong layer.");
    const auto afterFill = grid.GetDocumentRevision();
    check(history.Undo() && target.GetValues()[0] == 10.0F &&
              grid.GetDocumentRevision() > afterFill,
          "Fill undo failed or did not advance document revision.");
    const auto afterUndo = grid.GetDocumentRevision();
    check(history.Redo() && target.GetValues()[0] == 100.0F &&
              grid.GetDocumentRevision() > afterUndo, "Fill redo failed.");

    ScriptedBrushTool brush("Service test");
    brush.GetSettings().application = BrushApplication::Elevation;
    brush.SetScript("25");
    BrushSettings settings;
    check(service.FillElevation(brush, settings, 1.0, targetId).changed &&
              target.GetValues()[0] == 25.0F && lower.GetValues()[0] == 0.0F,
          "Explicit-target brush fill failed.");
    brush.SetScript("sqrt(-1)");
    expectRejected([&] { service.FillElevation(brush, settings, 1.0, targetId); });
    check(history.Undo() && target.GetValues()[0] == 100.0F,
          "Brush fill undo failed.");

    UIManagerTestAccess::setBackend(ui, ComputeBackendPreference::Gpu);
    filter.SetSettings({FillOperation::Replace, 50.0F});
    UIManagerTestAccess::applyFilter(ui, filter, grid, renderer);
    check(target.GetValues()[0] == 50.0F,
          "Background GPU Fill produced incorrect output.");

    grid.DeactivateActiveLayer();
    check(service.ClearSelection().changed && !grid.GetSnapshot()->HasSelection(),
          "Clearing selection without an active layer failed.");
    check(history.Undo() && grid.GetSnapshot()->HasSelection(),
          "Undo did not restore selection without an active layer.");
    check(service.SelectByValue(0, 100, 0).changed == false,
          "Unchanged no-active-layer selection reported a change.");

    GlobeRenderer uninitialized(std::filesystem::path(OSWALD_RESOURCE_DIR) / "shaders");
    OperationsService invalidRenderer(grid, uninitialized, history);
    const auto beforeFailure = grid.GetSnapshot();
    const auto beforeRevision = grid.GetDocumentRevision();
    const auto beforeHistory = history.Size();
    bool rejected = false;
    try { invalidRenderer.ClearSelection(); } catch (const std::exception&) { rejected = true; }
    check(rejected && grid.GetSnapshot() == beforeFailure &&
              grid.GetDocumentRevision() == beforeRevision && history.Size() == beforeHistory,
          "Renderer failure left a committed selection or history entry.");
    grid.SetActiveLayer("Target");
    const auto beforeTerrainFailure = grid.GetSnapshot();
    const auto beforeTerrainRevision = grid.GetDocumentRevision();
    filter.SetSettings({FillOperation::Replace, 75.0F});
    rejected = false;
    try { invalidRenderer.ApplyFillFilter(filter, targetId); }
    catch (const std::exception&) { rejected = true; }
    check(rejected && grid.GetSnapshot() == beforeTerrainFailure &&
              grid.GetDocumentRevision() == beforeTerrainRevision && history.Size() == beforeHistory,
          "Renderer failure left committed terrain or history.");
    const auto originalMesh = grid.GetSnapshot();
    grid.InstallSnapshot(std::make_shared<const SphericalGridSnapshot>(
        GridOptions{1000, 0.0, 44}));
    const auto staleSnapshot = grid.GetSnapshot();
    const auto staleRevision = grid.GetDocumentRevision();
    const auto staleCursor = history.UndoCount();
    rejected = false;
    try { history.Undo(); } catch (const std::exception&) { rejected = true; }
    check(rejected && grid.GetSnapshot() == staleSnapshot &&
              grid.GetDocumentRevision() == staleRevision && history.UndoCount() == staleCursor,
          "A history command from an obsolete mesh changed the document.");
    grid.InstallSnapshot(originalMesh);
    renderer.UploadGrid(*grid.GetSnapshot());
    UIManagerTestAccess::syncLayers(ui, grid, renderer);
    check(history.Undo(), "Undo did not resume after restoring the original mesh.");
}

} // namespace

int main(int argc, char** argv) {
    InitializeApplicationResourcesDirectory(std::filesystem::path(OSWALD_RESOURCE_DIR) / "assets");
    const bool dataValueOnly = argc == 2 && std::string_view(argv[1]) == "--data-value";
    const bool pythonEditorOnly = argc == 2 && std::string_view(argv[1]) == "--python-editor";
    const bool pathPickerOnly = argc == 2 && std::string_view(argv[1]) == "--path-picker";
    const bool macroSetupOnly = argc == 2 && std::string_view(argv[1]) == "--macro-setup";
    const bool memoryOnly = argc == 2 && std::string_view(argv[1]) == "--memory-status-bar";
    const bool densityOnly = argc == 2 && std::string_view(argv[1]) == "--planet-density";
    const bool stampOnly = argc == 2 && std::string_view(argv[1]) == "--raster-stamp";
    const bool brushScrollOnly = argc == 2 && std::string_view(argv[1]) == "--brush-scroll";
    const bool editBufferDragOnly = argc == 2 && std::string_view(argv[1]) == "--edit-buffer-drag";
    const bool affineOnly = argc == 2 && std::string_view(argv[1]) == "--affine-transforms";
    const bool noDataOnly = argc == 2 && std::string_view(argv[1]) == "--no-data-editing";
    const bool operationsOnly = argc == 2 && std::string_view(argv[1]) == "--operations-service";
    const bool automationGateOnly = argc == 2 && std::string_view(argv[1]) == "--automation-gate";
    const bool backgroundFiltersOnly = argc == 2 && std::string_view(argv[1]) == "--background-filters";
    const bool valueMappingOnly = argc == 2 && std::string_view(argv[1]) == "--value-mapping";
    const bool backgroundBrushesOnly = argc == 2 && std::string_view(argv[1]) == "--background-brushes";
    const bool backgroundSelectionOnly = argc == 2 && std::string_view(argv[1]) == "--background-selection";
    const bool backgroundStampsOnly = argc == 2 && std::string_view(argv[1]) == "--background-stamps";
    const bool backgroundPasteOnly = argc == 2 && std::string_view(argv[1]) == "--background-paste";
    const bool backgroundGpuOnly = argc == 2 && std::string_view(argv[1]) == "--background-gpu";
    const bool rasterDialogGl = argc == 2 &&
        (std::string_view(argv[1]) == "--raster-dialog-gl" ||
         std::string_view(argv[1]) == "--raster-dialog-gl-gpu");
    const bool colorMapStopsOnly = argc == 2 && std::string_view(argv[1]) == "--colourmap-stops";
    const bool gpuDialogsOnly = argc == 2 &&
        (std::string_view(argv[1]) == "--gpu-dialogs" ||
         std::string_view(argv[1]) == "--raster-dialog-gl-gpu");
    const bool layerExportOnly = argc == 2 && std::string_view(argv[1]) == "--layer-export";
    const bool layerBordersOnly = argc == 2 && std::string_view(argv[1]) == "--layer-borders";
    const bool layerNamesOnly = argc == 2 && std::string_view(argv[1]) == "--layer-names";
    const bool layerControlsOnly = argc == 2 && std::string_view(argv[1]) == "--layer-controls";
    const bool graticuleLabelsOnly = argc == 2 && std::string_view(argv[1]) == "--graticule-labels";
    const bool graticuleSettingsOnly = argc == 2 && std::string_view(argv[1]) == "--graticule-label-settings";
    const char* suite = backgroundPasteOnly ? "Background paste" : backgroundStampsOnly ? "Background stamps" :
                        backgroundSelectionOnly ? "Background selection" : gpuDialogsOnly ? "GPU dialogs" :
                        backgroundGpuOnly ? "Background GPU" : backgroundBrushesOnly ? "Background brushes" :
                        automationGateOnly ? "Automation UI gate" : memoryOnly ? "Memory status bar" :
                        densityOnly ? "Planet density" : stampOnly ? "Raster stamp" :
                        brushScrollOnly ? "Brush scroll" :
                        editBufferDragOnly ? "Edit-buffer drag" :
                        affineOnly ? "Affine transform" :
                        noDataOnly ? "No-data editing" : operationsOnly ? "Operations service" :
                        layerExportOnly ? "Layer export" :
                        layerBordersOnly ? "Layer borders" :
                        layerNamesOnly ? "Layer names" :
                        layerControlsOnly ? "Layer controls" :
                        graticuleLabelsOnly ? "Graticule labels" :
                        graticuleSettingsOnly ? "Graticule label settings" : "Raster file dialog";
    try {
        if (graticuleSettingsOnly) {
            testGraticuleLabelSettings();
        } else if (graticuleLabelsOnly) {
            testGraticuleLabelLayering();
        } else if (colorMapStopsOnly) {
            testColorMapStopCapacity();
        } else if (valueMappingOnly) {
            testValueMappingDialog();
        } else if (dataValueOnly) {
            testAutomationDataValue();
        } else if (pythonEditorOnly) {
            testPythonEditor();
        } else if (pathPickerOnly) {
            testPathPicker();
        } else if (macroSetupOnly) {
            testMacroSetup();
        } else if (backgroundPasteOnly) {
            testBackgroundPaste();
        } else if (backgroundStampsOnly) {
            testBackgroundStamps();
        } else if (backgroundSelectionOnly) {
            testBackgroundSelection();
        } else if (backgroundGpuOnly) {
            testBackgroundGpu();
        } else if (backgroundBrushesOnly) {
            testBackgroundBrushes();
        } else if (backgroundFiltersOnly) {
            testBackgroundFilters();
        } else if (automationGateOnly) {
            testAutomationUiGate();
        } else if (operationsOnly) {
            testOperationsService();
        } else if (layerControlsOnly) {
            testLayerDisplayControls();
        } else if (layerNamesOnly) {
            testLayerNames();
        } else if (layerBordersOnly) {
            testLayerCardBorders();
        } else if (noDataOnly) {
            testNoDataEditing();
        } else if (memoryOnly) {
            testMemoryStatusBar();
            testMemoryStatusBarWithDriver();
        } else {
            testDialog(densityOnly, stampOnly, brushScrollOnly, editBufferDragOnly, affineOnly,
                       layerExportOnly, gpuDialogsOnly, rasterDialogGl);
        }
        std::cout << suite << " tests passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << suite << " test failed: " << error.what() << '\n';
        return 1;
    }
}
