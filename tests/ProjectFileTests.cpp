#include "ProjectFile.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <vector>

namespace {

void check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

template <typename Operation>
void expectFailure(Operation operation) {
    try {
        operation();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error("Expected project operation to fail.");
}

struct TemporaryDirectory {
    std::filesystem::path path = std::filesystem::temp_directory_path() /
        ("oswald-project-test-" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    TemporaryDirectory() { std::filesystem::create_directory(path); }
    ~TemporaryDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
        if (error) {
            std::cerr << "Project test cleanup: " << error.message() << '\n';
        }
    }
};

std::vector<char> readBytes(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

void testProjects() {
    TemporaryDirectory temporary;
    const auto path = temporary.path / "roundtrip.oswald";
    SphericalGrid source({1000, 0.6, 123, 1, 3000.0});
    auto metadata = source.GetMetadata();
    metadata.description = "A project\nwith multiple layers and adaptive geometry.";
    metadata.author = "Test author";
    source.SetMetadata(metadata);
    source.SetSelectionWeights(std::vector<float>(1000, 0.75F));
    source.InstallSnapshot(source.GetSnapshot()->RefineSelectedRegion(5));
    const auto count = source.GetSnapshot()->GetVertices().size();
    source.SaveSelectionAsExtent("Whole globe");
    std::vector<float> alternateSelection(count, 0.25F);
    alternateSelection[0] = 1.0F;
    source.SetSelectionWeights(alternateSelection);
    source.SaveSelectionAsExtent("Feathered");
    source.SetSelectionWeights(std::vector<float>(count, 0.75F));
    source.MoveNamedExtent(1, 0);
    source.RenameNamedExtent(1, "Whole globe (saved)");
    check(source.GetNamedExtents()[0].name == "Feathered" &&
          source.GetNamedExtents()[1].name == "Whole globe (saved)",
          "Named extent ordering or rename failed.");
    std::vector<float> base(count);
    for (std::size_t i = 0; i < count; ++i) {
        base[i] = static_cast<float>(i) - 500.5F;
    }
    source.SetElevations(base);
    source.GetElevationLayer().SetDescription("Base relief");
    auto& offset = source.AddElevationLayer("Offset##1", "relief.map", "thermal.map");
    source.SetElevations(std::vector<float>(count, -200.25F));
    offset.SetBlendMode(LayerBlendMode::Add);
    offset.SetOpacity(0.35F);
    offset.SetDescription("Signed offset");
    std::vector<std::uint8_t> validity(count, 1);
    validity[0] = 0;
    offset.SetValidity(validity);
    auto& hidden = source.AddElevationLayer("Hidden", "thermal.map", "grayscale.map");
    hidden.SetBlendMode(LayerBlendMode::Custom);
    hidden.SetVisible(false);
    source.SetActiveLayer("Offset##1");
    ProjectFile::Save(path, source);
    check(source.GetMetadata().savedAt.size() == 20 &&
          source.GetMetadata().savedAt.back() == 'Z',
          "Successful save did not set a UTC date.");
    auto loaded = ProjectFile::Load(path);
    check(loaded->GetDocumentRevision() == source.GetDocumentRevision(),
          "Saved metadata and document revision did not match the live project.");
    auto loadedAgain = ProjectFile::Load(path);
    check(source.GetDocumentId() != loaded->GetDocumentId() &&
              loaded->GetDocumentId() != loadedAgain->GetDocumentId() &&
              !loaded->IsLayerIdValid(source.GetLayers()[0]->GetIdentity()->value) &&
              !loadedAgain->IsLayerIdValid(loaded->GetLayers()[0]->GetIdentity()->value),
          "Opening a project reused live document or layer handles.");
    check(loaded->GetMetadata().description == source.GetMetadata().description &&
          loaded->GetMetadata().author == source.GetMetadata().author &&
          loaded->GetMetadata().savedAt == source.GetMetadata().savedAt,
          "Metadata did not survive a save/open round trip.");
    const auto before = source.GetSnapshot();
    const auto after = loaded->GetSnapshot();
    check(before->GetTriangleIndices() == after->GetTriangleIndices() &&
          before->HasSelection() == after->HasSelection() &&
          before->GetVertices().size() == after->GetVertices().size() &&
          after->GetOptions().seed == 123 &&
          after->GetOptions().pointCount == 1000 &&
          after->GetOptions().poissonVariability == 0.6 &&
          after->GetOptions().relaxationIterations == 1 &&
          after->GetOptions().planetRadius == 3000.0,
          "Project geometry or generation options changed on load.");
    for (std::size_t i = 0; i < count; ++i) {
        const auto& a = before->GetVertices()[i];
        const auto& b = after->GetVertices()[i];
        check(a.position == b.position && a.elevation == b.elevation &&
              a.selectionWeight == b.selectionWeight,
              "Project vertices or selection changed on load.");
        check(after->FindNearest(glm::dvec3(b.position)) == i,
              "Loaded spatial index does not match the saved point locations.");
    }
    check(loaded->GetLayers().size() == 3 &&
          loaded->GetActiveLayer().GetName() == "Offset##1",
          "Layer order or active layer was not restored.");
    check(loaded->GetNamedExtents().size() == 2 &&
          loaded->GetNamedExtents()[0].name == "Feathered" &&
          loaded->GetNamedExtents()[1].name == "Whole globe (saved)" &&
          loaded->GetNamedExtentWeights(0) == alternateSelection &&
          loaded->GetNamedExtentWeights(1) == std::vector<float>(count, 0.75F),
          "Named extent data or ordering did not survive project save/load.");
    SphericalGrid remapped({1000, 0.6, 456, 1, 3000.0});
    const auto originalGeometry = remapped.GetSnapshot();
    std::vector<float> hemisphere(originalGeometry->GetVertices().size());
    for (std::size_t i = 0; i < hemisphere.size(); ++i) {
        hemisphere[i] = originalGeometry->GetVertices()[i].position.x > 0.0F ? 1.0F : 0.0F;
    }
    remapped.SetSelectionWeights(hemisphere, true);
    remapped.SaveSelectionAsExtent("Hemisphere");
    const auto extentSource = remapped.GetNamedExtents()[0].sourceSnapshot;
    SphericalGrid remappedTarget({1000, 0.6, 789, 1, 3000.0});
    remapped.InstallSnapshot(remappedTarget.GetSnapshot());
    const auto remappedSnapshot = remapped.GetSnapshot();
    const auto remappedWeights = remapped.GetNamedExtentWeights(0);
    check(remappedWeights.size() == remappedSnapshot->GetVertices().size(),
          "Named extent weights did not follow changed mesh geometry.");
    for (std::size_t i = 0; i < remappedWeights.size(); ++i) {
        const auto nearest = extentSource->FindNearest(
            glm::dvec3(remappedSnapshot->GetVertices()[i].position));
        check(remappedWeights[i] == hemisphere[nearest],
              "Named extent weights were not mapped from their captured geometry.");
    }
    for (std::size_t i = 0; i < source.GetLayers().size(); ++i) {
        const auto& a = *source.GetLayers()[i];
        const auto& b = *loaded->GetLayers()[i];
        check(a.GetName() == b.GetName() && a.GetDescription() == b.GetDescription() &&
              a.GetIdentity()->number == b.GetIdentity()->number &&
              a.GetIdentity()->value != b.GetIdentity()->value &&
              a.GetBlendMode() == b.GetBlendMode() && a.GetOpacity() == b.GetOpacity() &&
              a.IsVisible() == b.IsVisible() &&
              a.GetColorMap() == b.GetColorMap() &&
              a.GetSelectionColorMap() == b.GetSelectionColorMap() &&
              std::equal(a.GetValidity().begin(), a.GetValidity().end(), b.GetValidity().begin()) &&
              std::equal(a.GetValues().begin(), a.GetValues().end(), b.GetValues().begin()),
              "Layer data or properties changed on load.");
    }
    const auto reducedBefore = before->CoarsenSelectedRegion(65534, 3);
    const auto reducedAfter = after->CoarsenSelectedRegion(65534, 3);
    check(reducedBefore && reducedAfter &&
          reducedBefore->GetTriangleIndices() == reducedAfter->GetTriangleIndices(),
          "Adaptive refinement provenance did not survive save/open.");
    SphericalGrid target({1000, 0.0, 11});
    const auto oldDocumentId = target.GetDocumentId();
    const auto oldLayerId = target.GetActiveLayer().GetIdentity()->value;
    const auto loadedDocumentId = loaded->GetDocumentId();
    const auto oldSnapshot = target.GetSnapshot();
    ProjectFile::Install(target, *loaded);
    check(target.GetDocumentId() == loadedDocumentId &&
              target.GetDocumentId() != oldDocumentId &&
              !target.IsLayerIdValid(oldLayerId),
          "Installing a project retained handles from the replaced document.");
    const auto targetRevision = target.GetDocumentRevision();
    const auto oldRevision = loaded->GetDocumentRevision();
    target.GetElevationLayer().SetOpacity(0.6F);
    check(target.GetDocumentRevision() > targetRevision &&
              loaded->GetDocumentRevision() == oldRevision,
          "Project installation did not rebind layer revision tracking.");
    check(target.GetNamedExtents().size() == 2 &&
          target.GetNamedExtents()[0].name == "Feathered",
          "Project installation did not restore its named extent roster.");
    check(target.GetSnapshot() == after && loaded->GetSnapshot() == oldSnapshot &&
          oldSnapshot->FindNearest(glm::dvec3(oldSnapshot->GetVertices()[10].position)) == 10,
          "Installing a project invalidated old readers or failed to replace the model.");

    source.DeactivateActiveLayer();
    ProjectFile::Save(path, source);
    auto inactive = ProjectFile::Load(path);
    check(!inactive->HasActiveLayer(), "Saving restored an unwanted active layer.");
    const auto validBytes = readBytes(path);
    const auto oldDate = source.GetMetadata().savedAt;
    std::size_t extentFooterSize = sizeof(std::uint32_t);
    for (const auto& extent : source.GetNamedExtents()) {
        extentFooterSize += sizeof(std::uint32_t) + extent.name.size() +
                            count * sizeof(float);
    }
    metadata = source.GetMetadata();
    metadata.description.resize(1'048'577, 'x');
    source.SetMetadata(metadata);
    expectFailure([&] { ProjectFile::Save(path, source); });
    check(readBytes(path) == validBytes && source.GetMetadata().savedAt == oldDate,
          "Failed save overwrote the project or changed its date.");
    metadata.description = "Restored";
    source.SetMetadata(metadata);
    expectFailure([&] { ProjectFile::Save(temporary.path / "missing" / "bad.oswald", source); });
    check(source.GetMetadata().savedAt == oldDate, "Failed output changed metadata date.");

    const auto corrupt = temporary.path / "corrupt.oswald";
    const auto reject = [&](const std::vector<char>& bytes) {
        std::ofstream output(corrupt, std::ios::binary);
        output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        output.close();
        expectFailure([&] { ProjectFile::Load(corrupt); });
        check(target.GetSnapshot() == after, "Rejected file changed the current project.");
    };
    for (const std::size_t size : {0U, 7U, 12U, 80U}) {
        reject(std::vector<char>(validBytes.begin(), validBytes.begin() + size));
    }
    reject(std::vector<char>(validBytes.begin(), validBytes.end() - 1));
    auto bytes = validBytes;
    bytes[0] = 'X';
    reject(bytes);
    bytes = validBytes;
    bytes[8] = 7;
    reject(bytes);
    bytes = validBytes;
    bytes.push_back('X');
    reject(bytes);
    bytes = validBytes;
    const auto nextLayerIdPosition = bytes.size() - extentFooterSize - sizeof(std::uint64_t);
    std::fill(bytes.begin() + static_cast<std::ptrdiff_t>(nextLayerIdPosition),
              bytes.begin() + static_cast<std::ptrdiff_t>(nextLayerIdPosition + 8), 0);
    bytes[nextLayerIdPosition] = 1;
    reject(bytes); // Next layer identity may not reuse a saved layer number.
    std::size_t cursor = 12;
    for (int i = 0; i < 3; ++i) {
        std::uint32_t length = 0;
        for (int byte = 0; byte < 4; ++byte) {
            length |= std::uint32_t(static_cast<unsigned char>(validBytes[cursor + byte])) << (8 * byte);
        }
        cursor += 4 + length;
    }
    const auto mutateU32 = [&](std::size_t position, std::uint32_t value) {
        bytes = validBytes;
        for (int byte = 0; byte < 4; ++byte) {
            bytes[position + byte] = static_cast<char>((value >> (byte * 8)) & 255);
        }
        reject(bytes);
    };
    mutateU32(cursor + 24, 0x7ff00000); // Non-finite radius (high double word).
    bytes = validBytes;
    std::fill(bytes.begin() + static_cast<std::ptrdiff_t>(cursor + 20),
              bytes.begin() + static_cast<std::ptrdiff_t>(cursor + 28), 0);
    reject(bytes); // Zero radius.
    mutateU32(cursor + 28, 1'000'001);
    mutateU32(cursor + 40, 0x7fc00000); // Non-finite first coordinate.
    const auto firstIndex = cursor + 40 + count * 24;
    mutateU32(firstIndex, static_cast<std::uint32_t>(count));
    const auto layersOffset = firstIndex + before->GetTriangleIndices().size() * 4;
    mutateU32(layersOffset + 4, 999);
    bytes = validBytes;
    std::size_t layerCursor = layersOffset + 8;
    for (std::size_t i = 0; i < source.GetLayers().size(); ++i) {
        layerCursor += 8;
        for (int field = 0; field < 4; ++field) {
            std::uint32_t length = 0;
            for (int byte = 0; byte < 4; ++byte) {
                length |= std::uint32_t(static_cast<unsigned char>(bytes[layerCursor + byte])) << (8 * byte);
            }
            layerCursor += 4 + length;
        }
        if (i == 0) {
            mutateU32(layerCursor + 4, 0x7fc00000); // NaN opacity.
            mutateU32(layerCursor + 4, 0x40000000); // Opacity above one.
            bytes = validBytes;
        }
        // Legacy formats have neither opacity nor the Custom blend mode.
        if (source.GetLayers()[i]->GetBlendMode() == LayerBlendMode::Custom) {
            std::fill(bytes.begin() + static_cast<std::ptrdiff_t>(layerCursor),
                      bytes.begin() + static_cast<std::ptrdiff_t>(layerCursor + 4), 0);
        }
        bytes.erase(bytes.begin() + static_cast<std::ptrdiff_t>(layerCursor + 4),
                    bytes.begin() + static_cast<std::ptrdiff_t>(layerCursor + 8));
        const auto identityPosition = layerCursor + 12 + count * sizeof(float) + count;
        bytes.erase(bytes.begin() + static_cast<std::ptrdiff_t>(identityPosition),
                    bytes.begin() + static_cast<std::ptrdiff_t>(identityPosition + 8));
        layerCursor += 12 + count * sizeof(float) + count;
    }
    bytes.erase(bytes.end() - static_cast<std::ptrdiff_t>(32 + extentFooterSize), bytes.end());
    bytes[8] = 3;
    const auto legacyV3 = temporary.path / "legacy-v3.oswald";
    {
        std::ofstream output(legacyV3, std::ios::binary);
        output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
    const auto legacyV3Grid = ProjectFile::Load(legacyV3);
    check(legacyV3Grid->GetLayers()[1]->GetOpacity() == 1.0F &&
              !legacyV3Grid->GetLayers()[1]->HasData(0),
          "Version 3 project did not default opacity or preserve validity.");
    layerCursor = layersOffset + 8;
    for (std::size_t i = 0; i < source.GetLayers().size(); ++i) {
        layerCursor += 8;
        for (int field = 0; field < 4; ++field) {
            std::uint32_t length = 0;
            for (int byte = 0; byte < 4; ++byte) {
                length |= std::uint32_t(static_cast<unsigned char>(bytes[layerCursor + byte])) << (8 * byte);
            }
            layerCursor += 4 + length;
        }
        layerCursor += 12 + count * sizeof(float);
        bytes.erase(bytes.begin() + static_cast<std::ptrdiff_t>(layerCursor),
                    bytes.begin() + static_cast<std::ptrdiff_t>(layerCursor + count));
    }
    bytes[8] = 2;
    const auto legacyV2 = temporary.path / "legacy-v2.oswald";
    {
        std::ofstream output(legacyV2, std::ios::binary);
        output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
    const auto legacyV2Grid = ProjectFile::Load(legacyV2);
    check(legacyV2Grid->GetLayers()[1]->HasData(0),
          "Version 2 project did not default validity to true.");
    bytes[8] = 1;
    bytes.erase(bytes.begin() + static_cast<std::ptrdiff_t>(cursor + 20),
                bytes.begin() + static_cast<std::ptrdiff_t>(cursor + 28));
    const auto legacy = temporary.path / "legacy.oswald";
    {
        std::ofstream output(legacy, std::ios::binary);
        output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
    const auto legacyGrid = ProjectFile::Load(legacy);
    check(legacyGrid->GetSnapshot()->GetOptions().planetRadius == 6371.0 &&
          legacyGrid->GetSnapshot()->GetTriangleIndices() == before->GetTriangleIndices(),
          "Version 1 project did not load with the default Earth radius.");
    mutateU32(layersOffset + 8, 99);
    expectFailure([&] { ProjectFile::Load(temporary.path / "missing.oswald"); });
    for (const auto& entry : std::filesystem::directory_iterator(temporary.path)) {
        check(!entry.is_directory(), "Project save leaked a temporary output directory.");
    }
    const auto revisionBeforeDelete = target.GetDocumentRevision();
    target.DeleteNamedExtent(0);
    check(target.GetNamedExtents().size() == 1 &&
              target.GetDocumentRevision() == revisionBeforeDelete + 1,
          "Deleting a named extent did not update the roster and document revision.");
    expectFailure([&] { target.DeleteNamedExtent(1); });
}

}

int main() {
    try {
        testProjects();
        std::cout << "Project file tests passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Project file test failed: " << error.what() << '\n';
        return 1;
    }
}
