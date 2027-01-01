#pragma once

#include "ComputeContext.hpp"
#include "GlobeRenderer.hpp"
#include "ElevationRaster.hpp"
#include "RasterFileBrowser.hpp"
#include "BrushTool.hpp"
#include "StampRaster.hpp"
#include "EditBuffer.hpp"
#include "ScriptedBrushTool.hpp"
#include "BrushScriptFile.hpp"
#include "Filter.hpp"
#include "SelectionTool.hpp"
#include "UndoStack.hpp"
#include "PlanetDialog.hpp"
#include "CameraController.hpp"
#include "OperationsService.hpp"
#include <ImGradientHDR.h>

#include <filesystem>
#include <array>
#include <atomic>
#include <cstdint>
#include <condition_variable>
#include <deque>
#include <future>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <variant>
#include <vector>

class SphericalGrid;
class TextEditor;
namespace automation {
class Host;
class ManagedRunner;
}

class RasterImportCommand;
struct ValueMappingEditor;
struct GLFWwindow;

class UIManager {
public:
    enum class StartupChoice { Waiting, NewProject, NewProjectFromMap, OpenProject, CloseOswald };

    explicit UIManager(const GridOptions& options,
                       std::filesystem::path colorMapDirectory = {},
                       bool showSplash = false);
    ~UIManager();
    UIManager(const UIManager&) = delete;
    UIManager& operator=(const UIManager&) = delete;

    // Grids with more points than this are generated on a worker thread with a progress dialog.
    static constexpr std::size_t backgroundGenerationThreshold = 25'000;

    bool Render(SphericalGrid& grid, GlobeRenderer& renderer,
                const glm::mat4& modelMatrix = glm::mat4(1.0F), float zoom = 1.0F);
    StartupChoice RenderStartup();
    const GridOptions& GetStartupGridOptions() const { return startupGridOptions_; }
    void StartStartupAction(StartupChoice choice, SphericalGrid& grid, GlobeRenderer& renderer);
    // The host acquires this gate before capturing operation inputs and releases
    // it only after preparation has stopped and commit/discard has completed.
    // Both calls must run on the UI thread, between frames.
    bool TryBeginAutomationEdit();
    void EndAutomationEdit();
    bool IsAutomationEditActive() const { return automationEditActive_; }
    void SetAutomationHost(automation::Host* host) { automationHost_ = host; }
    bool IsManagedMacroActive() const;
    bool CloseMacroEditor();
    const UndoStack& GetUndoStack() const { return undoStack_; }
    OperationsService CreateOperationsService(SphericalGrid& grid, GlobeRenderer& renderer) {
        return OperationsService(grid, renderer, undoStack_);
    }
    bool IsBrushActive() const {
        return !automationEditActive_ && !valueMappingOpen_ && !filterFuture_.valid() && !gpuFuture_.valid() && (pasteActive_ || transformMode_ != TransformMode::None ||
               stampActive_ || brushTools_.IsActive() ||
               selectionMode_ != SelectionMode::None);
    }
    bool HandleBrushScroll(double yOffset, bool shiftDown, bool ctrlDown, bool captureMouse,
                           bool altDown = false);
    bool HandleBrushParameterScroll(double offset, bool captureMouse);
    bool HandleStampScroll(double yOffset, bool altDown, bool captureMouse);
    void SetCameraController(CameraController* camera) { camera_ = camera; }
    CameraController* GetCameraController() const { return camera_; }
    ComputeBackendPreference GetComputeBackendPreference() const {
        return computeBackendPreference_;
    }
    // Folder supplying Brushes menu entries and the Custom brush's script library.
    void SetBrushScriptDirectory(std::filesystem::path directory);

private:
    friend class RasterImportCommand;
    friend class BrushStrokeCommand;
    friend class CursorLatencyProfileAccess;
    friend class UIManagerTestAccess;

    enum class SplashAction { None, Planet, OpenProject, OpenRaster };
    void RenderSplashPanel();
    void RenderSplashBackground();
    void RenderAboutPanel();
    void ResetSplash();
    void CompleteSplashAction();
    bool splashOpen_ = true;
    bool splashOptionsVisible_ = true;
    StartupChoice startupChoice_ = StartupChoice::Waiting;
    StartupChoice selectedStartupChoice_ = StartupChoice::NewProject;
    GridOptions startupGridOptions_;
    std::optional<PlanetApplyRequest> startupPlanetRequest_;
    bool startupSettingsStarted_ = false;
    std::string aboutText_;
    bool startupAboutOpen_ = false;
    bool applicationAboutOpen_ = false;
    SplashAction splashAction_ = SplashAction::None;
    bool splashActionPending_ = false;
    GLuint splashTexture_ = 0;
    int splashTextureWidth_ = 0;
    int splashTextureHeight_ = 0;

    struct Stroke {
        std::vector<float> original;
        std::vector<float> working;
        std::vector<float> scratch;
        std::vector<std::uint8_t> originalValidity;
        std::vector<std::uint8_t> workingValidity;
        bool changed = false;
    };

    void StartStamp(SphericalGrid& grid, glm::dvec3 centre);
    void PollStamp(SphericalGrid& grid, GlobeRenderer& renderer);
    void ReportStampError(std::string error);
    std::future<Stroke> stampFuture_;
    std::string stampDocument_, stampTarget_;
    std::uint64_t stampRevision_ = 0, stampMeshRevision_ = 0;
    bool stampDiscard_ = false, stampAwaitRelease_ = false;

    enum class ClipboardOperation { Copy, Cut, Clear, Transform };
    using EditCompletion = std::function<void(SphericalGrid&, GlobeRenderer&)>;
    void StartEditJob(SphericalGrid& grid, std::string name,
                      std::function<EditCompletion()> prepare);
    void PollEditJob(SphericalGrid& grid, GlobeRenderer& renderer);
    void StartClipboard(SphericalGrid& grid, ClipboardOperation operation);
    void StartPasteCommit(SphericalGrid& grid, glm::dvec3 centre);
    void ReportEditError(std::string error);
    std::future<EditCompletion> editFuture_;
    std::string editDocument_, editTarget_, editJobName_;
    std::uint64_t editRevision_ = 0, editMeshRevision_ = 0;
    bool editDiscard_ = false;

    struct BrushDab {
        std::unique_ptr<BrushTool> tool;
        BrushSettings settings;
        glm::dvec3 center;
        double elapsed = 0;
    };
    struct BrushWork {
        std::mutex mutex;
        std::condition_variable ready;
        std::deque<BrushDab> dabs;
        std::optional<Stroke> initial;
        std::unordered_map<std::size_t, float> preview;
        std::optional<std::string> error;
        double applyMilliseconds = 0;
        std::size_t changedCount = 0;
        bool finish = false, discard = false;
    };
    static constexpr std::size_t maxPendingBrushDabs = 64;
    void StartBrushStroke(SphericalGrid& grid);
    void QueueBrushDab(const BrushTool& tool, BrushSettings settings,
                       glm::dvec3 center, double elapsed);
    void FinishBrushStroke(bool discard = false);
    void PollBrushStroke(SphericalGrid& grid, GlobeRenderer& renderer);
    std::shared_ptr<BrushWork> brushWork_;
    std::future<Stroke> brushFuture_;
    std::string brushDocument_, brushTarget_;
    std::uint64_t brushRevision_ = 0, brushMeshRevision_ = 0;
    bool brushFinishing_ = false, brushDiscard_ = false, brushAwaitRelease_ = false;
    std::string brushBacklogError_;

    enum class SelectionMode { None, Radius, Polygon };
    enum class TransformMode { None, Move, Rotate, Scale };

    struct SelectionStroke {
        std::vector<float> before;
        std::vector<float> working;
        bool wasActive = false;
        bool changed = false;
    };

    struct SelectionDab {
        glm::dvec3 center;
        SelectionSettings settings;
    };
    struct SelectionWork {
        std::mutex mutex;
        std::condition_variable ready;
        std::deque<SelectionDab> dabs;
        std::optional<std::vector<float>> initial;
        std::unordered_map<std::size_t, float> preview;
        double milliseconds = 0;
        std::size_t changedCount = 0;
        bool finish = false, discard = false;
    };
    static constexpr std::size_t maxPendingSelectionDabs = 64;
    void StartSelectionStroke(SphericalGrid& grid, bool additive,
                              std::vector<glm::dvec3> polygon = {});
    void QueueSelectionDab(glm::dvec3 center, SelectionSettings settings);
    void FinishSelectionStroke(bool discard = false);
    void PollSelectionStroke(SphericalGrid& grid, GlobeRenderer& renderer);
    std::shared_ptr<SelectionWork> selectionWork_;
    std::future<SelectionStroke> selectionFuture_;
    std::string selectionDocument_, selectionTarget_, selectionError_;
    std::uint64_t selectionRevision_ = 0, selectionMeshRevision_ = 0;
    bool selectionFinishing_ = false, selectionDiscard_ = false, selectionAwaitRelease_ = false;
    bool selectionActiveAfter_ = true;

    struct HistogramCacheEntry {
        std::uint64_t revision = std::numeric_limits<std::uint64_t>::max();
        bool gpu = false;
        std::array<float, 32> bins{};
    };

    enum class GridTransfer { ReloadRaster, PreserveLayers };
    using GeneratedGrid = std::variant<std::shared_ptr<const SphericalGridSnapshot>,
                                       SphericalGrid::ResampledGrid>;
    using GridFuture = std::future<GeneratedGrid>;

    void StartGridGeneration(SphericalGrid& grid, GlobeRenderer& renderer, GridTransfer transfer);
    void StartGridOptimisation(std::shared_ptr<const SphericalGridSnapshot> snapshot,
                               float spacingRatio, std::vector<std::uint8_t> validity);
    void PollGridGeneration(SphericalGrid& grid, GlobeRenderer& renderer);
    void InstallGeneratedGrid(SphericalGrid& grid, GlobeRenderer& renderer,
                              GeneratedGrid generated);
    void SyncLayerStack(SphericalGrid& grid, GlobeRenderer& renderer);
    void RenderGridProgressDialog();
    void NavigateRasterDirectory(const std::filesystem::path& directory);
    void RenderBrushPanel(SphericalGrid& grid, GlobeRenderer& renderer);
    void RenderStampPanel(const SphericalGrid& grid);
    void ProcessStampInput(SphericalGrid& grid, GlobeRenderer& renderer,
                           const glm::mat4& modelMatrix, float zoom);
    void ProcessPasteInput(SphericalGrid& grid, GlobeRenderer& renderer,
                           const glm::mat4& modelMatrix, float zoom);
    void RenderEditActions(SphericalGrid& grid, GlobeRenderer& renderer, bool projectBusy);
    void BeginSelectionTransform(SphericalGrid& grid, bool copy);
    bool BeginSelectionDrag(SphericalGrid& grid, const glm::mat4& modelMatrix, float zoom);
    void SetTransformCursor() const;
    void LoadStampImage(bool mask, const std::filesystem::path& path, bool fromBrowser = false);
    void UpdateStampTexture();
    void UpdateEditBufferTexture();
    void BeginPaste();
    void EndPaste(bool restorePreviousTools, bool keepCapturedBuffer = false);
    void FillSelection(SphericalGrid& grid, GlobeRenderer& renderer);
    void RenderScriptEditor(ScriptedBrushTool& tool);
    void RenderScriptParameters(ScriptedBrushTool& tool, bool custom);
    double BrushControlDelta(unsigned int id, bool discrete = false, bool spin = false);
    bool BrushCombo(const char* label, int& value, const char* const* names, int count);
    void RenderScriptLibrary();
    void LoadScriptIntoEditor(const BrushScriptFile& file);
    BrushScriptFile CurrentScriptFile() const;
    void SaveScriptToLibrary(const std::filesystem::path& path);
    void RescanScriptLibrary();
    void RenderSelectionPanel();
    void RenderValueSelectionDialog(SphericalGrid& grid, GlobeRenderer& renderer);
    void RenderNamedExtents(SphericalGrid& grid, GlobeRenderer& renderer);
    void RenderFillFilterDialog(SphericalGrid& grid, GlobeRenderer& renderer);
    void RenderValueMappingDialog(SphericalGrid& grid, GlobeRenderer& renderer);
    void RenderInciseFlowDialog(SphericalGrid& grid, GlobeRenderer& renderer);
    void RenderPrecipitonDialog(SphericalGrid& grid, GlobeRenderer& renderer);
    void RenderThermalWeatheringDialog(SphericalGrid& grid, GlobeRenderer& renderer);
    void RenderGlacialErosionDialog(SphericalGrid& grid, GlobeRenderer& renderer);
    void RenderCratonicGroovingDialog(SphericalGrid& grid, GlobeRenderer& renderer);
    void RenderCratonicScourDialog(SphericalGrid& grid, GlobeRenderer& renderer);
    void RenderAbsoluteMagnitudeNoiseDialog(SphericalGrid& grid, GlobeRenderer& renderer);
    void RenderOptimiseGridDialog(SphericalGrid& grid, GlobeRenderer& renderer);
    void ApplyTerrainFilter(const Filter& filter, SphericalGrid& grid, GlobeRenderer& renderer);
    void StartFilter(const Filter& filter, SphericalGrid& grid, bool preview);
    void PollFilter(SphericalGrid& grid, GlobeRenderer& renderer);
    void RenderFilterProgress();
    using GpuCompletion = std::function<void(SphericalGrid&, GlobeRenderer&)>;
    enum class GpuErrorTarget { Project, ValueSelection, Raster };
    void StartGpuOperation(SphericalGrid& grid, std::string name,
                           std::function<GpuCompletion(ComputeContext&)> prepare,
                           GpuErrorTarget errorTarget = GpuErrorTarget::Project,
                           bool writesFile = false);
    void PollGpuOperation(SphericalGrid& grid, GlobeRenderer& renderer);
    void RenderGpuProgress();
    void StartGpuSelection(SphericalGrid& grid, SelectionComputeOperation operation,
                           std::vector<glm::dvec3> polygon = {});
    void StartCpuRasterImport(SphericalGrid& grid, const std::filesystem::path& path);
    void StartGpuRasterImport(SphericalGrid& grid, const std::filesystem::path& path);
    void StartGpuExport(SphericalGrid& grid, const std::filesystem::path& path);
    std::future<GpuCompletion> gpuFuture_;
    GLFWwindow* gpuWindow_ = nullptr;
    std::string gpuName_, gpuDocument_, gpuTarget_;
    std::uint64_t gpuRevision_ = 0, gpuMeshRevision_ = 0;
    GpuErrorTarget gpuErrorTarget_ = GpuErrorTarget::Project;
    bool gpuDiscard_ = false, gpuWritesFile_ = false;
    bool reopenRasterError_ = false;
    struct FilterResult {
        std::vector<float> before, after;
        std::vector<std::uint8_t> beforeValidity, afterValidity;
        std::shared_ptr<const SphericalGridSnapshot> snapshot;
        bool changed = false;
    };
    std::future<FilterResult> filterFuture_;
    GLFWwindow* filterWindow_ = nullptr;
    std::string filterName_, filterDocument_, filterTarget_;
    std::uint64_t filterRevision_ = 0, filterMeshRevision_ = 0;
    bool filterPreview_ = false, filterDiscard_ = false;
    bool filterHasProgress_ = false;
    double filterStartedAt_ = 0.0;
    std::atomic<float> filterProgress_{0.0F};
    void RenderLayerPanel(SphericalGrid& grid, GlobeRenderer& renderer);
    void RenderLayerDisplayControls(ElevationLayer& layer, SphericalGrid& grid,
                                    GlobeRenderer& renderer, float width);
    void OpenLayerProperties(ElevationLayer& layer);
    void RenameLayer(SphericalGrid& grid, ElevationLayer& layer, const std::string& name);
    void ApplyActiveLayerColorMaps(SphericalGrid& grid, GlobeRenderer& renderer);
    const ColorMap& GetColorMap(const std::string& name);
    bool SaveColorMapEditor(SphericalGrid& grid, GlobeRenderer& renderer);
    bool CancelColorMapEditor(SphericalGrid& grid, GlobeRenderer& renderer);
    void OpenColorMapEditor(const std::string& name = "");
    void LoadColorMapEditor(const std::string& name);
    bool RefreshColorMapEditorPreview(SphericalGrid& grid, GlobeRenderer& renderer);
    void RenderColorMapEditor(SphericalGrid& grid, GlobeRenderer& renderer);
    void RenderGraticuleLabelSettings();
    void ProcessBrushInput(SphericalGrid& grid, GlobeRenderer& renderer,
                           const glm::mat4& modelMatrix, float zoom);
    void RenderHoverReadout(const SphericalGrid& grid, const glm::mat4& modelMatrix, float zoom);
    void ProcessSelectionInput(SphericalGrid& grid, GlobeRenderer& renderer,
                               const glm::mat4& modelMatrix, float zoom);
    void SetSelectionMode(SelectionMode mode);
    void FinishPolygonSelection(SphericalGrid& grid, GlobeRenderer& renderer);
    enum class ProjectAction { Open, Save, Export, ExportImage, ExportLayer, ImportScript, ExportScript };
    void BeginProjectDialog(ProjectAction action);
    void RenderProjectDialogs(SphericalGrid& grid, GlobeRenderer& renderer);
    void PerformProjectAction(SphericalGrid& grid, GlobeRenderer& renderer,
                              const std::filesystem::path& path);
    void SaveProject(SphericalGrid& grid);

    void RenderMacroDialog();
    void OpenMacroEditor();
    void RunMacroEditor();
    void RenderMacroEditor();
    bool SaveMacroEditor(bool force = false, bool replace = false);
    bool LoadMacroEditorFile(const std::filesystem::path& path);
    void PollManagedMacro();
    void RenderAutomationDataValue();
    void StartManagedMacro();
    void LaunchManagedMacro();
    void StartMacroSetup(bool install);
    void StartEnvironmentAction(const std::string& action);
    void RenderPythonEnvironmentSettings();
    void SavePythonEnvironment();
    void StopManagedMacro();
    bool RenderPathInput(const char* label, std::string& value, bool directory,
                         bool allowNewDirectory = false, int flags = 0,
                         const char* extensionFilter = nullptr,
                         float trailingItemWidth = 0.0F);

    std::filesystem::path projectPath_;
    struct PathPickerLease {
        bool active = true;
        bool pickerOpen = false;
        std::uint32_t popupId = 0;
    };
    struct PathPickerState {
        bool active = false;
        bool pickerOpen = false;
        bool openPicker = false;
        std::uint32_t popupId = 0;
        std::shared_ptr<PathPickerLease> lease;
        std::string key;
        std::filesystem::path folder;
        std::string newDirectory;
        std::string error;
    };
    std::unordered_map<std::uint32_t, PathPickerState> pathPickers_;
    RasterFileBrowser projectBrowser_;
    ProjectAction projectAction_ = ProjectAction::Open;
    bool projectDialogOpen_ = false;
    bool projectPickerOpen_ = false;
    PlanetDialog planetDialog_;
    std::string projectFileName_;
    std::string projectDirectory_;
    std::string projectError_;
    bool projectErrorOpen_ = false;
    int exportFormat_ = 0;
    int exportTiffSampleType_ = 2;
    bool exportSelectionHighlight_ = false;
    bool exportLayerColor_ = false;
    int exportLayerBitDepth_ = 0;
    int exportWidth_ = 2048;
    std::filesystem::path overwritePath_;

    GridOptions options_;
    GridOptions previousOptions_;
    GridFuture gridFuture_;
    std::unique_ptr<GridGenerationControl> gridControl_;
    bool gridProgressOpen_ = false;
    bool gridReloadRaster_ = false;
    // Set while gridFuture_ is an optimisation of this snapshot rather than a generated grid.
    std::shared_ptr<const SphericalGridSnapshot> optimiseBefore_;
    bool gridCancelRequested_ = false;
    UndoStack undoStack_;
    const std::thread::id uiThread_ = std::this_thread::get_id();
    bool automationEditActive_ = false;
    bool macroDialogOpen_ = false;
    bool macroActive_ = false;
    std::string macroInterpreterPath_;
    std::string macroScriptPath_;
    std::string macroError_;
    std::string macroOutput_;
    std::string macroCurrentOperation_;
    std::string macroExitSummary_;
    std::unique_ptr<TextEditor> macroEditor_;
    bool macroEditorOpen_ = false;
    bool macroEditorPathDialog_ = false;
    bool macroEditorSaveAs_ = false;
    bool macroEditorCloseAfterSave_ = false;
    bool macroEditorRunAfterSave_ = false;
    bool macroEditorOpenAfterSave_ = false;
    std::string macroEditorDialogPath_;
    std::string macroEditorPath_;
    std::string macroEditorSavedText_;
    std::string macroEditorDiskText_;
    std::string macroEditorDiskPath_;
    std::string macroEditorError_;
    bool macroEditorCrLf_ = false;
    enum class MacroProcess { Macro, Check, Install, Discover, Create, Package, SaveEnvironment };
    MacroProcess macroProcess_ = MacroProcess::Macro;
    bool macroInstallOffered_ = false;
    bool macroRunAfterCheck_ = false;
    std::string macroInstallCommand_;
    std::vector<std::string> pythonEnvironments_;
    std::vector<std::string> pythonCreators_;
    std::string pythonCreatorPath_;
    std::string pythonNewEnvironmentPath_;
    std::string pythonPackage_;
    std::string pythonSettingsError_;
    bool pythonDiscoveryAttempted_ = false;
    automation::Host* automationHost_ = nullptr;
    std::optional<std::uint64_t> dataValuePromptToken_;
    int dataValuePromptValue_ = 0;
    std::int64_t inputIntegerValue_ = 0;
    double inputFloatValue_ = 0;
    std::vector<std::uint8_t> inputSelected_;
    std::string inputError_;
    bool inputComboOpen_ = false;
    std::unique_ptr<automation::ManagedRunner> managedRunner_;
    BrushToolManager brushTools_;
    unsigned int selectedBrushControl_ = 0;
    bool selectedBrushControlIsSpin_ = false;
    double brushControlScroll_ = 0.0;
    double brushControlRemainder_ = 0.0;
    bool selectedBrushControlSeen_ = false;
    FilterManager filters_;
    std::optional<Stroke> stroke_;
    SelectionMode selectionMode_ = SelectionMode::None;
    SelectionSettings selectionSettings_;
    std::optional<SelectionStroke> selectionStroke_;
    std::vector<glm::dvec3> polygonPoints_;
    bool polygonAdditive_ = false;
    bool valueSelectionOpen_ = false;
    bool saveExtentOpen_ = false;
    bool manageExtentsOpen_ = false;
    bool deleteExtentOpen_ = false;
    std::optional<std::size_t> deleteExtentIndex_;
    std::size_t selectedExtentIndex_ = 0;
    std::string saveExtentName_;
    std::string extentNameBuffer_;
    std::string extentError_;
    double selectionLowerBound_ = -32767.0;
    double selectionUpperBound_ = 32767.0;
    float selectionFeatherPercent_ = 50.0F;
    std::string valueSelectionError_;
    bool fillFilterOpen_ = false;
    FillFilterSettings pendingFillSettings_;
    std::string fillFilterError_;
    bool valueMappingOpen_ = false;
    std::unique_ptr<ValueMappingEditor> valueMappingEditor_;
    std::string valueMappingError_;
    std::string fillBasinsError_;
    bool fillBasinsErrorOpen_ = false;
    bool inciseFlowOpen_ = false;
    InciseFlowSettings pendingInciseFlowSettings_;
    std::string inciseFlowError_;
    bool precipitonOpen_ = false;
    PrecipitonSettings pendingPrecipitonSettings_;
    std::string precipitonError_;
    bool thermalWeatheringOpen_ = false;
    ThermalWeatheringSettings pendingThermalWeatheringSettings_;
    std::string thermalWeatheringError_;
    bool glacialErosionOpen_ = false;
    GlacialErosionSettings pendingGlacialErosionSettings_;
    std::string glacialErosionError_;
    std::optional<std::vector<float>> glacialPreviewBefore_;
    std::optional<std::vector<float>> glacialPreviewAfter_;
    std::shared_ptr<const SphericalGridSnapshot> glacialPreviewSnapshot_;
    bool cratonicGroovingOpen_ = false;
    CratonicGroovingSettings pendingCratonicGroovingSettings_;
    std::string cratonicGroovingError_;
    bool cratonicScourOpen_ = false;
    CratonicScourSettings pendingCratonicScourSettings_;
    std::string cratonicScourError_;
    bool absoluteMagnitudeNoiseOpen_ = false;
    float pendingNoiseAmplitudeFeet_ = 100.0F;
    std::string absoluteMagnitudeNoiseError_;
    std::string simplexSeedError_;
    std::optional<std::string> scriptDraft_;
    std::vector<ScriptParameter> scriptParameters_;
    std::vector<ScriptParameterValue> scriptParameterValues_;
    bool scriptParametersInstalled_ = true;
    BrushApplication scriptApplication_ = BrushApplication::Noise;
    bool scriptContinuous_ = false;
    std::string scriptParameterError_;
    std::vector<std::string> scriptErrors_;
    std::string brushError_;
    ScriptedBrushTool* scriptedTool_ = nullptr;
    std::filesystem::path brushScriptDirectory_;
    std::filesystem::path scriptBrowserDirectory_;
    BrushScriptLibrary scriptLibrary_;
    std::vector<std::string> brushLibraryErrors_;
    int selectedLibraryScript_ = -1;
    std::string scriptName_;
    std::string scriptDescription_;
    std::string scriptLibraryMessage_;
    bool scriptLibraryMessageIsError_ = false;
    std::filesystem::path scriptOverwritePath_;
    bool settingsOpen_ = false;
    bool settingsSelectPythonTab_ = false;
    double pendingRaiseLowerRate_ = BrushSettings{}.raiseLowerRate;
    int pythonColorScheme_ = 0;
    int pendingPythonColorScheme_ = 0;
    int pythonFontIndex_ = 0;
    int pendingPythonFontIndex_ = 0;
    int pythonFontSize_ = 14;
    int pendingPythonFontSize_ = 14;
    ComputeBackendPreference computeBackendPreference_ = ComputeBackendPreference::Auto;
    ComputeBackendPreference pendingComputeBackend_ = ComputeBackendPreference::Auto;
    std::unordered_map<const ElevationLayer*, HistogramCacheEntry> histogramCache_;
    CameraController* camera_ = nullptr;
    bool distanceMeasureEnabled_ = false;
    bool distanceMeasurePreviousBrushActive_ = false;
    std::optional<glm::dvec3> distanceMeasureAnchor_;
    std::vector<std::pair<glm::dvec3, glm::dvec3>> distanceMeasureSegments_;
    bool hoverReadoutEnabled_ = true;
    bool viewportWireframe_ = false;
    bool viewportGraticule_ = true;
    bool viewportNearestVertexColors_ = false;
    bool densityMapEnabled_ = false;
    float densityMapOpacity_ = 0.35F;
    std::string densityColorMapName_ = "density.map";
    bool densityColorMapConfigured_ = false;
    bool rasterOpen_ = false;
    bool rasterPickerOpen_ = false;
    bool rasterPickerRequested_ = false;
    enum class RasterDialogTarget { Global, Stamp, StampMask };
    RasterDialogTarget rasterDialogTarget_ = RasterDialogTarget::Global;
    bool stampActive_ = false;
    std::shared_ptr<const EditBuffer> editBuffer_;
    bool pasteActive_ = false;
    bool pasteDragActive_ = false;
    bool pastePointerDown_ = false;
    bool pasteClearsSource_ = false;
    bool pasteBufferReplaced_ = false;
    TransformMode transformMode_ = TransformMode::None;
    bool pasteAdvanced_ = false;
    bool pasteFlipTouched_ = false;
    bool pasteFlipLongitude_ = false;
    bool pasteFlipLatitude_ = false;
    double pasteScale_ = 1.0;
    double pasteRotation_ = 0.0;
    glm::dvec3 pasteCentre_{0.0, -1.0, 0.0};
    glm::dvec3 pasteDragAnchor_{0.0, -1.0, 0.0};
    glm::vec2 pasteLastPointer_{0.0F};
    std::shared_ptr<const SphericalGridSnapshot> pasteSourceSnapshot_;
    const ElevationLayer* pasteSourceLayer_ = nullptr;
    bool pastePreviousStampActive_ = false;
    bool pastePreviousBrushActive_ = false;
    SelectionMode pastePreviousSelectionMode_ = SelectionMode::None;
    std::shared_ptr<const std::vector<float>> pasteSourceWeights_;
    std::shared_ptr<const EditBuffer> pastePreviousBuffer_;
    GLuint editBufferTexture_ = 0;
    bool editBufferTextureDirty_ = true;
    struct EditTexture {
        std::shared_ptr<const EditBuffer> buffer;
        std::vector<unsigned char> pixels;
    };
    std::future<EditTexture> editTextureFuture_;
    std::string editBufferError_;
    StampSettings stampSettings_;
    enum class StampScaleUnit { Kilometres, Miles, Degrees };
    StampScaleUnit stampUnit_ = StampScaleUnit::Kilometres;
    double stampScale_ = 1.0;
    std::string stampPath_;
    std::string stampMaskPath_;
    std::shared_ptr<const StampRaster> stampImage_;
    std::shared_ptr<const StampRaster> stampMask_;
    struct StampLoad {
        std::shared_ptr<const StampRaster> image;
        std::filesystem::path path;
        bool mask;
    };
    struct StampTexture {
        int width, height;
        std::vector<unsigned char> pixels;
    };
    void PollStampLoad();
    std::future<StampLoad> stampLoadFuture_;
    bool stampLoadingMask_ = false;
    bool stampLoadFromBrowser_ = false;
    std::filesystem::path stampLoadingPath_;
    std::future<StampTexture> stampTextureFuture_;
    std::string stampError_;
    GLuint stampTexture_ = 0;
    bool stampTextureDirty_ = true;
    RasterFileBrowser rasterBrowser_;
    std::filesystem::path selectedRasterPath_;
    bool selectedRasterIsDirectory_ = false;
    std::shared_ptr<const ElevationRaster> raster_;
    std::filesystem::path loadedRasterPath_;
    std::filesystem::path colorMapDirectory_;
    std::unordered_map<std::string, ColorMap> colorMapCache_;
    std::string colorMapName_ = "default.map";
    std::string selectionColorMapName_ = "grayscale.map";
    std::string legendError_;
    bool legendErrorOpen_ = false;
    bool colorMapEditorOpen_ = false;
    bool colorMapEditorDirty_ = false;
    std::string colorMapEditorStatus_;
    std::string colorMapEditorName_;
    std::string colorMapEditorOriginalName_;
    std::array<char, 128> colorMapEditorNameBuffer_{};
    ImGradientHDRState colorMapGradientState_;
    ImGradientHDRTemporaryState colorMapGradientTemporary_;
    bool colorMapEditorInterpolate_ = true;
    bool layerDialogOpen_ = false;
    bool deleteLayerDialogOpen_ = false;
    std::array<char, 128> newLayerName_{};
    std::string newLayerColorMap_ = "default.map";
    std::string newLayerSelectionColorMap_ = "grayscale.map";
    std::string pendingLayerDeletion_;
    std::vector<std::string> pendingLayerDeletions_;
    std::unordered_set<std::string> selectedLayerNames_;
    std::optional<std::string> layerSelectionAnchor_;
    ElevationLayer* nameEditLayer_ = nullptr;
    std::string layerNameBuffer_;
    bool focusLayerName_ = false;
    bool layerPropertiesOpen_ = false;
    std::shared_ptr<const LayerIdentity> propertiesLayerIdentity_;
    std::string propertiesLayerNameBuffer_;
    bool propertiesNameEditing_ = false;
    std::string layerError_;
    bool optimiseGridOpen_ = false;
    float pendingOptimiseRatio_ = 4.0F;
    std::string optimiseGridError_;
    std::string meshError_;
    bool meshErrorOpen_ = false;
    glm::vec3 graticuleColor_{0.75F};
    glm::vec3 highlightedGraticuleColor_{1.0F};
    glm::vec3 wireframeColor_{1.0F, 1.0F, 0.0F};
    glm::vec3 wireframeSelectedColor_{0.5F, 0.5F, 0.0F};
    glm::vec3 pendingWireframeColor_{1.0F, 1.0F, 0.0F};
    glm::vec3 pendingWireframeSelectedColor_{0.5F, 0.5F, 0.0F};
    glm::vec3 pendingGraticuleColor_{0.75F};
    glm::vec3 pendingHighlightedGraticuleColor_{1.0F};
    std::string errorMessage_;
    bool viewportHillShading_ = false;
    float hillSunDirectionDegrees_ = -45.0F;
    float hillSunElevationDegrees_ = 45.0F;
    float hillShadingIntensity_ = 0.75F;
    float pendingHillSunDirectionDegrees_ = -45.0F;
    float pendingHillSunElevationDegrees_ = 45.0F;
    float pendingHillShadingIntensity_ = 0.75F;
    void ProcessDistanceMeasure(const SphericalGrid& grid,
                                const glm::mat4& modelMatrix, float zoom);
    void ProcessGraticuleLabels(const glm::mat4& modelMatrix, float zoom);
    GraticuleSettings graticuleSettings_;
    GraticuleSettings pendingGraticuleSettings_;
};