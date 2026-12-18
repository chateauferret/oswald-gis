#include "Layer.hpp"
#include "SphericalGrid.hpp"

#include <limits>

#include <cmath>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <type_traits>
#include <vector>

namespace {

void check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

template <typename Exception = std::invalid_argument, typename Operation>
void expectFailure(Operation&& operation, const char* message) {
    try {
        operation();
    } catch (const Exception&) {
        return;
    }
    throw std::runtime_error(message);
}

void testLayerMetadataAndGridSynchronization() {
    static_assert(std::is_abstract_v<Layer>);
    static_assert(std::is_base_of_v<Layer, ElevationLayer>);

    SphericalGrid grid({1000, 0.0, 101});
    check(grid.GetLayers().size() == 1, "Grid did not create its elevation layer.");
    check(grid.GetActiveLayer().GetName() == "Elevation" &&
              grid.GetActiveLayer().GetType() == LayerType::Raster &&
              grid.GetActiveLayer().GetBlendMode() == LayerBlendMode::Overlay &&
              grid.GetActiveLayer().GetDataType() == LayerDataType::Float32 &&
              grid.GetActiveLayer().GetColorMap() == "default.map" &&
              grid.GetActiveLayer().GetSelectionColorMap() == "grayscale.map" &&
              !grid.GetActiveLayer().GetDescription().empty(),
          "Elevation layer metadata was not initialized.");
    grid.GetElevationLayer().SetBlendMode(LayerBlendMode::Multiply);
    check(grid.GetActiveLayer().GetBlendMode() == LayerBlendMode::Multiply &&
              grid.GetActiveLayer().IsVisible(),
          "Layer blend mode or default visibility metadata was not stored.");

    const auto count = grid.GetSnapshot()->GetVertices().size();
    check(std::all_of(grid.GetElevationLayer().GetValidity().begin(),
                      grid.GetElevationLayer().GetValidity().end(),
                      [](auto value) { return value == 1; }) &&
          std::all_of(grid.GetElevationLayer().GetValues().begin(),
                      grid.GetElevationLayer().GetValues().end(),
                      [](auto value) { return value == 0.0F; }),
          "The initial layer was not populated with valid zero elevations.");
    std::vector<float> elevations(count, 123.5F);
    const auto valueRevision = grid.GetElevationLayer().GetValuesRevision();
    grid.SetElevations(elevations);
    check(grid.GetElevationLayer().GetValueCount() == count &&
              grid.GetElevationLayer().GetValuesRevision() > valueRevision &&
              std::abs(grid.GetElevationLayer().GetValues()[0] - 123.5F) < 1e-5F &&
              grid.GetSnapshot()->GetVertices()[0].elevation == 123.5F,
          "Elevation layer values did not stay synchronized with the grid.");

    grid.GetElevationLayer().SetColorMap("relief.map");
    check(grid.GetActiveLayer().GetColorMap() == "relief.map",
          "Elevation layer metadata did not retain its colour map.");
    grid.SetActiveLayer("Elevation");
    const auto revisionBeforeSelection = grid.GetElevationLayer().GetValuesRevision();
    std::vector<float> selection(count, 0.0F);
    selection[0] = 1.0F;
    grid.SetSelectionWeights(selection);
    check(grid.GetElevationLayer().GetValues()[0] == 123.5F &&
              grid.GetElevationLayer().GetValuesRevision() == revisionBeforeSelection &&
              grid.GetSnapshot()->GetVertices()[0].selectionWeight == 1.0F,
          "Selection data was stored in or changed the elevation layer.");

    expectFailure<std::invalid_argument>([&] { grid.SetActiveLayer("Missing"); },
                                         "Grid accepted a layer name that does not exist.");

    grid.InstallSnapshot(std::make_shared<const SphericalGridSnapshot>(
        GridOptions{1000, 0.0, 102}));
    check(grid.GetElevationLayer().GetValueCount() == grid.GetSnapshot()->GetVertices().size() &&
              grid.GetElevationLayer().GetValues()[0] == 0.0F,
          "Installing a new mesh snapshot did not synchronize the elevation layer.");
    grid.SetLayerVisible("Elevation", false);
    check(grid.HasActiveLayer() && !grid.GetLayers()[0]->IsVisible(),
          "Hiding the active layer changed its edit target.");
    grid.SetElevations(std::vector<float>(grid.GetElevationLayer().GetValueCount(), 7.0F));
    check(grid.GetElevationLayer().GetValues()[0] == 7.0F,
          "The hidden active layer could not be edited.");
    grid.SetActiveLayer("Elevation");
    check(grid.HasActiveLayer() && grid.GetLayers()[0]->IsVisible(),
          "Activating a hidden layer did not make it visible.");
    const auto descriptions = grid.GetLayerDescriptions();
    check(descriptions.size() == 1 && descriptions[0].id ==
              grid.GetLayers()[0]->GetIdentity()->value,
          "Immutable layer descriptions did not expose the stable identity.");
    check(grid.IsLayerIdValid(descriptions[0].id),
          "A live layer identity was not recognized.");
    SphericalGrid other({1000, 0.0, 102});
    check(grid.GetDocumentId() != other.GetDocumentId() &&
              !other.IsLayerIdValid(descriptions[0].id),
          "A layer identity was accepted by a different document.");
    const auto targetLayerId = descriptions[0].id;
    const auto sourceLayerId = other.GetLayerDescriptions()[0].id;
    other.SetElevations(std::vector<float>(other.GetElevationLayer().GetValueCount(), 42.0F));
    other.GetElevationLayer().SetValidity(
        std::vector<std::uint8_t>(other.GetElevationLayer().GetValueCount(), 0));
    grid.RestoreLayerStates(other.GetLayerStates(), "Elevation");
    const auto transferredLayerId = grid.GetLayerDescriptions()[0].id;
    check(grid.GetElevationLayer().GetValues()[0] == 42.0F &&
              !grid.IsLayerIdValid(targetLayerId) &&
              !grid.IsLayerIdValid(sourceLayerId) &&
              grid.IsLayerIdValid(transferredLayerId) &&
              transferredLayerId != sourceLayerId &&
              transferredLayerId.starts_with(grid.GetDocumentId() + ":L"),
          "Cross-grid layer restore did not copy data with destination-owned identities.");
    auto& extra = grid.AddElevationLayer("Extra", "relief.map", "grayscale.map");
    check(grid.GetLayerDescriptions()[0].validityCount == 0 &&
              grid.GetLayerDescriptions()[0].siteCount == count,
          "Layer description did not report the number of valid sites.");
    const auto extraId = extra.GetIdentity()->value;
    grid.RenameLayer("Extra", "Renamed");
    grid.MoveLayer("Renamed", 0);
    check(grid.IsLayerIdValid(extraId) &&
              grid.ResolveLayerId(extraId).GetName() == "Renamed",
          "Rename or reorder invalidated a stable layer identity.");
    grid.RemoveLayer("Renamed");
    check(!grid.IsLayerIdValid(extraId),
          "Deleting a layer left a stale identity valid.");
}

void testLayerMetadataValidation() {
    RasterLayer raster("Temperature", "Surface temperature", "thermal.map", {1.0F, 2.0F});
    raster.SetName("Temperature anomaly");
    raster.SetDescription("Float raster values.");
    check(raster.GetName() == "Temperature anomaly" &&
              raster.GetValueCount() == 2 && raster.GetValues()[1] == 2.0F,
          "Raster layer metadata or values were not preserved.");
    expectFailure([&] { raster.SetName(""); }, "Layer accepted an empty name.");
    expectFailure([&] { raster.SetColorMap(""); }, "Layer accepted an empty colour map.");
    expectFailure([&] { raster.SetOpacity(-0.1F); }, "Layer accepted negative opacity.");
    expectFailure([&] { raster.SetOpacity(1.1F); }, "Layer accepted opacity above one.");
    expectFailure([&] { raster.SetOpacity(std::numeric_limits<float>::quiet_NaN()); },
                  "Layer accepted non-finite opacity.");
}

void testDocumentRevisions() {
    SphericalGrid grid({1000, 0.0, 151});
    const auto changed = [&](auto operation, const char* message) {
        const auto before = grid.GetDocumentRevision();
        operation();
        check(grid.GetDocumentRevision() > before, message);
    };
    const auto initial = grid.GetDocumentRevision();
    (void)grid.GetLayerDescriptions();
    (void)grid.GetMetadata();
    check(grid.GetDocumentRevision() == initial, "Queries changed the document revision.");

    changed([&] { grid.RenameLayer("Elevation", "Terrain"); }, "Rename did not advance revision.");
    changed([&] { grid.GetElevationLayer().SetDescription("A"); },
            "Description did not advance revision.");
    changed([&] { grid.GetElevationLayer().SetOpacity(0.5F); },
            "Opacity did not advance revision.");
    changed([&] { grid.GetElevationLayer().SetBlendMode(LayerBlendMode::Add); },
            "Blend mode did not advance revision.");
    changed([&] { grid.GetElevationLayer().SetColorMap("other.map"); },
            "Colour map did not advance revision.");
    changed([&] { grid.GetElevationLayer().SetSelectionColorMap("other.map"); },
            "Selection colour map did not advance revision.");
    changed([&] {
        grid.GetElevationLayer().SetValidity(
            std::vector<std::uint8_t>(grid.GetElevationLayer().GetValueCount(), 0));
    }, "Validity did not advance revision.");
    changed([&] { grid.SetPlanetRadius(2000.0); }, "Planet radius did not advance revision.");
    changed([&] {
        auto metadata = grid.GetMetadata();
        metadata.author = "Author";
        grid.SetMetadata(std::move(metadata));
    }, "Project metadata did not advance revision.");
    changed([&] { grid.AddElevationLayer("Extra", "default.map", "grayscale.map"); },
            "Layer creation did not advance revision.");
    changed([&] { grid.MoveLayer("Extra", 1); }, "Layer reorder did not advance revision.");
    changed([&] { grid.SetActiveLayer("Terrain"); }, "Active layer did not advance revision.");
    changed([&] { grid.SetLayerVisible("Extra", false); },
            "Layer visibility did not advance revision.");
    changed([&] { grid.DuplicateLayer("Terrain"); },
            "Layer duplication did not advance revision.");
    changed([&] { grid.RemoveLayer("Terrain Copy"); },
            "Layer removal did not advance revision.");
    changed([&] { grid.DeactivateActiveLayer(); }, "Deactivation did not advance revision.");
    const auto meshRevision = grid.GetMeshRevision();
    changed([&] { grid.AdvanceMeshRevision(); }, "Mesh change did not advance document revision.");
    check(grid.GetMeshRevision() > meshRevision, "Mesh revision did not advance.");
}

void testLayerStackOperationsAndIndependentData() {
    SphericalGrid grid({1000, 0.0, 103});
    const auto count = grid.GetSnapshot()->GetVertices().size();
    std::vector<float> baseValues(count, 240.0F);
    grid.SetElevations(baseValues);
    std::vector<float> weights(count, 0.0F);
    weights[0] = 0.75F;
    grid.SetSelectionWeights(weights);

    auto& added = grid.AddElevationLayer("Temperature", "thermal.map", "grayscale.map");
    check(grid.GetLayers().size() == 2 && &grid.GetElevationLayer() == &added &&
              grid.GetLayers()[0].get() == &added &&
              grid.GetSnapshot()->GetVertices()[0].elevation == 0.0F &&
              !added.HasAnyData(),
          "New elevation layer was not inserted above and activated independently.");
    std::vector<float> temperature(count, 15.0F);
    grid.SetElevations(temperature);

    grid.SetActiveLayer("Elevation");
    check(grid.GetSnapshot()->GetVertices()[0].elevation == 240.0F &&
              grid.GetSnapshot()->GetVertices()[0].selectionWeight == 0.75F,
          "Switching active layers did not restore its raster and preserve selection.");
    grid.SetActiveLayer("Temperature");
    check(grid.GetSnapshot()->GetVertices()[0].elevation == 15.0F,
          "Switching back did not restore the second layer's values.");

    grid.RenameLayer("Temperature", "Climate");
    expectFailure([&] { grid.RenameLayer("Climate", "Elevation"); },
                  "Grid accepted a duplicate layer name.");
    grid.SetActiveLayer("Climate");
    added.SetOpacity(0.35F);
    const auto& duplicate = grid.DuplicateLayer("Climate");
    check(grid.GetLayers().size() == 3 &&
              grid.GetLayers()[0]->GetName() == "Climate copy" &&
              grid.GetActiveLayer().GetName() == "Climate copy" &&
              duplicate.GetValues()[0] == 15.0F &&
              !duplicate.HasAnyData() &&
              duplicate.GetBlendMode() == LayerBlendMode::Overlay &&
              duplicate.GetOpacity() == 0.35F,
          "Duplicating a layer did not create an identical active copy above the source.");
    grid.SetActiveLayer("Climate");
    grid.MoveLayer("Climate", 1);
    check(grid.GetLayers()[1]->GetName() == "Climate",
          "Grid did not reorder the requested layer.");
    grid.SetActiveLayer("Climate copy");
    grid.RemoveLayer("Climate copy");
    grid.SetActiveLayer("Climate");
    grid.RemoveLayer("Climate");
    check(grid.GetLayers().size() == 1 &&
              grid.GetActiveLayer().GetName() == "Elevation" &&
              grid.GetSnapshot()->GetVertices()[0].elevation == 240.0F,
          "Removing the active layer did not select and display its neighbor.");
    expectFailure<std::logic_error>([&] { grid.RemoveLayer("Elevation"); },
                                    "Grid allowed removal of its final layer.");
}

void testMergeDown() {
    SphericalGrid grid({1000, 0.0, 105});
    const auto count = grid.GetSnapshot()->GetVertices().size();
    grid.SetElevations(std::vector<float>(count, 1000.0F));
    auto& upper = grid.AddElevationLayer("Upper", "thermal.map", "grayscale.map");
    upper.SetBlendMode(LayerBlendMode::Add);
    upper.SetDescription("Upper description");
    grid.SetElevations(std::vector<float>(count, 250.0F));
    std::vector<std::uint8_t> upperValidity(count, 1);
    upperValidity[0] = 0;
    upperValidity[2] = 0;
    upper.SetValidity(upperValidity);
    std::vector<std::uint8_t> lowerValidity(count, 1);
    lowerValidity[1] = 0;
    lowerValidity[2] = 0;
    grid.GetLayers()[1]->SetValidity(lowerValidity);

    auto& merged = grid.MergeDown();
    check(grid.GetLayers().size() == 1 &&
              grid.GetActiveLayer().GetName() == "Elevation" &&
              merged.GetValues()[0] == 1000.0F &&
              merged.GetValues()[1] == 250.0F &&
              merged.GetValues()[3] == 1250.0F &&
              merged.HasData(0) && merged.HasData(1) && !merged.HasData(2) &&
              grid.GetSnapshot()->GetVertices()[0].elevation == 1000.0F,
          "Merge down did not blend the active layer into the layer below.");

    auto& other = grid.AddElevationLayer("Other", "default.map", "grayscale.map");
    other.SetOpacity(0.35F);
    other.SetBlendMode(LayerBlendMode::Custom);
    const auto otherId = other.GetIdentity()->value;
    const auto states = grid.GetLayerStates();
    grid.MergeDown("Other");
    check(!grid.IsLayerIdValid(otherId), "Merged layer identity remained valid.");
    grid.RestoreLayerStates(states, "Elevation");
    check(grid.IsLayerIdValid(otherId) && grid.ResolveLayerId(otherId).GetName() == "Other",
          "Restoring layer history did not restore the original identity.");
    check(grid.GetLayers().size() == states.size() &&
              grid.GetActiveLayer().GetName() == "Elevation" &&
              !grid.GetElevationLayer().HasData(2) &&
              grid.GetLayers()[0]->GetOpacity() == 0.35F &&
              grid.GetLayers()[0]->GetBlendMode() == LayerBlendMode::Custom,
          "Layer stack restore did not preserve state.");

    grid.SetActiveLayer("Other");
    grid.SetElevations(std::vector<float>(count, 2000.0F));
    grid.GetElevationLayer().SetValidity(std::vector<std::uint8_t>(count, 1));
    grid.GetElevationLayer().SetOpacity(0.5F);
    grid.GetElevationLayer().SetBlendMode(LayerBlendMode::Add);
    const auto& opacityMerged = grid.MergeDown();
    check(opacityMerged.GetValues()[0] == 3000.0F &&
              opacityMerged.GetValues()[2] == 2000.0F,
          "Merge down applied display opacity to layer data.");
}

void testValidityResampling() {
    SphericalGrid grid({1000, 0.0, 106});
    const auto count = grid.GetSnapshot()->GetVertices().size();
    grid.SetElevations(std::vector<float>(count, 123.0F));
    grid.GetElevationLayer().SetValidity(std::vector<std::uint8_t>(count, 0));
    auto generated = grid.PrepareResampledGrid({1200, 0.0, 107});
    grid.InstallResampledGrid(std::move(generated));
    const auto mask = grid.GetElevationLayer().GetValidity();
    check(mask.size() == grid.GetSnapshot()->GetVertices().size() &&
          std::none_of(mask.begin(), mask.end(), [](auto value) { return value != 0; }),
          "Resampling turned missing values into data.");
    grid.GetElevationLayer().SetValidity(std::vector<std::uint8_t>(mask.size(), 1));
    auto& duplicate = grid.DuplicateLayer(grid.GetElevationLayer().GetName());
    check(duplicate.HasData(0), "Duplicating a layer lost its validity.");
    expectFailure([&] { duplicate.SetValidity(std::vector<std::uint8_t>(1, 0)); },
                  "Invalid mask length was accepted.");
    std::vector<std::uint8_t> invalid(duplicate.GetValueCount(), 1);
    invalid[0] = 2;
    expectFailure([&] { duplicate.SetValidity(invalid); },
                  "Non-boolean validity was accepted.");
}

void testAdaptiveValidityResampling() {
    SphericalGrid grid({1000, 0.0, 222});
    const auto count = grid.GetSnapshot()->GetVertices().size();
    std::vector<std::uint8_t> lowerMask(count), upperMask(count);
    std::vector<float> lowerValues(count), upperValues(count);
    const auto source = grid.GetSnapshot();
    for (std::size_t i = 0; i < count; ++i) {
        lowerMask[i] = source->GetVertices()[i].position.x > 0.0F;
        upperMask[i] = source->GetVertices()[i].position.y > 0.0F;
        lowerValues[i] = lowerMask[i] ? 100.0F : -31000.0F;
        upperValues[i] = upperMask[i] ? 200.0F : 31000.0F;
    }
    grid.SetElevations(lowerValues);
    grid.GetElevationLayer().SetValidity(lowerMask);
    auto& upper = grid.AddElevationLayer("Upper", "default.map", "grayscale.map");
    grid.SetElevations(upper, upperValues);
    upper.SetValidity(upperMask);
    grid.SetSelectionWeights(std::vector<float>(count, 1.0F));
    const auto refined = grid.GetSnapshot()->RefineSelectedRegion(100, upperMask);
    check(refined != nullptr, "Could not refine masked layer fixture.");
    grid.InstallResampledGrid(grid.PrepareResampledGrid(refined));
    for (std::size_t i = 0; i < refined->GetVertices().size(); ++i) {
        check(refined->GetVertices()[i].elevation == grid.GetElevationLayer().GetValues()[i],
              "Refined snapshot did not use mask-aware active-layer sampling.");
    }
    const auto& layers = grid.GetLayers();
    for (const auto& layer : layers) {
        const bool isUpper = layer->GetName() == "Upper";
        const auto& originalValues = isUpper ? upperValues : lowerValues;
        const auto& originalMask = isUpper ? upperMask : lowerMask;
        check(std::equal(originalValues.begin(), originalValues.end(), layer->GetValues().begin()) &&
              std::equal(originalMask.begin(), originalMask.end(), layer->GetValidity().begin()),
              "Adaptive transfer changed a retained vertex.");
        for (std::size_t i = count; i < layer->GetValueCount(); ++i) {
            if (layer->HasData(i)) {
                check(std::abs(layer->GetValues()[i] - (isUpper ? 200.0F : 100.0F)) < 0.01F,
                      "Adaptive transfer interpolated a no-data placeholder.");
            }
        }
    }
    check(grid.GetSnapshot()->HasSelection(), "Adaptive transfer lost the selection.");
}

void testElevationComposition() {
    check(BlendElevations(0, 0, LayerBlendMode::Add) == 0,
          "Adding two zero elevations did not preserve zero.");
    check(BlendElevations(1000, 200, LayerBlendMode::Add) == 1200 &&
          BlendElevations(1000, 200, LayerBlendMode::Subtract) == 800 &&
          BlendElevations(1000, 2, LayerBlendMode::Multiply) == 2000 &&
          BlendElevations(1000, 200, LayerBlendMode::Minimum) == 200 &&
          BlendElevations(1000, 200, LayerBlendMode::Maximum) == 1000 &&
          BlendElevations(1000, 200, LayerBlendMode::Overlay) == 200,
          "Blend modes did not operate on elevation values.");
    check(BlendElevations(32767, 1, LayerBlendMode::Add) == 32767 &&
          BlendElevations(-32767, 1, LayerBlendMode::Subtract) == -32767 &&
          BlendElevations(-32767, 2, LayerBlendMode::Multiply) == -32767,
          "Composited elevations exceeded the supported range.");
    check(BlendElevations(1000, 200, LayerBlendMode::Custom) == 200,
          "Custom fallback produced the wrong elevation.");

    SphericalGrid grid({1000, 0.0, 104});
    const auto count = grid.GetSnapshot()->GetVertices().size();
    grid.SetElevations(std::vector<float>(count, 1000));
    auto& offset = grid.AddElevationLayer("Offset", "default.map", "grayscale.map");
    offset.SetBlendMode(LayerBlendMode::Add);
    const std::vector<float> preview(count, 200);
    std::vector<std::uint8_t> previewValidity(count, 0);
    previewValidity[0] = 1;
    check(grid.FindActiveCompositedElevation(0, preview, previewValidity) == 1200.0F &&
          !offset.HasAnyData() && grid.FindActiveCompositedElevation(1, preview, previewValidity) == 1000.0F,
          "Composited hover ignored the prospective validity mask.");
    offset.SetValidity(std::vector<std::uint8_t>(count, 1));
    check(grid.GetActiveCompositedElevation(0) == 1000,
          "An active zero-valued Add layer did not include the lower elevation.");
    check(grid.GetActiveCompositedElevation(0, preview) == 1200 &&
          offset.GetValues()[0] == 0,
          "Composited hover preview changed stored layer data or ignored the preview.");
    grid.SetElevations(preview);
    offset.SetOpacity(0.5F);
    check(grid.GetActiveCompositedElevation(0) == 1200.0F,
          "Composited hover applied display opacity to the elevation.");
    offset.SetOpacity(0.0F);
    check(grid.GetActiveCompositedElevation(0) == 1200.0F,
          "A zero-opacity layer was omitted from the data composite.");
    grid.GetLayers()[1]->SetOpacity(0.0F);
    check(grid.FindActiveCompositedElevation(0) == 1200.0F,
          "Zero-opacity layers were omitted from the data composite.");
    grid.GetLayers()[1]->SetOpacity(1.0F);
    offset.SetOpacity(1.0F);
    std::vector<std::uint8_t> validity(count, 1);
    validity[0] = 0;
    offset.SetValidity(validity);
    check(grid.FindActiveCompositedElevation(0) == 1000.0F,
          "A missing upper point did not reveal the lower value.");
    grid.GetLayers()[1]->SetValidity(validity);
    check(!grid.FindActiveCompositedElevation(0),
          "A point missing in all layers was reported as data.");
    expectFailure<std::logic_error>([&] { grid.GetActiveCompositedElevation(0); },
                                    "Missing composite data did not report an error.");
    validity[0] = 1;
    offset.SetValidity(validity);
    grid.GetLayers()[1]->SetValidity(validity);
    auto& upper = grid.AddElevationLayer("Upper", "default.map", "grayscale.map");
    grid.SetElevations(std::vector<float>(count, 9000));
    upper.SetValidity(std::vector<std::uint8_t>(count, 1));
    grid.SetActiveLayer("Offset");
    check(grid.GetActiveCompositedElevation(0) == 1200,
          "Active-layer readout included a layer above it.");
    grid.SetLayerVisible("Elevation", false);
    check(grid.GetActiveCompositedElevation(0) == 200,
          "Hidden lower layers contributed to the active readout.");
    grid.SetLayerVisible("Elevation", true);
    offset.SetBlendMode(LayerBlendMode::Subtract);
    check(grid.GetActiveCompositedElevation(0) == 800,
          "Subtract did not subtract the upper elevation from the lower elevation.");
    grid.MoveLayer("Offset", 2);
    check(grid.GetActiveCompositedElevation(0) == 200,
          "Reordering did not change which layers contribute to the active readout.");
    grid.SetActiveLayer(upper.GetName());
    check(grid.GetActiveCompositedElevation(0) == 9000,
          "Overlay did not replace accumulated lower elevations.");
    expectFailure([&] { grid.GetActiveCompositedElevation(count); },
                  "Composited hover query accepted an invalid vertex.");
    grid.DeactivateActiveLayer();
    expectFailure<std::logic_error>([&] { grid.GetActiveCompositedElevation(0); },
                                    "Composited hover query accepted no active layer.");
}

}

int main() {
    try {
        testLayerMetadataAndGridSynchronization();
        testLayerMetadataValidation();
        testDocumentRevisions();
        testLayerStackOperationsAndIndependentData();
        testMergeDown();
        testValidityResampling();
        testAdaptiveValidityResampling();
        testElevationComposition();
        std::cout << "Layer tests passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Layer test failure: " << error.what() << '\n';
        return 1;
    }
}
