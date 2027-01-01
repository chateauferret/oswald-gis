#pragma once

#include "ColorMap.hpp"
#include "Layer.hpp"
#include "SphericalGrid.hpp"

#include <glad/gl.h>
#include <glm/glm.hpp>

#include <array>
#include <tuple>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <utility>
#include <unordered_map>
#include <vector>

struct GlobeRenderLayer {
    const ElevationLayer* layer;
    const ColorMap* colorMap;
    const ColorMap* selectionColorMap;

    GlobeRenderLayer(const ElevationLayer& source, const ColorMap& layerColorMap,
                     const ColorMap& layerSelectionColorMap)
        : layer(&source), colorMap(&layerColorMap),
          selectionColorMap(&layerSelectionColorMap) {}
};

enum class GraticuleLineStyle {
    Solid,
    Double,
    Dashed,
    Dotted,
};

struct GraticuleLineSettings {
    glm::vec3 color{0.75F};
    int weight = 1;
    GraticuleLineStyle style = GraticuleLineStyle::Solid;
    bool labelsEnabled = true;
    bool enabled = true;
};

struct GraticuleSettings {
    GraticuleLineSettings major;
    GraticuleLineSettings minor;
    GraticuleLineSettings tropics;
    GraticuleLineSettings polarCircles;
    bool minorEnabled = true;
    int density = 50;
};

class GlobeRenderer {
public:
    // GeometryReference is retained for before/after profiling and visual comparison.
    enum class GlobeShader { Optimized, GeometryReference };
    explicit GlobeRenderer(const std::filesystem::path& shaderDirectory,
                           GlobeShader globeShader = GlobeShader::Optimized);
    ~GlobeRenderer() = default;
    GlobeRenderer(const GlobeRenderer&) = delete;
    GlobeRenderer& operator=(const GlobeRenderer&) = delete;
    GlobeRenderer(GlobeRenderer&&) = delete;
    GlobeRenderer& operator=(GlobeRenderer&&) = delete;

    void UploadGrid(const SphericalGridSnapshot& snapshot);
    void UploadMesh(std::span<const GridVertex> vertices,
                    std::span<const std::uint32_t> indices, bool selectionActive = false);
    void UpdateElevations(std::span<const GridVertex> vertices);
    void UpdateLayerElevations(const ElevationLayer& layer, std::span<const float> elevations,
                               std::span<const std::size_t> changedIndices = {});
    void PreviewLayerValidity(const ElevationLayer& layer, std::span<const std::uint8_t> validity);
    void ClearLayerValidityPreview();
    void UpdateSelection(std::span<const GridVertex> vertices, bool active);
    void UpdateSelectionWeights(std::span<const float> weights, bool active,
                                std::span<const std::size_t> changedIndices = {});
    void SetColorMap(const ColorMap& map);
    void SetSelectionColorMap(const ColorMap& map);
    void SetDensityColorMap(const ColorMap& map);
    void RefreshColorMap(const ColorMap& map, bool selection = false);
    void SetDensityEnabled(bool enabled);
    bool IsDensityEnabled() const { return densityEnabled_; }
    void SetDensityOpacity(float opacity);
    float GetDensityOpacity() const { return densityOpacity_; }
    void SetHillShadingEnabled(bool enabled);
    bool IsHillShadingEnabled() const { return hillShadingEnabled_; }
    void SetHillShadingParameters(float sunDirectionDegrees,
                                  float sunElevationDegrees, float intensity);
    float GetHillSunDirectionDegrees() const { return hillSunDirectionDegrees_; }
    float GetHillSunElevationDegrees() const { return hillSunElevationDegrees_; }
    float GetHillShadingIntensity() const { return hillShadingIntensity_; }
    void SetLayerStack(std::vector<GlobeRenderLayer> layers);
    void ClearLayerStack();
    void SetLayerVisible(bool visible) { layerVisible_ = visible; }
    bool IsLayerVisible() const { return layerVisible_; }
    void SetGraticuleColors(const glm::vec3& ordinary, const glm::vec3& highlighted);
    void SetGraticuleSettings(const GraticuleSettings& settings);
    const GraticuleSettings& GetGraticuleSettings() const { return graticuleSettings_; }
    static float ChooseMajorGraticuleSpacingDegrees(float visibleWidthDegrees,
                                                    int density = 50);
    void SetWireframeColors(const glm::vec3& unselected, const glm::vec3& selected);
    void SetWireframeEnabled(bool enabled);
    bool IsWireframeEnabled() const { return wireframeEnabled_; }
    void SetGraticuleEnabled(bool enabled);
    bool IsGraticuleEnabled() const { return graticuleEnabled_; }
    void SetEquirectangular(bool enabled) { equirectangular_ = enabled; }
    bool IsEquirectangular() const { return equirectangular_; }
    void SetNearestVertexColors(bool enabled) { nearestVertexColors_ = enabled; }
    bool GetNearestVertexColors() const { return nearestVertexColors_; }
    std::size_t GetTerrainPointCount() const { return vertexCount_; }
    std::uint64_t GetTerrainBufferBytes() const;
    void Draw(int framebufferWidth, int framebufferHeight,
              const glm::mat4& modelMatrix = glm::mat4(1.0F), float zoom = 1.0F);

private:
    // Must be destroyed while the creating OpenGL context is still current.
    struct Resources {
        GLuint vao = 0;
        GLuint positionBuffer = 0;
        GLuint elevationBuffer = 0;
        GLuint compositeElevationBuffer = 0;
        GLuint compositeValidityBuffer = 0;
        GLuint compositeLayerBuffer = 0;
        GLuint densityBuffer = 0;
        GLuint normalBuffer = 0;
        GLuint neighborOffsetBuffer = 0;
        GLuint neighborBuffer = 0;
        GLuint normalProgram = 0;
        GLuint compositeProgram = 0;
        GLuint selectionBuffer = 0;
        GLuint indexBuffer = 0;
        GLuint colorTexture = 0;
        GLuint selectionColorTexture = 0;
        GLuint densityColorTexture = 0;
        std::unordered_map<const ElevationLayer*, GLuint> layerElevationBuffers;
        std::unordered_map<const ElevationLayer*, GLuint> layerValidityBuffers;
        struct LayerCompositeBuffers {
            GLuint elevation = 0;
            GLuint validity = 0;
            GLuint coverage = 0;
        };
        std::unordered_map<const ElevationLayer*, LayerCompositeBuffers> layerCompositeBuffers;
        std::unordered_map<const ElevationLayer*, std::uint64_t> layerValidityRevisions;
        std::unordered_map<const ColorMap*, GLuint> layerColorTextures;
        std::unordered_map<const ColorMap*, GLuint> layerSelectionColorTextures;
        GLuint globeProgram = 0;
        GLuint mapProgram = 0;
        GLuint wireVao = 0;
        GLuint wirePositionBuffer = 0;
        GLuint wireWeightBuffer = 0;
        GLuint wireProgram = 0;
        ~Resources();
    } resources_;
    struct GlobeUniforms {
        GLint matrix;
        GLint viewDirection;
        GLint graticuleSpacing;
        GLint graticuleMinorSpacing;
        GLint graticuleMinorEnabled;
        GLint graticuleMinorColor;
        GLint graticuleMajorWeight;
        GLint graticuleMinorWeight;
        GLint graticuleMajorStyle;
        GLint graticuleMinorStyle;
        GLint graticuleObliquity;
        GLint graticuleTropicsEnabled;
        GLint graticuleTropicsColor;
        GLint graticuleTropicsWeight;
        GLint graticuleTropicsStyle;
        GLint graticulePolarEnabled;
        GLint graticulePolarColor;
        GLint graticulePolarWeight;
        GLint graticulePolarStyle;
        GLint graticuleColor;
        GLint highlightedGraticuleColor;
        GLint selectionActive;
        GLint graticuleEnabled;
        GLint equirectangular;
        GLint densityEnabled;
        GLint densityOpacity;
        GLint colorInterpolate;
        GLint selectionColorInterpolate;
        GLint densityColorInterpolate;
        GLint nearestVertexColors;
        GLint viewportSize;
        GLint layerOpacity;
        GLint layerStack;
        GLint hillShadingEnabled;
        GLint sunHorizontalObject;
        GLint sunElevation;
        GLint sunAzimuth;
        GLint hillShadingIntensity;
    };
    GlobeUniforms globeUniforms_{};
    GlobeUniforms mapUniforms_{};
    GLint compositeCountLocation_ = -1;
    GLint compositeModeLocation_ = -1;
    GLint compositeFirstLocation_ = -1;
    GLint compositeVisibleLocation_ = -1;
    bool compositeDirty_ = true;
    bool normalsDirty_ = true;
    bool normalsForLayerStack_ = false;
    std::vector<std::tuple<const ElevationLayer*, LayerBlendMode, bool>> composedLayers_;
    GLsizei indexCount_ = 0;
    std::size_t vertexCount_ = 0;
    bool hasColorMap_ = false;
    bool hasSelectionColorMap_ = false;
    bool colorMapInterpolated_ = true;
    bool selectionColorMapInterpolated_ = true;
    bool layerVisible_ = true;
    bool layerStackEnabled_ = false;
    const ElevationLayer* validityPreviewLayer_ = nullptr;
    bool validityPreviewHasData_ = false;
    std::vector<GlobeRenderLayer> layerStack_;
    bool selectionActive_ = false;
    bool wireframeEnabled_ = false;
    bool graticuleEnabled_ = true;
    bool densityEnabled_ = false;
    float densityOpacity_ = 0.35F;
    bool hasDensityColorMap_ = false;
    bool densityColorMapInterpolated_ = true;
    bool equirectangular_ = false;
    bool nearestVertexColors_ = false;
    bool hillShadingEnabled_ = false;
    float hillSunDirectionDegrees_ = -45.0F;
    float hillSunElevationDegrees_ = 45.0F;
    float hillShadingIntensity_ = 0.75F;
    float graticuleObliquityDegrees_ = 23.4392811F;
    glm::vec3 graticuleColor_{0.75F};
    glm::vec3 highlightedGraticuleColor_{1.0F};
    glm::vec3 wireframeColor_{1.0F, 1.0F, 0.0F};
    glm::vec3 wireframeSelectedColor_{0.5F, 0.5F, 0.0F};
    GraticuleSettings graticuleSettings_;
    GLint wireMatrixLocation_ = -1;
    GLint wireDepthBiasLocation_ = -1;
    GLint wireSelectionActiveLocation_ = -1;
    GLint wireUnselectedColorLocation_ = -1;
    GLint wireSelectedColorLocation_ = -1;
    GLint wireEquirectangularLocation_ = -1;
    GLsizei wireVertexCount_ = 0;
    // Delaunay sites on either side of each Voronoi edge, used to blend selection weights.
    std::vector<std::array<std::uint32_t, 2>> wireSites_;
    // CPU copy of the uploaded selection weights; wire weights are rebuilt from it only
    // when the wireframe is drawn, so selection strokes don't pay for a hidden wireframe.
    std::vector<float> selectionWeights_;
    bool wireWeightsDirty_ = true;
    void UploadColorMap(const ColorMap& map, GLuint texture);
    void UpdateTerrainNormals(bool layerStack);
    void UpdateLayerComposition();
    GLuint GetLayerTexture(const ColorMap& map, bool selection);
    void BuildVoronoi(std::span<const GridVertex> vertices, std::span<const std::uint32_t> indices);
    void UploadWireWeights();
};
