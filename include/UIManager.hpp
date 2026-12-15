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

#include <filesystem>
#include <array>
#include <cstdint>
#include <future>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <variant>
#include <vector>

class SphericalGrid;
class RasterImportCommand;

class UIManager {
public:
    explicit UIManager(const GridOptions& options,
                       std::filesystem::path colorMapDirectory = {});
    ~UIManager();
    UIManager(const UIManager&) = delete;
    UIManager& operator=(const UIManager&) = delete;

    // Grids with more points than this are generated on a worker thread with a progress dialog.
    static constexpr std::size_t backgroundGenerationThreshold = 25'000;

    bool Render(SphericalGrid& grid, GlobeRenderer& renderer,
                const glm::mat4& modelMatrix = glm::mat4(1.0F), float zoom = 1.0F);
    const UndoStack& GetUndoStack() const { return undoStack_; }
    bool IsBrushActive() const {
        return pasteActive_ || transformMode_ != TransformMode::None ||
               stampActive_ || brushTools_.IsActive() ||
               selectionMode_ != SelectionMode::None;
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

    struct Stroke {
        std::vector<float> original;
        std::vector<float> working;
        std::vector<float> scratch;
        std::vector<std::uint8_t> originalValidity;
        std::vector<std::uint8_t> workingValidity;
    };

    enum class SelectionMode { None, Radius, Polygon };
    enum class TransformMode { None, Move, Rotate, Scale };

    struct SelectionStroke {
        std::vector<float> before;
        std::vector<float> working;
        std::vector<GridVertex> renderVertices;
        bool wasActive = false;
    };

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
    void LoadStampImage(bool mask, const std::filesystem::path& path);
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
    void RenderFillFilterDialog(SphericalGrid& grid, GlobeRenderer& renderer);
    void RenderInciseFlowDialog(SphericalGrid& grid, GlobeRenderer& renderer);
    void RenderPrecipitonDialog(SphericalGrid& grid, GlobeRenderer& renderer);
    void RenderThermalWeatheringDialog(SphericalGrid& grid, GlobeRenderer& renderer);
    void RenderGlacialErosionDialog(SphericalGrid& grid, GlobeRenderer& renderer);
    void RenderCratonicGroovingDialog(SphericalGrid& grid, GlobeRenderer& renderer);
    void RenderCratonicScourDialog(SphericalGrid& grid, GlobeRenderer& renderer);
    void RenderAbsoluteMagnitudeNoiseDialog(SphericalGrid& grid, GlobeRenderer& renderer);
    void RenderOptimiseGridDialog(SphericalGrid& grid, GlobeRenderer& renderer);
    void ApplyTerrainFilter(const Filter& filter, SphericalGrid& grid, GlobeRenderer& renderer);
    void RenderLayerPanel(SphericalGrid& grid, GlobeRenderer& renderer);
    void RenderLayerDisplayControls(ElevationLayer& layer, SphericalGrid& grid,
                                    GlobeRenderer& renderer, float width);
    void OpenLayerProperties(ElevationLayer& layer);
    void RenameLayer(SphericalGrid& grid, ElevationLayer& layer, const std::string& name);
    void ApplyActiveLayerColorMaps(SphericalGrid& grid, GlobeRenderer& renderer);
    const ColorMap& GetColorMap(const std::string& name);
    void ProcessBrushInput(SphericalGrid& grid, GlobeRenderer& renderer,
                           const glm::mat4& modelMatrix, float zoom);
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

    std::filesystem::path projectPath_;
    RasterFileBrowser projectBrowser_;
    ProjectAction projectAction_ = ProjectAction::Open;
    bool projectDialogOpen_ = false;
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
    RadiusSelectionTool radiusSelectionTool_;
    std::optional<SelectionStroke> selectionStroke_;
    std::vector<glm::dvec3> polygonPoints_;
    bool polygonAdditive_ = false;
    bool valueSelectionOpen_ = false;
    double selectionLowerBound_ = -32767.0;
    double selectionUpperBound_ = 32767.0;
    float selectionFeatherPercent_ = 50.0F;
    std::string valueSelectionError_;
    bool fillFilterOpen_ = false;
    FillFilterSettings pendingFillSettings_;
    std::string fillFilterError_;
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
    double pendingRaiseLowerRate_ = BrushSettings{}.raiseLowerRate;
    ComputeBackendPreference computeBackendPreference_ = ComputeBackendPreference::Auto;
    ComputeBackendPreference pendingComputeBackend_ = ComputeBackendPreference::Auto;
    std::unique_ptr<ComputeContext> computeContext_;
    std::unordered_map<const ElevationLayer*, HistogramCacheEntry> histogramCache_;
    CameraController* camera_ = nullptr;
    bool viewportWireframe_ = false;
    bool viewportGraticule_ = true;
    bool densityMapEnabled_ = false;
    float densityMapOpacity_ = 0.35F;
    std::string densityColorMapName_ = "density.map";
    bool densityColorMapConfigured_ = false;
    bool rasterOpen_ = false;
    enum class RasterDialogTarget { Global, Stamp, StampMask };
    RasterDialogTarget rasterDialogTarget_ = RasterDialogTarget::Global;
    bool stampActive_ = false;
    std::unique_ptr<EditBuffer> editBuffer_;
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
    std::vector<float> pasteSourceWeights_;
    std::unique_ptr<EditBuffer> pastePreviousBuffer_;
    GLuint editBufferTexture_ = 0;
    bool editBufferTextureDirty_ = true;
    std::string editBufferError_;
    StampSettings stampSettings_;
    enum class StampScaleUnit { Kilometres, Miles, Degrees };
    StampScaleUnit stampUnit_ = StampScaleUnit::Kilometres;
    double stampScale_ = 1.0;
    std::string stampPath_;
    std::string stampMaskPath_;
    std::optional<StampRaster> stampImage_;
    std::optional<StampRaster> stampMask_;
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
};