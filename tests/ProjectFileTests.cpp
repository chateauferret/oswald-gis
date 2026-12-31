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
    source.SetPlanetParameters(3000.0, 1'500'000'000.0, 1.25, 27.5);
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
    const auto loadedOptions = loaded->GetSnapshot()->GetOptions();
    check(loadedOptions.planetRadius == 3000.0 &&
          loadedOptions.semiMajorAxis == 1'500'000'000.0 &&
          loadedOptions.eccentricityRatio == 1.25 &&
          loadedOptions.obliquityDegrees == 27.5,
          "Astronomical planet parameters did not survive project save/load.");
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
        bool failed = false;
        try {
            ProjectFile::Load(corrupt);
        } catch (const std::exception&) {
            failed = true;
        }
        if (!failed) {
            throw std::runtime_error("Corrupt project unexpectedly loaded (" +
                                     std::to_string(bytes.size()) + " bytes).");
        }
    };

    for (const std::size_t size : {0U, 7U, 12U, 80U}) {
        reject(std::vector<char>(validBytes.begin(), validBytes.begin() + size));
    }
    reject(std::vector<char>(validBytes.begin(), validBytes.end() - 1));

    auto bytes = validBytes;
    bytes[0] = 'X';
    reject(bytes);
    bytes = validBytes;
    bytes[8] = 8;
    reject(bytes);
    bytes = validBytes;
    bytes.push_back('X');
    reject(bytes);

    std::size_t cursor = 12;
    for (int i = 0; i < 3; ++i) {
        std::uint32_t length = 0;
        for (int byte = 0; byte < 4; ++byte) {
            length |= std::uint32_t(static_cast<unsigned char>(validBytes[cursor + byte])) << (8 * byte);
        }
        cursor += 4 + length;
    }

    const auto mutateU32 = [&](std::size_t position, std::uint32_t value) {
        if (position + 4 > validBytes.size()) {
            throw std::runtime_error("Version 7 corruption fixture position is out of bounds.");
        }
        bytes = validBytes;
        for (int byte = 0; byte < 4; ++byte) {
            bytes[position + byte] = static_cast<char>((value >> (byte * 8)) & 255);
        }
        reject(bytes);
    };

    const auto mutateDouble = [&](std::size_t position, std::uint64_t bits) {
        if (position + 8 > validBytes.size()) {
            throw std::runtime_error("Version 7 double corruption fixture position is out of bounds.");
        }
        bytes = validBytes;
        for (int byte = 0; byte < 8; ++byte) {
            bytes[position + byte] = static_cast<char>((bits >> (byte * 8)) & 255);
        }
        reject(bytes);
    };

    // Version 7 grid options follow the metadata: point count, variability,
    // seed, relaxation, planet radius, semi-major axis, eccentricity, and obliquity.
    mutateDouble(cursor + 20, 0x0000000000000000ULL); // Zero planet radius.
    mutateDouble(cursor + 28, 0x7ff0000000000000ULL); // Non-finite semi-major axis.
    mutateDouble(cursor + 36, 0x3fe0000000000000ULL); // Eccentricity ratio 0.5.
    mutateDouble(cursor + 44, 0x7ff0000000000000ULL); // Non-finite obliquity.

    mutateU32(cursor + 64, 0x7fc00000); // Non-finite first vertex coordinate.
    const auto firstIndex = cursor + 64 + count * 24;
    if (firstIndex + 4 <= validBytes.size()) {
        mutateU32(firstIndex + 4, 999);
    }

    bytes = validBytes;
    // Obsolete pre-version-1 legacy fixture block.
    #if 0
    std::size_t layerCursor = firstIndex + 8;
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
    #endif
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
