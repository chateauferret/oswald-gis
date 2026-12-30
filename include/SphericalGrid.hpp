#pragma once

#include "Layer.hpp"

#include <glm/glm.hpp>
#include <nanoflann.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

struct GridVertex {
    glm::vec3 position;
    float elevation = 0.0F;
    float selectionWeight = 0.0F;
};

struct HalfEdge {
    std::int32_t originVertex;
    std::int32_t twinEdge;
    std::int32_t nextEdge;
    std::int32_t faceIndex;
};

struct GridOptions {
    static constexpr std::size_t minimumPointCount = 100'000;
    static constexpr std::size_t defaultPointCount = minimumPointCount;
    static constexpr std::size_t maximumPointCount = 10'000'000;
    static constexpr std::size_t minimumSupportedPointCount = 1'000;

    std::size_t pointCount = defaultPointCount;
    // Higher values reduce the Poisson exclusion radius and allow more spacing variation.
    double poissonVariability = 0.5;
    std::uint32_t seed = 42;
    // Lloyd relaxation passes applied after Poisson sampling; they make cells more regular.
    std::uint32_t relaxationIterations = 0;
    double planetRadius = 6371.0; // Kilometres.
    double semiMajorAxis = 149597870.7; // Kilometres (1 AU).
    double eccentricityRatio = 1.016710; // Apastron distance / periastron distance.
    double obliquityDegrees = 23.4392811;
};

// Thread-safe progress and cancellation channel for long grid generations.
class GridGenerationControl {
public:
    void Cancel() { cancelled_.store(true); }
    bool IsCancelled() const { return cancelled_.load(); }
    float GetProgress() const { return progress_.load(); }
    void SetProgress(float progress) { progress_.store(progress); }

private:
    std::atomic<bool> cancelled_{false};
    std::atomic<float> progress_{0.0F};
};

class GridGenerationCancelled : public std::runtime_error {
public:
    GridGenerationCancelled() : std::runtime_error("Grid generation was cancelled.") {}
};

struct PointCloudAdaptor {
    const std::vector<glm::vec3>& points;

    std::size_t kdtree_get_point_count() const { return points.size(); }
    float kdtree_get_pt(std::size_t index, std::size_t dimension) const;

    template <class BoundingBox>
    bool kdtree_get_bbox(BoundingBox&) const { return false; }
};

using KDTree3D = nanoflann::KDTreeSingleIndexAdaptor<
    nanoflann::L2_Simple_Adaptor<float, PointCloudAdaptor>,
    PointCloudAdaptor, 3, std::size_t>;

struct SpatialIndex;

class SphericalGridSnapshot {
public:
    // Throws GridGenerationCancelled if the control is cancelled; cancellation is checked
    // between stages, so a Qhull triangulation already in progress runs to completion.
    explicit SphericalGridSnapshot(const GridOptions& options,
                                   GridGenerationControl* control = nullptr);
    SphericalGridSnapshot(const SphericalGridSnapshot& source,
                          std::span<const float> elevations);
    SphericalGridSnapshot(const SphericalGridSnapshot& source,
                          std::span<const float> elevations,
                          std::vector<float> selectionWeights,
                          bool selectionActive);
    SphericalGridSnapshot(const SphericalGridSnapshot&) = delete;
    SphericalGridSnapshot& operator=(const SphericalGridSnapshot&) = delete;
    SphericalGridSnapshot(SphericalGridSnapshot&&) = delete;
    SphericalGridSnapshot& operator=(SphericalGridSnapshot&&) = delete;

    const std::vector<GridVertex>& GetVertices() const { return vertices_; }
    const std::vector<HalfEdge>& GetHalfEdges() const { return halfEdges_; }
    const std::vector<std::uint32_t>& GetTriangleIndices() const { return triangleIndices_; }
    std::shared_ptr<const void> GetGeometryIdentity() const { return spatialIndex_; }
    // Conservative native bytes retained by the shared spatial index.
    std::size_t GeometryRetainedBytesUpperBound() const;
    // Includes the snapshot's allocated buffers and the shared spatial index.
    std::size_t RetainedBytesUpperBound() const;
    const GridOptions& GetOptions() const { return options_; }
    bool HasSelection() const { return selectionActive_; }
    // Reconstruct an immutable mesh received by a native preparation process.
    static std::shared_ptr<const SphericalGridSnapshot> FromPreparationData(
        const GridOptions& options, std::vector<GridVertex> vertices,
        std::vector<std::uint32_t> triangles, bool selectionActive);

    std::size_t FindNearest(glm::dvec3 direction) const;
    std::vector<std::size_t> FindWithinRadius(
        glm::dvec3 direction, double arcRadius, double planetRadius) const;
    std::vector<std::size_t> FindWithinRadius(glm::dvec3 direction, double arcRadius) const {
        return FindWithinRadius(direction, arcRadius, options_.planetRadius);
    }

    // Returns a new immutable snapshot, or nullptr if the selection contains no eligible faces.
    // Eligible face centers are selected and not much smaller than the selected region's
    // area-weighted median face. A tiny selection can instead seed incident faces.
    // A zero limit processes all eligible faces; otherwise the insertion count is capped.
    // An empty validity mask means all elevations are valid.
    std::shared_ptr<const SphericalGridSnapshot> RefineSelectedRegion(
        std::size_t maxNewPoints = 0,
        std::span<const std::uint8_t> validity = {}) const;
    // Removes eligible refinement-created sites, or coarsens flat selected interior sites.
    // A zero limit regenerates the interior at approximately half density when necessary;
    // a nonzero limit caps removals and uses a sparse subset of existing sites instead.
    std::shared_ptr<const SphericalGridSnapshot> CoarsenSelectedRegion(
        float maximumElevationDifference = 0.0F,
        std::size_t maxRemovedVertices = 0,
        std::span<const std::uint8_t> validity = {}) const;
    // Redistributes sites by terrain steepness while keeping the site count about the same:
    // dense where elevation changes quickly, sparse where it is flat. spacingRatio (>= 1) is
    // the ratio of the typical site spacing in the flattest areas to that in the steepest.
    // Only the selection is optimised when one is active. Returns nullptr when there is nothing
    // to optimise (flat terrain or a selection too small to contain interior sites).
    // Reports progress and honours cancellation through the optional control, which is checked
    // between stages (throwing GridGenerationCancelled); a Qhull pass in progress completes.
    std::shared_ptr<const SphericalGridSnapshot> OptimiseDensity(
        float spacingRatio, GridGenerationControl* control = nullptr,
        std::span<const std::uint8_t> validity = {}) const;

    std::vector<double> GetVoronoiAreas() const;
    std::vector<float> GetDensityValues() const;

private:
    friend class ProjectFile;
    friend class SphericalGrid;
    SphericalGridSnapshot(const GridOptions& options, std::vector<GridVertex> vertices,
                          std::vector<std::uint32_t> triangleIndices,
                          std::vector<std::uint8_t> refinementVertices,
                          bool selectionActive);

    GridOptions options_;
    std::vector<GridVertex> vertices_;
    std::vector<HalfEdge> halfEdges_;
    std::vector<std::uint32_t> triangleIndices_;
    std::vector<std::uint8_t> refinementVertices_;
    bool selectionActive_ = false;
    std::shared_ptr<const SpatialIndex> spatialIndex_;
};

struct ProjectMetadata {
    std::string description;
    std::string author;
    std::string savedAt;
};

class SphericalGrid {
public:
    struct NamedExtent {
        std::string name;
        std::shared_ptr<const SphericalGridSnapshot> sourceSnapshot;
        std::vector<float> selectionWeights;
    };
    static constexpr std::size_t maximumNamedExtents = 256;
    static constexpr std::size_t maximumNamedExtentSamples = 64 * 1024 * 1024;
    static constexpr std::size_t maximumNamedExtentNameBytes = 128;
    struct LayerDescription {
        std::string id;
        std::string name;
        std::string description;
        bool visible = true;
        float opacity = 1.0F;
        LayerBlendMode blendMode = LayerBlendMode::Overlay;
        std::string colorMap;
        std::string selectionColorMap;
        LayerDataType dataType = LayerDataType::Float32;
        std::size_t siteCount = 0;
        std::size_t validityCount = 0;
    };

    struct ElevationLayerState {
        std::string name;
        std::string description;
        LayerBlendMode blendMode = LayerBlendMode::Overlay;
        std::string colorMap;
        std::string selectionColorMap;
        bool visible = true;
        std::vector<float> values;
        std::vector<std::uint8_t> validity;
        std::shared_ptr<const LayerIdentity> identity;
        float opacity = 1.0F;
    };

    class ResampledGrid {
        friend class SphericalGrid;
        std::shared_ptr<const SphericalGridSnapshot> snapshot;
        std::vector<std::vector<float>> values;
        std::vector<std::vector<std::uint8_t>> validity;
    };

    explicit SphericalGrid(const GridOptions& options = {},
                           GridGenerationControl* control = nullptr);
    void GenerateGrid(const GridOptions& options);
    void InstallSnapshot(std::shared_ptr<const SphericalGridSnapshot> snapshot);
    // Prepare without modifying this grid. Install on the same grid, with no intervening edits.
    ResampledGrid PrepareResampledGrid(const GridOptions& options,
                                       GridGenerationControl* control = nullptr) const;
    ResampledGrid PrepareResampledGrid(std::shared_ptr<const SphericalGridSnapshot> target,
                                       GridGenerationControl* control = nullptr) const;
    void InstallResampledGrid(ResampledGrid result);
    void SetElevations(std::span<const float> elevations);
    void SetElevations(ElevationLayer& layer, std::span<const float> elevations);
    void SetLayerData(ElevationLayer& layer, std::span<const float> elevations,
                      std::span<const std::uint8_t> validity);
    void SetPlanetRadius(double radiusKilometres);
    void SetPlanetParameters(double radiusKilometres, double semiMajorAxisKilometres,
                             double eccentricityRatio, double obliquityDegrees);
    void SetSelectionWeights(std::span<const float> selectionWeights, bool active = true);
    const std::vector<NamedExtent>& GetNamedExtents() const { return namedExtents_; }
    std::vector<float> GetNamedExtentWeights(std::size_t index) const;
    void SaveSelectionAsExtent(std::string name);
    void RenameNamedExtent(std::size_t index, std::string name);
    void MoveNamedExtent(std::size_t from, std::size_t to);
    void DeleteNamedExtent(std::size_t index);
    std::shared_ptr<const SphericalGridSnapshot> GetSnapshot() const;
    const ProjectMetadata& GetMetadata() const { return metadata_; }
    void SetMetadata(ProjectMetadata metadata);
    const std::vector<std::unique_ptr<ElevationLayer>>& GetLayers() const { return layers_; }
    const ElevationLayer& GetElevationLayer() const { return *activeLayer_; }
    ElevationLayer& GetElevationLayer() { return *activeLayer_; }
    bool HasActiveLayer() const { return activeLayer_ != nullptr; }
    const Layer& GetActiveLayer() const;
    float GetActiveCompositedElevation(std::size_t vertexIndex,
                                      std::span<const float> activePreview = {}) const;
    std::optional<float> FindActiveCompositedElevation(
        std::size_t vertexIndex, std::span<const float> activePreview = {},
        std::span<const std::uint8_t> activeValidityPreview = {}) const;
    void SetActiveLayer(std::string_view name);
    void DeactivateActiveLayer();
    void SetLayerVisible(std::string_view name, bool visible);
    void RenameLayer(std::string_view oldName, std::string newName);
    ElevationLayer& AddElevationLayer(std::string name, std::string colorMap,
                                     std::string selectionColorMap);
    ElevationLayer& DuplicateLayer(std::string_view name);
    ElevationLayer& MergeDown(std::string_view name);
    ElevationLayer& MergeDown();
    std::vector<ElevationLayerState> GetLayerStates() const;
    // Foreign layer identities are reassigned; state data must match this grid's vertex count.
    void RestoreLayerStates(std::vector<ElevationLayerState> states,
                            std::string_view activeName);
    void RemoveLayer(std::string_view name);
    void MoveLayer(std::string_view name, std::size_t newIndex);

    std::string GetDocumentId() const;
    std::uint64_t GetDocumentRevision() const { return documentRevision_; }
    std::uint64_t GetMeshRevision() const { return meshRevision_; }
    std::vector<LayerDescription> GetLayerDescriptions() const;
    const ElevationLayer& ResolveLayerId(std::string_view id) const;
    bool IsLayerIdValid(std::string_view id) const;
    void AdvanceDocumentRevision();
    void AdvanceMeshRevision();

private:
    ResampledGrid PrepareResampledGrid(std::shared_ptr<SphericalGridSnapshot> target,
                                       GridGenerationControl* control,
                                       bool resampleSelection) const;
    friend class ProjectFile;
    explicit SphericalGrid(std::nullptr_t) {}
    static std::uint64_t AllocateDocumentId();
    std::shared_ptr<const LayerIdentity> MakeLayerIdentity(std::uint64_t number) const;
    std::shared_ptr<const LayerIdentity> AllocateLayerIdentity();
    void BindLayerRevisions();
    ProjectMetadata metadata_;
    std::uint64_t documentId_ = 0;
    std::uint64_t documentRevision_ = 0;
    std::uint64_t meshRevision_ = 0;
    std::uint64_t nextLayerId_ = 1;
    std::atomic<std::shared_ptr<const SphericalGridSnapshot>> snapshot_;
    std::vector<std::unique_ptr<ElevationLayer>> layers_;
    std::vector<NamedExtent> namedExtents_;
    ElevationLayer* activeLayer_ = nullptr;

    std::vector<float> ValuesForLayer(const ElevationLayer& layer,
                                      const SphericalGridSnapshot& target,
                                      const SphericalGridSnapshot& source) const;
};
