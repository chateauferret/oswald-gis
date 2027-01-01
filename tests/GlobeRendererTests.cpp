#include "ComputeContext.hpp"
#include "BrushScriptFile.hpp"
#include "ElevationRaster.hpp"
#include "Filter.hpp"
#include "GlobeRenderer.hpp"
#include "SelectionTool.hpp"

#include <GLFW/glfw3.h>
#include <glm/gtc/matrix_transform.hpp>

#include <array>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {

void check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

template <class Function>
void expectFailure(Function function) {
    try {
        function();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error("Expected an explicit failure.");
}

struct TemporaryDirectory {
    std::filesystem::path path = std::filesystem::temp_directory_path() /
        ("oswald-view-test-" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    TemporaryDirectory() { std::filesystem::create_directory(path); }
    ~TemporaryDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
        if (error) {
            std::cerr << "Test cleanup failed: " << error.message() << '\n';
        }
    }
    std::filesystem::path write(const char* name, std::string_view contents) const {
        const auto file = path / name;
        std::ofstream output(file);
        output << contents;
        output.close();
        check(static_cast<bool>(output), "Failed to write test fixture.");
        return file;
    }
};

const std::filesystem::path resources(OSWALD_RESOURCE_DIR);

void testColorMap() {
    const auto map = ColorMap::Load(resources / "assets/colormaps/default.map");
        check(map.IsInterpolated(),
            "Legacy colour maps must default to interpolated rendering.");
        check(map.GetStops().size() == 6,
          "Default map has incorrect stops.");
        check(map.GetStops()[0] == glm::vec4(-32767, .02F, .08F, .25F),
            "Default minimum-elevation colour changed.");
        check(map.GetStops()[3] == glm::vec4(13106.8F, .72F, .68F, .42F),
            "Default intermediate colour changed.");
    TemporaryDirectory temporary;
    const auto comments = ColorMap::Load(temporary.write("comments.map",
          " # comment\n-32767 1.0 0 0\n-100.5 0 1.0 0\n\n"
          "2500 0 0 1.0\n+32767 1.0 1 1 # endpoint\n"));
        check(comments.GetStops().size() == 4 && comments.GetStops()[1].x == -100.5F &&
            comments.GetStops()[2].x == 2500.0F && comments.GetStops()[3].w == 1.0F,
            "Signed elevations or comments parsed incorrectly.");
    expectFailure([&] { ColorMap::Load(temporary.path / "missing.map"); });
    const auto encodings = ColorMap::Load(temporary.write("encodings.map",
        "\t# standalone comment\r\n"
        "-32767\t0000FF# pure blue\r\n"
        "-100\v255\t128\f0 # decimal bytes\n"
        "0 0.0\t5e-1 1.0 # normalized floats\n"
        "100\tabcdef # lowercase hex\n"
        "200 808080 # digit-only hex is unambiguous\n"
        "300 0 1 0 # integer one means one byte\n"
        "+32767 FFFFFF # white\n"));
    check(encodings.GetStops()[0] == glm::vec4(-32767, 0, 0, 1) &&
          encodings.GetStops()[1] == glm::vec4(-100, 1, 128.0F / 255.0F, 0) &&
          encodings.GetStops()[2] == glm::vec4(0, 0, .5F, 1) &&
          encodings.GetStops()[3] == glm::vec4(100, 171.0F / 255.0F,
                                             205.0F / 255.0F, 239.0F / 255.0F) &&
          encodings.GetStops()[4] == glm::vec4(200, glm::vec3(128.0F / 255.0F)) &&
          encodings.GetStops()[5] == glm::vec4(300, 0, 1.0F / 255.0F, 0) &&
          encodings.GetStops()[6] == glm::vec4(32767, 1, 1, 1),
          "RGB encodings, whitespace or trailing comments parsed incorrectly.");
    check(encodings.IsOpaque() && encodings.SampleAlpha(0) == 1.0F,
          "Legacy RGB maps must default to opaque.");
    const auto packed = map.PackRgbaStops();
    check(packed.size() == map.GetStops().size() * 2, "Opaque map gained unexpected breakpoints.");
    for (std::size_t i = 0; i < map.GetStops().size(); ++i) {
        check(packed[2 * i] == map.GetStops()[i] && packed[2 * i + 1].x == 1.0F,
              "Packing changed an original opaque colour-map stop.");
    }
    const auto alphaMap = ColorMap::Load(temporary.write("alpha.map",
        "-32767 FF000080\n0 0.0 1.0 0.0 0.25\n32767 0 0 255 255\n"));
    check(std::abs(alphaMap.SampleAlpha(-32767) - 128.0F / 255.0F) < 1e-6F &&
          alphaMap.SampleAlpha(0) == 0.25F && alphaMap.SampleAlpha(32767) == 1.0F,
          "Inline alpha encodings were not loaded.");
    const auto independent = ColorMap::Load(temporary.write("independent.map",
        "-32767 FF0000\n32767 0000FF\nalpha -10000 0.2\nalpha 10000 0.8\n"));
    check(independent.GetStops().size() == 2 && independent.GetAlphaStops().size() == 2 &&
          std::abs(independent.SampleAlpha(0) - 0.5F) < 1e-6F &&
          independent.SampleAlpha(-32767) == 0.2F && independent.SampleAlpha(32767) == 0.8F,
          "Independent alpha markers were not interpolated or clamped.");
        const auto discrete = ColorMap::Create(
          {{-32767, 1, 0, 0}, {0, 0, 1, 0}, {32767, 0, 0, 1}},
          {{-32767, 1}, {32767, 0.5F}}, false);
        check(!discrete.IsInterpolated() && discrete.Sample(-1.0F) == glm::vec3(1, 0, 0) &&
            discrete.Sample(0.0F) == glm::vec3(0, 1, 0) &&
            discrete.Sample(32767.0F) == glm::vec3(0, 0, 1) &&
            discrete.SampleAlpha(0.0F) == 0.75F && discrete.PackRgbaStops()[1].y == 0.0F,
            "Non-interpolated maps did not preserve discrete RGB and continuous alpha values.");
        discrete.Save(temporary.path / "discrete.map");
        const auto discreteRoundtrip = ColorMap::Load(temporary.path / "discrete.map");
        check(!discreteRoundtrip.IsInterpolated() &&
            discreteRoundtrip.Sample(100.0F) == glm::vec3(0, 1, 0),
            "Saving did not preserve the discrete interpolation setting.");
    independent.Save(temporary.path / "roundtrip.map");
    const auto roundtrip = ColorMap::Load(temporary.path / "roundtrip.map");
    check(roundtrip.GetStops().size() == 2 && roundtrip.GetStops()[0] == independent.GetStops()[0] &&
          roundtrip.GetAlphaStops().size() == 2 && roundtrip.GetAlphaStops()[0] == independent.GetAlphaStops()[0],
          "Saving did not preserve RGB and independent alpha stops.");
    const std::vector<glm::vec4> validStops{{-32767, 0, 0, 0}, {32767, 1, 1, 1}};
    expectFailure([&] { ColorMap::Create(validStops, {{NAN, 1.0F}, {0, 0.5F}}); });
    expectFailure([&] { ColorMap::Create(validStops, {{0, NAN}}); });
    expectFailure([&] { ColorMap::Create(validStops, {{0, 0.2F}, {0, 0.8F}}); });
    for (const auto invalid : {
             "", "-32767 0 0 0\n", "0 0 0 0\n1 1 1 1\n",
             "[ocean]\n", "[land]\n", "[unknown]\n", "-32767 0 0 0 extra\n",
             "-32767 0 0\n", "-32767 2.0 0 0\n", "-32767 0 -0.1 0\n",
             "-32767 256 0 0\n", "-32767 -1 0 0\n", "-32767 1.0 255 0\n",
             "-32767 FF 00 00\n", "-32767 0xFF 0 0\n",
             "-32767 FFFFF\n", "-32767 FFFFFFF\n", "-32767 GG0000\n",
             "-32767 0x0000FF\n", "-32767 0000FF extra\n", "-32767\n",
             "-32767 0 0 1.1\n", "-32767 nan 0 0\n", "-32767 0 inf 0\n",
             "-32767 0.0 0 0 1.1\n32767 FFFFFF\n",
             "interpolate maybe\n-32767 FFFFFF\n32767 000000\n",
             "interpolate true\ninterpolate false\n-32767 FFFFFF\n32767 000000\n",
             "-32767 FFFFFF\n32767 FFFFFF\nalpha 0 -0.1\n",
             "-32767 FFFFFF\n32767 FFFFFF\nalpha 1 0.5\nalpha 0 0.5\n",
             "-32767 FFFFFFFF\n32767 FFFFFF\nalpha 0 0.5\n",
             "nan 0 0 0\n", "inf 0 0 0\n", "-32768 0 0 0\n", "32768 0 0 0\n",
             "-32767 0 0 0\n0 0 0 0\n0 1 1 1\n32767 1 1 1\n",
             "-32767 0 0 0\n100 0 0 0\n-100 1 1 1\n32767 1 1 1\n",
             "-32766 0 0 0\n32767 1 1 1\n",
             "-32767 0 0 0\n32766 1 1 1\n"}) {
        expectFailure([&] { ColorMap::Load(temporary.write("invalid.map", invalid)); });
    }
}

struct GlfwSession {
    GlfwSession() {
        glfwSetErrorCallback([](int code, const char* message) {
            std::cerr << "GLFW " << code << ": " << message << '\n';
        });
        if (!glfwInit()) {
            throw std::runtime_error("GPU test requires a working display and GLFW.");
        }
    }
    ~GlfwSession() { glfwTerminate(); }
};

std::array<unsigned char, 3> pixel(int x, int y) {
    std::array<unsigned char, 3> result{};
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(x, y, 1, 1, GL_RGB, GL_UNSIGNED_BYTE, result.data());
    check(glGetError() == GL_NO_ERROR, "Pixel read failed.");
    return result;
}

std::array<unsigned char, 3> palettePixel(int width, int height) {
    return pixel(width / 2 + 6, height / 2 + 6);
}

void clear() {
    glClearColor(0.06F, 0.08F, 0.12F, 1.0F);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

glm::vec3 expectedColor(float elevation) {
    const std::array stops{
        glm::vec4(-32767, .02F, .08F, .25F), glm::vec4(-1, .15F, .55F, .65F),
        glm::vec4(0, .18F, .48F, .18F), glm::vec4(13106.8F, .72F, .68F, .42F),
        glm::vec4(26213.6F, .45F, .38F, .30F), glm::vec4(32767, .95F, .95F, .98F)};
    const float t = glm::clamp(elevation, stops.front().x, stops.back().x);
    for (std::size_t i = 1; i < stops.size(); ++i) {
        if (t <= stops[i].x) {
            const auto& low = stops[i - 1];
            const auto& high = stops[i];
            return glm::mix(glm::vec3(low.y, low.z, low.w),
                            glm::vec3(high.y, high.z, high.w),
                            (t - low.x) / (high.x - low.x));
        }
    }
    throw std::logic_error("Expected colour lookup failed.");
}

void testComputeInfrastructure(const std::filesystem::path& shaderDirectory,
                               const std::filesystem::path& temporaryDirectory) {
    GridOptions options;
    options.pointCount = GridOptions::minimumSupportedPointCount;
    SphericalGrid grid(options);
    const auto snapshot = grid.GetSnapshot();

    ComputeContext compute;
    auto& mesh = compute.MeshFor(snapshot);
    check(&mesh == &compute.MeshFor(snapshot),
          "Compute context did not reuse the cached GPU mesh.");
    check(mesh.VertexCount() == snapshot->GetVertices().size() &&
          mesh.DirectedEdgeCount() == snapshot->GetHalfEdges().size(),
          "GPU mesh dimensions did not match the grid snapshot.");

    // The GPU noise library is kept for future grid fills; brushes run on the CPU.
    const auto noiseLibrary = (shaderDirectory / "noise.glsl").string();
    std::ofstream(temporaryDirectory / "noise_probe.comp")
        << "#version 450 core\n#include \"" << noiseLibrary << "\"\n"
        << "layout(local_size_x = 256) in;\n"
           "layout(std430, binding = 3) writeonly buffer Result { float result[]; };\n"
           "layout(std430, binding = 4) readonly buffer Positions { vec4 positions[]; };\n"
           "uniform uint uVertexCount;\n"
           "void main() {\n"
           "    uint vertex = gl_GlobalInvocationID.x;\n"
           "    if (vertex >= uVertexCount) return;\n"
           "    vec3 p = positions[vertex].xyz * 3.0;\n"
           "    float values[9] = float[9](simplex(p.x, p.y, p.z), valuenoise(p.x, p.y, p.z),\n"
           "        fbm(p.x, p.y, p.z, 1.0, 2.0, 0.5, 4), valuefbm(p.x, p.y, p.z, 1.0, 2.0, 0.5, 3),\n"
           "        billow(p.x, p.y, p.z, 1.0, 2.0, 0.5, 2), ridged(p.x, p.y, p.z, 1.0, 2.0, 0.5, 2),\n"
           "        spectral(p.x, p.y, p.z, 4.0, 2.0, 16.0), warp_x(p.x, p.y, p.z, 4.0, 1.25, 2.0, 0.5, 3),\n"
           "        warp_y(p.x, p.y, p.z, 4.0, 1.25, 2.0, 0.5, 3) + warp_z(p.x, p.y, p.z, 4.0, 1.25, 2.0, 0.5, 3));\n"
           "    for (int i = 0; i < 9; ++i) result[vertex * 9u + uint(i)] = values[i];\n"
           "}\n";
    const GLuint noiseProgram = compute.LoadProgram(temporaryDirectory / "noise_probe.comp");
    const std::size_t noiseCount = mesh.VertexCount() * 9;
    const GLuint noiseResult = compute.Scratch(noiseCount, 7);
    const auto evaluateNoise = [&](std::uint32_t seed) {
        glProgramUniform1ui(noiseProgram, glGetUniformLocation(noiseProgram, "uVertexCount"),
                            static_cast<GLuint>(mesh.VertexCount()));
        glProgramUniform1ui(noiseProgram, glGetUniformLocation(noiseProgram, "uNoiseSeed"), seed);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, noiseResult);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 4, mesh.Positions());
        compute.Dispatch1D(noiseProgram, mesh.VertexCount());
        return compute.Readback(noiseResult, noiseCount);
    };
    const auto noiseValues = evaluateNoise(42);
    for (std::size_t i = 0; i < noiseValues.size(); ++i) {
        const bool warped = i % 9 >= 7;
        check(std::isfinite(noiseValues[i]) && (warped || std::abs(noiseValues[i]) <= 1.0F + 1.0e-5F),
              "GLSL noise library returned a non-finite or out-of-range value.");
    }
    check(std::any_of(noiseValues.begin(), noiseValues.end(), [](float value) { return value != 0.0F; }),
          "GLSL noise library returned only zeros.");
    check(evaluateNoise(42) == noiseValues, "GLSL noise was not deterministic for a seed.");
    check(evaluateNoise(7) != noiseValues, "GLSL noise ignored the seed.");
    std::ofstream(temporaryDirectory / "bad_include.comp") << "#version 450 core\n#include noise.glsl\n";
    expectFailure([&] { compute.LoadProgram(temporaryDirectory / "bad_include.comp"); });
    std::ofstream(temporaryDirectory / "missing_include.comp")
        << "#version 450 core\n#include \"missing.glsl\"\n";
    expectFailure([&] { compute.LoadProgram(temporaryDirectory / "missing_include.comp"); });

    const auto brushLibrary = BrushScriptLibrary::Scan(OSWALD_BRUSH_SCRIPT_DIR);
    check(brushLibrary.errors.empty() && brushLibrary.entries.size() == 10,
          "Every shipped brush must load successfully.");

    std::vector<std::uint32_t> offsets(mesh.VertexCount() + 1);
    std::vector<std::uint32_t> neighbors(mesh.DirectedEdgeCount());
    std::vector<float> distances(mesh.DirectedEdgeCount());
    std::vector<double> preciseDistances(mesh.DirectedEdgeCount());
    glGetNamedBufferSubData(mesh.NeighborOffsets(), 0,
        static_cast<GLsizeiptr>(offsets.size() * sizeof(offsets[0])), offsets.data());
    glGetNamedBufferSubData(mesh.Neighbors(), 0,
        static_cast<GLsizeiptr>(neighbors.size() * sizeof(neighbors[0])), neighbors.data());
    glGetNamedBufferSubData(mesh.EdgeDistancesKm(), 0,
        static_cast<GLsizeiptr>(distances.size() * sizeof(distances[0])), distances.data());
    glGetNamedBufferSubData(mesh.PreciseEdgeDistancesKm(), 0,
        static_cast<GLsizeiptr>(preciseDistances.size() * sizeof(preciseDistances[0])),
        preciseDistances.data());
    check(glGetError() == GL_NO_ERROR, "GPU mesh readback failed.");
    check(offsets.front() == 0 && offsets.back() == neighbors.size(),
          "GPU mesh CSR offsets did not cover all directed edges.");

    const double radiusKm = snapshot->GetOptions().planetRadius;
    for (std::size_t vertex = 0; vertex < mesh.VertexCount(); ++vertex) {
        const auto from = glm::normalize(glm::dvec3(snapshot->GetVertices()[vertex].position));
        for (std::size_t edge = offsets[vertex]; edge < offsets[vertex + 1]; ++edge) {
            check(neighbors[edge] < mesh.VertexCount() && std::isfinite(distances[edge]),
                  "GPU mesh contains an invalid neighbor or edge distance.");
            const auto to = glm::normalize(glm::dvec3(
                snapshot->GetVertices()[neighbors[edge]].position));
            const double expected = radiusKm * std::acos(
                std::clamp(glm::dot(from, to), -1.0, 1.0));
            check(std::abs(static_cast<double>(distances[edge]) - expected) < 1e-3,
                  "GPU edge distance exceeded the CPU precision tolerance.");
            check(std::abs(preciseDistances[edge] - expected) < 1e-10,
                  "GPU glacial edge distance exceeded the CPU double-precision tolerance.");
        }
    }

    const auto shader = temporaryDirectory / "compute_test.comp";
    {
        std::ofstream output(shader);
        output << "#version 450 core\n"
                  "layout(local_size_x = 256) in;\n"
                  "layout(std430, binding = 0) readonly buffer Source { float source[]; };\n"
                  "layout(std430, binding = 1) writeonly buffer Target { float target[]; };\n"
                  "layout(std430, binding = 2) buffer Error { uint code; uint index; };\n"
                  "uniform uint count;\n"
                  "void main() {\n"
                  "  uint i = gl_GlobalInvocationID.x;\n"
                  "  if (i >= count) return;\n"
                  "  float value = source[i];\n"
                  "  if (isnan(value) || isinf(value)) {\n"
                  "    if (atomicCompSwap(code, 0u, 1u) == 0u) index = i;\n"
                  "    return;\n"
                  "  }\n"
                  "  target[i] = value + 0.125;\n"
                  "}\n";
        output.close();
        check(static_cast<bool>(output), "Failed to write compute test shader.");
    }
    const GLuint program = compute.LoadProgram(shader);
    constexpr std::size_t count = 513;
    const GLuint sourceBuffer = compute.Scratch(count, 0);
    const GLuint targetBuffer = compute.Scratch(count, 1);
    std::vector<float> source(count);
    for (std::size_t i = 0; i < count; ++i) {
        source[i] = static_cast<float>(i) / 7.0F;
    }
    glNamedBufferSubData(sourceBuffer, 0,
        static_cast<GLsizeiptr>(source.size() * sizeof(source[0])), source.data());
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, sourceBuffer);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, targetBuffer);
    glProgramUniform1ui(program, glGetUniformLocation(program, "count"),
                        static_cast<GLuint>(count));
    compute.ClearErrors();
    compute.Dispatch1D(program, count);
    check(!compute.CheckErrors(), "Valid compute dispatch unexpectedly set an error flag.");
    const auto result = compute.Readback(targetBuffer, count);
    for (std::size_t i = 0; i < count; ++i) {
        check(std::abs(result[i] - (source[i] + 0.125F)) <= 1e-3F,
              "GPU compute output exceeded the CPU comparison tolerance.");
    }

    source[17] = std::numeric_limits<float>::infinity();
    glNamedBufferSubData(sourceBuffer, 0,
        static_cast<GLsizeiptr>(source.size() * sizeof(source[0])), source.data());
    compute.ClearErrors();
    compute.Dispatch1D(program, count);
    const auto error = compute.CheckErrors();
    check(error && error->code == ComputeError::Code::NonFinite && error->index == 17,
          "GPU compute error flag did not report the non-finite value and vertex.");
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, 0);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, 0);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, ComputeContext::errorBufferBinding, 0);

    std::vector<float> elevations(mesh.VertexCount());
    for (std::size_t i = 0; i < elevations.size(); ++i) {
        const auto position = snapshot->GetVertices()[i].position;
        elevations[i] = 1000.0F + 700.0F * position.x + 250.0F * position.y;
    }
    const auto terrain = std::make_shared<SphericalGridSnapshot>(*snapshot, elevations);
    auto verifyFilter = [&](const Filter& filter, const char* name) {
        const auto verifySnapshot = [&](const auto& testSnapshot) {
            const auto expected = filter.Apply(*testSnapshot, elevations);
            const auto actual = compute.ApplyFilter(
                filter, testSnapshot, elevations, shaderDirectory);
            check(actual.size() == expected.size(),
                  "GPU filter returned an incorrect result size.");
            float maximumDifference = 0.0F;
            std::size_t maximumDifferenceIndex = 0;
            for (std::size_t i = 0; i < expected.size(); ++i) {
                const float difference = std::abs(actual[i] - expected[i]);
                if (difference > maximumDifference) {
                    maximumDifference = difference;
                    maximumDifferenceIndex = i;
                }
            }
            check(maximumDifference <= 1e-3F,
                  (std::string("GPU filter exceeded its comparison tolerance: ") + name +
                   " difference=" + std::to_string(maximumDifference) +
                   " vertex=" + std::to_string(maximumDifferenceIndex) +
                   " expected=" + std::to_string(expected[maximumDifferenceIndex]) +
                   " actual=" + std::to_string(actual[maximumDifferenceIndex]) +
                   " selected=" + std::to_string(testSnapshot->HasSelection())).c_str());
        };
        verifySnapshot(terrain);
        std::vector<float> selectionWeights(elevations.size());
        for (std::size_t i = 0; i < selectionWeights.size(); ++i) {
            selectionWeights[i] = static_cast<float>(i % 5) * 0.25F;
        }
        const auto selectedTerrain = std::make_shared<SphericalGridSnapshot>(
            *terrain, elevations, selectionWeights, true);
        verifySnapshot(selectedTerrain);
    };

    FillFilter fill;
    fill.SetSettings({FillOperation::Raise, 23.5F});
    verifyFilter(fill, "Fill");
    PrecipitonFilter precipiton;
    precipiton.SetSettings({0.025});
    verifyFilter(precipiton, "Precipiton");
    ThermalWeatheringFilter thermal;
    thermal.SetSettings({15.0});
    verifyFilter(thermal, "Thermal weathering");
    CratonicGroovingFilter grooving;
    grooving.SetSettings({glm::dvec3(0.3, 0.7, -0.2), 0.35, 0.8, 0.02});
    verifyFilter(grooving, "Cratonic grooving");
    CratonicScourFilter scour;
    scour.SetSettings({glm::dvec3(-0.2, 0.8, 0.4), 0.3, 0.015, 0.08, 150.0, 0.002});
    verifyFilter(scour, "Cratonic scour");
    GlacialErosionFilter glacial;
    GlacialErosionSettings glacialSettings;
    glacialSettings.equilibriumLineAltitude = 1200.0;
    glacialSettings.elaLatitudeGradient = 8.0;
    glacialSettings.accumulationRate = 0.015;
    glacialSettings.ablationRate = 0.025;
    glacialSettings.initialIceThickness = 20.0;
    glacialSettings.durationYears = 3.0;
    glacialSettings.glacialErodibility = 0.0002;
    glacialSettings.iceViscosityFactor = 0.003;
    glacialSettings.thicknessExponent = 1.0;
    glacialSettings.velocityExponent = 2.0;
    glacialSettings.troughHalfWidth = 1500.0;
    glacial.SetSettings(glacialSettings);
    auto glacialStaticLoad = glacialSettings;
    glacialStaticLoad.durationYears = 0.0;
    glacialStaticLoad.glacialErodibility = 0.0;
    glacial.SetSettings(glacialStaticLoad);
    verifyFilter(glacial, "Glacial static load");
    auto glacialLoadOnly = glacialSettings;
    glacialLoadOnly.glacialErodibility = 0.0;
    glacial.SetSettings(glacialLoadOnly);
    verifyFilter(glacial, "Glacial loading");
    auto glacialFractional = glacialSettings;
    glacialFractional.thicknessExponent = 1.3;
    glacialFractional.velocityExponent = 1.7;
    glacial.SetSettings(glacialFractional);
    verifyFilter(glacial, "Glacial fractional exponents");
    glacial.SetSettings(glacialSettings);
    verifyFilter(glacial, "Glacial erosion");
    FillBasinsFilter basins;
    InciseFlowFilter incise;
    for (const Filter* filter : std::array<const Filter*, 2>{&basins, &incise}) {
        check(compute.ApplyFilter(*filter, terrain, elevations, shaderDirectory) ==
              filter->Apply(*terrain, elevations),
              "CPU-only filter failed with GPU computation selected.");
    }
    const std::vector<std::uint8_t> mask = [&] {
        std::vector<std::uint8_t> result(elevations.size(), 1);
        for (std::size_t i = 0; i < result.size(); i += 4) result[i] = 0;
        return result;
    }();
    for (const Filter* filter : std::array<const Filter*, 8>{
             &fill, &basins, &incise, &precipiton, &thermal, &grooving, &scour, &glacial}) {
        check(compute.ApplyFilter(*filter, terrain, elevations, shaderDirectory, mask) ==
              filter->Apply(*terrain, elevations, mask),
              "Masked GPU-preference filter did not use mask-aware processing.");
    }
    expectFailure([&] {
        compute.ApplyFilter(fill, terrain, elevations, shaderDirectory, std::span(mask).first(1));
    });
    AbsoluteMagnitudeNoiseFilter noise;
    noise.SetAmplitudeFeet(500.0F);
    const auto noisyElevations = compute.ApplyFilter(noise, terrain, elevations, shaderDirectory);
    bool noiseChangedElevation = false;
    check(noisyElevations.size() == elevations.size(),
          "GPU absolute-magnitude noise returned an incorrect result size.");
    for (std::size_t i = 0; i < noisyElevations.size(); ++i) {
        const float value = noisyElevations[i];
        check(std::isfinite(value) && value >= -32767.0F && value <= 32767.0F &&
              std::abs(value - elevations[i]) <= 152.4F + 1e-3F,
              "GPU absolute-magnitude noise exceeded its amplitude or elevation range.");
        noiseChangedElevation |= value != elevations[i];
    }
    check(noiseChangedElevation, "GPU absolute-magnitude noise did not alter any elevation.");
    auto invalidElevations = elevations;
    invalidElevations[23] = std::numeric_limits<float>::quiet_NaN();
    expectFailure([&] {
        compute.ApplyFilter(fill, terrain, invalidElevations, shaderDirectory);
    });

    const auto weights = std::vector<float>(elevations.size(), 0.0F);
    const auto selectedByValue = compute.ApplySelection(
        SelectionComputeOperation::ByValue, terrain, weights,
        500.0, 1200.0, 35.0, shaderDirectory);
    const auto expectedSelection = SelectByValue(*terrain, 500.0, 1200.0, 35.0);
    for (std::size_t i = 0; i < selectedByValue.size(); ++i) {
        check(std::abs(selectedByValue[i] - expectedSelection[i]) <= 1e-3F,
              "GPU value selection exceeded the 1e-3 tolerance.");
    }
    auto activeTerrain = std::make_shared<SphericalGridSnapshot>(
        *terrain, elevations, std::vector<float>(elevations.size(), 0.25F), true);
    const auto activeWeights = std::vector<float>(elevations.size(), 0.25F);
    const auto inverted = compute.ApplySelection(
        SelectionComputeOperation::Invert, activeTerrain, activeWeights,
        0.0, 0.0, 0.0, shaderDirectory);
    const auto cleared = compute.ApplySelection(
        SelectionComputeOperation::Clear, activeTerrain, activeWeights,
        0.0, 0.0, 0.0, shaderDirectory);
    check(std::all_of(inverted.begin(), inverted.end(),
                      [](float value) { return value == 0.75F; }) &&
          std::all_of(cleared.begin(), cleared.end(),
                      [](float value) { return value == 0.0F; }),
          "GPU invert or clear selection returned an incorrect result.");
    const auto invertedInactive = compute.ApplySelection(
        SelectionComputeOperation::Invert, terrain, weights,
        0.0, 0.0, 0.0, shaderDirectory);
    check(std::all_of(invertedInactive.begin(), invertedInactive.end(),
                      [](float value) { return value == 1.0F; }),
          "GPU invert did not select all sites when no selection was active.");
    const std::array polygon{
        glm::dvec3(1.0, -0.4, -0.4), glm::dvec3(1.0, 0.4, -0.4),
        glm::dvec3(1.0, 0.4, 0.4), glm::dvec3(1.0, -0.4, 0.4)};
    const auto actualPolygon = compute.ApplyPolygonSelection(terrain, polygon, shaderDirectory);
    const auto expectedPolygon = SelectSphericalPolygon(*terrain, polygon);
    check(actualPolygon == expectedPolygon,
          "GPU polygon selection differs from the CPU winding reference.");
    const auto histogram = compute.Histogram(elevations, shaderDirectory);
    std::array<float, 32> expectedHistogram{};
    for (const float value : elevations) {
        const auto bin = static_cast<std::size_t>(std::clamp(
            (value + 32767.0F) / 65534.0F * 32.0F, 0.0F, 31.0F));
        expectedHistogram[bin] += 1.0F;
    }
    check(histogram == expectedHistogram,
          "GPU histogram bins differ from the CPU reference.");

    const auto rasterPath = temporaryDirectory / "gpu_sampling.ppm";
    {
        std::ofstream output(rasterPath, std::ios::binary);
        output << "P6\n4 2\n255\n";
        const std::array<unsigned char, 24> pixels{
            0, 0, 0, 255, 0, 0, 0, 255, 0, 255, 255, 255,
            255, 255, 255, 0, 255, 0, 255, 0, 0, 0, 0, 0};
        output.write(reinterpret_cast<const char*>(pixels.data()), pixels.size());
        output.close();
        check(static_cast<bool>(output), "Failed to write GPU raster sampling fixture.");
    }
    const auto raster = ElevationRaster::Load(rasterPath);
    const auto cpuRasterSamples = raster.SampleElevations(*terrain);
    const auto gpuRasterSamples = raster.SampleElevations(
        *terrain, compute, shaderDirectory);
    check(cpuRasterSamples.size() == gpuRasterSamples.size(),
          "GPU raster sampling returned an incorrect result size.");
    float maximumRasterDifference = 0.0F;
    std::size_t maximumRasterIndex = 0;
    for (std::size_t i = 0; i < cpuRasterSamples.size(); ++i) {
        const float difference = std::abs(cpuRasterSamples[i] - gpuRasterSamples[i]);
        if (difference > maximumRasterDifference) {
            maximumRasterDifference = difference;
            maximumRasterIndex = i;
        }
    }
    check(maximumRasterDifference <= 0.05F,
          ("GPU raster bilinear sampling exceeded its 0.05 m tolerance: " +
           std::to_string(maximumRasterDifference) + " at " +
           std::to_string(maximumRasterIndex) + " cpu=" +
           std::to_string(cpuRasterSamples[maximumRasterIndex]) + " gpu=" +
           std::to_string(gpuRasterSamples[maximumRasterIndex])).c_str());

    std::vector<float> exportSelection(elevations.size());
    for (std::size_t i = 0; i < exportSelection.size(); ++i) {
        exportSelection[i] = static_cast<float>(i % 5) * 0.25F;
    }
    const auto exportSnapshot = std::make_shared<SphericalGridSnapshot>(
        *terrain, elevations, exportSelection, true);
    const auto colorMap = ColorMap::Load(resources / "assets/colormaps/default.map");
    const auto selectionMap = ColorMap::Load(resources / "assets/colormaps/default.map");
    constexpr int exportWidth = 128;
    constexpr int exportHeight = 64;
    const auto gpuExport = compute.SampleExport(exportSnapshot, elevations, exportSelection,
        exportWidth, exportHeight, &colorMap, &selectionMap, shaderDirectory);
    check(gpuExport.elevations.size() == static_cast<std::size_t>(exportWidth * exportHeight) &&
          gpuExport.rgb.size() == gpuExport.elevations.size(),
          "GPU export returned incorrect elevation or RGB dimensions.");
    for (int y = 0; y < exportHeight; ++y) {
        const double latitude = std::acos(-1.0) *
            (0.5 - (y + 0.5) / exportHeight);
        const double radial = std::cos(latitude);
        for (int x = 0; x < exportWidth; ++x) {
            const double longitude = 2.0 * std::acos(-1.0) *
                ((x + 0.5) / exportWidth - 0.5);
            const glm::dvec3 point(radial * std::cos(longitude),
                                   radial * std::sin(longitude), std::sin(latitude));
            const auto site = exportSnapshot->FindNearest(point);
            const auto pixelIndex = static_cast<std::size_t>(y) * exportWidth + x;
            check(gpuExport.elevations[pixelIndex] == elevations[site],
                  "GPU nearest-site export differed from the CPU reference.");
            auto color = glm::mix(selectionMap.Sample(elevations[site]),
                                  colorMap.Sample(elevations[site]),
                                  exportSelection[site]);
            for (std::size_t channel = 0; channel < 3; ++channel) {
                const auto expected = static_cast<unsigned int>(
                    std::lround(std::clamp(color[static_cast<glm::length_t>(channel)],
                                           0.0F, 1.0F) * 255));
                const auto actual = (gpuExport.rgb[pixelIndex] >>
                    (16 - static_cast<unsigned int>(channel) * 8)) & 0xFFu;
                check(actual == expected,
                      "GPU export color map differed from the CPU reference.");
            }
        }
    }
    grid.SetElevations(std::vector<float>(snapshot->GetVertices().size(), -25000.0F));
    auto& exportLayer = grid.AddElevationLayer("Export", "default.map", "grayscale.map");
    grid.SetElevations(elevations);
    std::vector<std::uint8_t> layerMask(elevations.size());
    for (std::size_t i = 0; i < layerMask.size(); ++i)
        layerMask[i] = snapshot->GetVertices()[i].position.x > 0;
    exportLayer.SetValidity(layerMask);
    exportLayer.SetBlendMode(LayerBlendMode::Add);
    grid.SetSelectionWeights(exportSelection);
    for (const ColorMap* selectedMap : {static_cast<const ColorMap*>(nullptr), &colorMap}) {
        const auto cpuPath = temporaryDirectory / "layer-cpu.png";
        const auto gpuPath = temporaryDirectory / "layer-gpu.png";
        ElevationRaster::ExportLayer(cpuPath, grid, selectedMap, exportWidth, exportHeight);
        ElevationRaster::ExportLayer(gpuPath, grid, selectedMap, exportWidth, exportHeight,
                                     &compute, shaderDirectory);
        std::ifstream cpu(cpuPath, std::ios::binary);
        std::ifstream gpu(gpuPath, std::ios::binary);
        check(cpu && gpu &&
              std::vector<char>((std::istreambuf_iterator<char>(cpu)), {}) ==
              std::vector<char>((std::istreambuf_iterator<char>(gpu)), {}),
              "GPU layer export differed from the CPU values, colours, or mask.");
    }
    const auto cpu16Path = temporaryDirectory / "layer-cpu16.png";
    const auto gpu16Path = temporaryDirectory / "layer-gpu16.png";
    ElevationRaster::ExportLayer(cpu16Path, grid, nullptr, exportWidth, exportHeight, nullptr, {},
                                 ElevationRaster::LayerBitDepth::Grayscale16);
    ElevationRaster::ExportLayer(gpu16Path, grid, nullptr, exportWidth, exportHeight, &compute,
                                 shaderDirectory, ElevationRaster::LayerBitDepth::Grayscale16);
    std::ifstream cpu16(cpu16Path, std::ios::binary);
    std::ifstream gpu16(gpu16Path, std::ios::binary);
    check(cpu16 && gpu16 &&
          std::vector<char>((std::istreambuf_iterator<char>(cpu16)), {}) ==
          std::vector<char>((std::istreambuf_iterator<char>(gpu16)), {}),
          "GPU 16-bit layer export differs from the CPU export.");
}

void testMaskedLayerColorMaps(int width, int height, const TemporaryDirectory& temporary,
                              GlobeRenderer::GlobeShader shader) {
    const auto red = ColorMap::Load(temporary.write("mask-red.map",
        "-32767 1.0 0.0 0.0\n32767 1.0 0.0 0.0\n"));
    const auto green = ColorMap::Load(temporary.write("mask-green.map",
        "-32767 0.0 1.0 0.0\n32767 0.0 1.0 0.0\n"));
    const auto blue = ColorMap::Load(temporary.write("mask-blue.map",
        "-32767 0.0 0.0 1.0\n32767 0.0 0.0 1.0\n"));
    const auto cyan = ColorMap::Load(temporary.write("mask-cyan.map",
        "-32767 0.0 1.0 1.0\n32767 0.0 1.0 1.0\n"));
    const auto magenta = ColorMap::Load(temporary.write("mask-magenta.map",
        "-32767 1.0 0.0 1.0\n32767 1.0 0.0 1.0\n"));
    const auto yellow = ColorMap::Load(temporary.write("mask-yellow.map",
        "-32767 1.0 1.0 0.0\n32767 1.0 1.0 0.0\n"));
    const auto terrainMap = ColorMap::Load(resources / "assets/colormaps/default.map");
    const auto grayscaleMap = ColorMap::Load(resources / "assets/colormaps/grayscale.map");

    SphericalGrid grid({1000, 0.0, 42});
    const auto snapshot = grid.GetSnapshot();
    const auto count = snapshot->GetVertices().size();
    ElevationLayer base("Base", "base", "base", std::vector<float>(count, 0.0F));
    ElevationLayer middle("Middle", "middle", "middle", std::vector<float>(count, 0.0F));
    ElevationLayer top("Top", "top", "top", std::vector<float>(count, 0.0F));
    ElevationLayer lowerTerrain("Lower", "default", "default", std::vector<float>(count, 1000.0F));
    ElevationLayer upperTerrain("Upper", "gray", "gray", std::vector<float>(count, 10000.0F));
    ElevationLayer blendedTerrain("Reference", "gray", "gray", std::vector<float>(count, 11000.0F));
    const std::vector<std::uint8_t> full(count, 1);
    std::vector<std::uint8_t> middleMask(count), topMask(count);
    for (std::size_t i = 0; i < count; ++i) {
        const auto x = snapshot->GetVertices()[i].position.x;
        middleMask[i] = x > -0.35F;
        topMask[i] = x > 0.35F;
    }

    GlobeRenderer renderer(resources / "shaders", shader);
    renderer.UploadGrid(*snapshot);
    renderer.SetGraticuleEnabled(false);
    auto vertices = snapshot->GetVertices();
    const std::array<int, 3> sampleX{width / 2 - 55, width / 2, width / 2 + 55};
    const int sampleY = height / 2 + 12;
    const auto near = [](const auto& a, const auto& b) {
        for (std::size_t i = 0; i < a.size(); ++i) {
            if (std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i])) > 2) return false;
        }
        return true;
    };
    for (const bool equirectangular : {false, true}) {
        renderer.SetEquirectangular(equirectangular);
        for (const auto& [active, selection] : std::array{
                 std::pair{false, 0.0F}, std::pair{true, 0.0F},
                 std::pair{true, 0.5F}, std::pair{true, 1.0F}}) {
            for (auto& vertex : vertices) vertex.selectionWeight = selection;
            renderer.UpdateSelection(vertices, active);
            middle.SetValidity(full);
            top.SetValidity(full);
            std::array<std::array<unsigned char, 3>, 3> reference;
            const std::array<const ColorMap*, 3> colors{&red, &green, &blue};
            const std::array<const ColorMap*, 3> selections{&cyan, &magenta, &yellow};
            for (std::size_t i = 0; i < reference.size(); ++i) {
                renderer.SetLayerStack({GlobeRenderLayer(base, *colors[i], *selections[i])});
                clear();
                renderer.Draw(width, height);
                reference[i] = pixel(sampleX[i], sampleY);
            }
            top.SetValidity(std::vector<std::uint8_t>(count, 0));
            const std::vector<GlobeRenderLayer> previewStack{
                GlobeRenderLayer(top, blue, yellow), GlobeRenderLayer(base, red, cyan)};
            renderer.SetLayerStack(previewStack);
            renderer.PreviewLayerValidity(top, full);
            renderer.SetLayerStack(previewStack);
            clear();
            renderer.Draw(width, height);
            check(!top.HasAnyData() && near(pixel(sampleX[2], sampleY), reference[2]),
                  "Validity preview did not display an empty layer without changing the model.");
            renderer.ClearLayerValidityPreview();
            clear();
            renderer.Draw(width, height);
            check(near(pixel(sampleX[0], sampleY), reference[0]),
                  "Clearing validity preview did not reveal the original layer.");
            middle.SetValidity(middleMask);
            top.SetValidity(topMask);
            renderer.SetLayerStack({
                GlobeRenderLayer(top, blue, yellow),
                GlobeRenderLayer(middle, green, magenta),
                GlobeRenderLayer(base, red, cyan)
            });
            clear();
            renderer.Draw(width, height);
            for (std::size_t i = 0; i < reference.size(); ++i) {
                check(near(pixel(sampleX[i], sampleY), reference[i]),
                      "Partial coverage used the wrong layer or selection colour map.");
            }
            top.SetVisible(false);
            clear();
            renderer.Draw(width, height);
            const auto lowerAtTop = pixel(sampleX[2], sampleY);
            top.SetVisible(true);
            top.SetOpacity(0.5F);
            clear();
            renderer.Draw(width, height);
            const auto halfTop = pixel(sampleX[2], sampleY);
            for (std::size_t channel = 0; channel < halfTop.size(); ++channel) {
                check(std::abs(halfTop[channel] -
                               (lowerAtTop[channel] + reference[2][channel]) * 0.5F) <= 2,
                      "Masked translucent layer did not blend its mapped colour.");
            }
            top.SetOpacity(1.0F);
            clear();
            renderer.Draw(width, height);
            if (!active) {
                bool redGreenTransition = false;
                bool greenBlueTransition = false;
                for (int x = sampleX.front(); x <= sampleX.back(); ++x) {
                    const auto color = pixel(x, sampleY);
                    redGreenTransition |= color[0] > 30 && color[1] > 30 && color[2] < 15;
                    greenBlueTransition |= color[1] > 30 && color[2] > 30 && color[0] < 15;
                }
                check(redGreenTransition && greenBlueTransition,
                      "Layer colour maps did not interpolate across coverage boundaries.");
            }
            middle.SetVisible(false);
            renderer.SetLayerStack({GlobeRenderLayer(base, red, cyan)});
            clear();
            renderer.Draw(width, height);
            const auto baseCenter = pixel(sampleX[1], sampleY);
            renderer.SetLayerStack({
                GlobeRenderLayer(top, blue, yellow),
                GlobeRenderLayer(middle, green, magenta),
                GlobeRenderLayer(base, red, cyan)
            });
            clear();
            renderer.Draw(width, height);
            check(near(pixel(sampleX[1], sampleY), baseCenter),
                  "Hidden intermediate layer obscured the lower colour map.");
            middle.SetVisible(true);
        }
        renderer.UpdateSelection(vertices, false);
        renderer.SetLayerStack({GlobeRenderLayer(lowerTerrain, terrainMap, terrainMap)});
        clear();
        renderer.Draw(width, height);
        const auto lowerReference = pixel(sampleX[0], sampleY);
        renderer.SetLayerStack({GlobeRenderLayer(blendedTerrain, grayscaleMap, grayscaleMap)});
        clear();
        renderer.Draw(width, height);
        const auto upperReference = pixel(sampleX[2], sampleY);
        upperTerrain.SetBlendMode(LayerBlendMode::Add);
        upperTerrain.SetValidity(topMask);
        renderer.SetLayerStack({
            GlobeRenderLayer(upperTerrain, grayscaleMap, grayscaleMap),
            GlobeRenderLayer(lowerTerrain, terrainMap, terrainMap)
        });
        clear();
        renderer.Draw(width, height);
        check(near(pixel(sampleX[0], sampleY), lowerReference) &&
              near(pixel(sampleX[2], sampleY), upperReference),
              "Partially masked colour maps changed numerical elevation blending.");
    }
}

void testHillShading(int width, int height, const TemporaryDirectory& temporary,
                     GlobeRenderer::GlobeShader shader) {
    const auto white = ColorMap::Load(temporary.write("hill-white.map",
        "-32767 1.0 1.0 1.0\n32767 1.0 1.0 1.0\n"));
    SphericalGrid grid({1000, 0.0, 42});
    const auto snapshot = grid.GetSnapshot();
    auto vertices = snapshot->GetVertices();
    std::vector<float> hill(vertices.size());
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        const auto p = vertices[i].position;
        hill[i] = 22000.0F * std::exp(-(p.x * p.x + p.z * p.z) / 0.08F);
        vertices[i].elevation = hill[i];
    }
    ElevationLayer layer("Hill", "white", "white", hill);
    ElevationLayer base("Flat", "white", "white", std::vector<float>(hill.size(), 0.0F));
    layer.SetBlendMode(LayerBlendMode::Add);
    GlobeRenderer renderer(resources / "shaders", shader);
    renderer.SetGraticuleEnabled(false);
    renderer.SetColorMap(white);
    renderer.UploadMesh(vertices, snapshot->GetTriangleIndices());
    renderer.SetHillShadingEnabled(true);
    const auto render = [&](float azimuth, float intensity, int offset) {
        renderer.SetHillShadingParameters(azimuth, 25.0F, intensity);
        clear();
        renderer.Draw(width, height);
        return std::array{pixel(width / 2 - offset, height / 2)[0],
                          pixel(width / 2 + offset, height / 2)[0]};
    };
    for (const bool map : {false, true}) {
        renderer.SetEquirectangular(map);
        const int offset = map ? 10 : 24;
        for (const bool stack : {false, true}) {
            if (stack) renderer.SetLayerStack({GlobeRenderLayer(layer, white, white)});
            else renderer.ClearLayerStack();
            const auto fromEast = render(90.0F, 1.0F, offset);
            const auto fromWest = render(-90.0F, 1.0F, offset);
            check(fromEast[1] > fromEast[0] + 20 && fromWest[0] > fromWest[1] + 20,
                  "Hill shading did not move to the opposite slope when the sun direction reversed.");
            const auto noIntensity = render(90.0F, 0.0F, offset);
            check(noIntensity[0] > 245 && noIntensity[1] > 245,
                  "Zero hill-shading intensity changed the terrain colours.");
            if (stack) {
                renderer.UpdateLayerElevations(layer, std::vector<float>(hill.size(), 0.0F));
                const auto flat = render(90.0F, 1.0F, offset);
                check(flat[0] > 245 && flat[1] > 245,
                      "Hill shading used stale elevations or darkened flat terrain.");
                renderer.UpdateLayerElevations(layer, hill);
                const auto restored = render(90.0F, 1.0F, offset);
                check(restored[1] > restored[0] + 20,
                      "Layer elevation updates did not refresh terrain normals.");
                    renderer.SetLayerStack({GlobeRenderLayer(base, white, white),
                                            GlobeRenderLayer(layer, white, white)});
                    const auto composite = render(90.0F, 1.0F, offset);
                    check(composite[1] > composite[0] + 20,
                        "Hill shading did not use the blended layer elevations.");
                    layer.SetVisible(false);
                    const auto hidden = render(90.0F, 1.0F, offset);
                    check(hidden[0] > 245 && hidden[1] > 245,
                        ("Hiding a relief layer did not refresh terrain normals: " +
                         std::to_string(hidden[0]) + "," + std::to_string(hidden[1])).c_str());
                    layer.SetVisible(true);
                    std::vector<std::uint8_t> mask(hill.size());
                    std::vector<float> maskedValues(hill.size());
                    for (std::size_t i = 0; i < hill.size(); ++i) {
                        mask[i] = vertices[i].position.x > 0.0F;
                        maskedValues[i] = mask[i] ? 0.0F : 22000.0F;
                    }
                    layer.SetValidity(mask);
                    renderer.SetLayerStack({GlobeRenderLayer(layer, white, white)});
                    renderer.UpdateLayerElevations(layer, maskedValues);
                    const auto masked = render(-90.0F, 1.0F, offset);
                    check(masked[1] > 245,
                          "No-data elevations produced a false slope along a validity boundary.");
                    layer.SetValidity(std::vector<std::uint8_t>(hill.size(), 1));
                    renderer.SetLayerStack({GlobeRenderLayer(layer, white, white)});
                    renderer.UpdateLayerElevations(layer, hill);
            }
        }
    }
    for (auto& vertex : vertices) vertex.elevation = 0.0F;
    renderer.ClearLayerStack();
    renderer.UpdateElevations(vertices);
    const auto flat = render(90.0F, 1.0F, 10);
    check(flat[0] > 245 && flat[1] > 245,
          "Single-layer elevation updates did not refresh terrain normals.");
}

void testGpu(bool hillOnly = false) {
    const GlfwSession session;
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    const std::unique_ptr<GLFWwindow, decltype(&glfwDestroyWindow)> window(
        glfwCreateWindow(256, 256, "Oswald renderer test", nullptr, nullptr), glfwDestroyWindow);
    check(window != nullptr, "Cannot create GPU test context.");
    glfwMakeContextCurrent(window.get());
    check(gladLoadGL(glfwGetProcAddress) != 0 && GLAD_GL_VERSION_4_5,
          "GPU test requires OpenGL 4.5.");
    int width = 0;
    int height = 0;
    glfwGetFramebufferSize(window.get(), &width, &height);

    TemporaryDirectory temporary;
    if (hillOnly) {
        testHillShading(width, height, temporary, GlobeRenderer::GlobeShader::Optimized);
        testHillShading(width, height, temporary, GlobeRenderer::GlobeShader::GeometryReference);
        return;
    }
    expectFailure([&] { GlobeRenderer missing(temporary.path); });
    temporary.write("globe.vert", "#version 450 core\ninvalid shader");
    temporary.write("globe.frag", "#version 450 core\ninvalid shader");
    expectFailure([&] { GlobeRenderer invalid(temporary.path); });
    std::filesystem::copy_file(resources / "shaders/globe.vert", temporary.path / "globe.vert",
                               std::filesystem::copy_options::overwrite_existing);
    expectFailure([&] { GlobeRenderer invalidFragment(temporary.path); });
    temporary.write("globe.frag",
        "#version 450 core\nin vec4 vElevation;\nout vec4 color;\n"
        "void main() { color = vElevation; }\n");
    expectFailure([&] { GlobeRenderer invalidLink(temporary.path); });
    check(glGetError() == GL_NO_ERROR, "Shader failure leaked OpenGL errors.");

    testComputeInfrastructure(resources / "shaders/compute", temporary.path);
    testMaskedLayerColorMaps(width, height, temporary, GlobeRenderer::GlobeShader::Optimized);
    testMaskedLayerColorMaps(width, height, temporary, GlobeRenderer::GlobeShader::GeometryReference);
    testHillShading(width, height, temporary, GlobeRenderer::GlobeShader::Optimized);
    testHillShading(width, height, temporary, GlobeRenderer::GlobeShader::GeometryReference);

    GlobeRenderer renderer(resources / "shaders");
    expectFailure([&] { renderer.Draw(width, height); });
    expectFailure([&] { renderer.Draw(-1, height); });
    renderer.Draw(0, 0);
    SphericalGrid grid({1000, 0.0, 42});
    const auto snapshot = grid.GetSnapshot();
    renderer.SetColorMap(ColorMap::Load(resources / "assets/colormaps/default.map"));
    renderer.UploadGrid(*snapshot);
    clear();
    renderer.Draw(width, height);
    const auto center = palettePixel(width, height);
    check(center[1] > center[0] * 2 && center[1] > center[2] * 2,
          "Zero-elevation globe is not coastal green.");
        check(std::abs(static_cast<int>(center[1]) - .48F * 255.0F) <= 1,
            "Ambient illumination did not preserve the coastal green colour.");
    const auto corner = pixel(0, 0);
    check(std::abs(static_cast<int>(corner[0]) - 15) <= 1 &&
          std::abs(static_cast<int>(corner[1]) - 20) <= 1 &&
          std::abs(static_cast<int>(corner[2]) - 31) <= 1,
          "Globe overwrote background outside its silhouette.");

    const auto grayscaleMap =
        ColorMap::Load(resources / "assets/colormaps/grayscale.map");
    const auto defaultMap = ColorMap::Load(resources / "assets/colormaps/default.map");
    const auto vertexCount = snapshot->GetVertices().size();
    ElevationLayer baseLayer("Base", "default.map", "grayscale.map",
                             std::vector<float>(vertexCount, 0.0F));
    ElevationLayer topLayer("Top", "grayscale.map", "grayscale.map",
                            std::vector<float>(vertexCount, -32767.0F));
    ElevationLayer invalidLayer("Invalid", "grayscale.map", "grayscale.map", {0.0F});
    expectFailure([&] {
        renderer.SetLayerStack({
            GlobeRenderLayer(invalidLayer, grayscaleMap, grayscaleMap)
        });
    });
    renderer.SetGraticuleEnabled(false);
    renderer.SetLayerStack({
        GlobeRenderLayer(topLayer, grayscaleMap, grayscaleMap),
        GlobeRenderLayer(baseLayer, defaultMap, grayscaleMap)
    });
    clear();
    renderer.Draw(width, height);
    const auto overlayPixel = palettePixel(width, height);
    check(overlayPixel[0] < 10 && overlayPixel[1] < 10 && overlayPixel[2] < 10,
          "Visible overlay layer was not drawn above the base layer.");
    const std::vector<float> previewValues(vertexCount, 32767.0F);
    renderer.UpdateLayerElevations(topLayer, previewValues);
    clear();
    renderer.Draw(width, height);
    const auto previewPixel = palettePixel(width, height);
    check(previewPixel[0] > 40 &&
          std::abs(static_cast<int>(previewPixel[0]) - previewPixel[1]) <= 2 &&
          std::abs(static_cast<int>(previewPixel[1]) - previewPixel[2]) <= 2,
          "Active-layer elevation preview was overwritten by another layer during drawing.");
    const std::array<std::size_t, 1> sparseUpdate{0};
    renderer.UpdateLayerElevations(topLayer, topLayer.GetValues(), sparseUpdate);
    expectFailure([&] {
        const std::array<std::size_t, 1> invalidUpdate{vertexCount};
        renderer.UpdateLayerElevations(topLayer, topLayer.GetValues(), invalidUpdate);
    });
    const std::vector<float> topLayerValues(vertexCount, -32767.0F);
    renderer.UpdateLayerElevations(topLayer, topLayerValues);
    topLayer.SetBlendMode(LayerBlendMode::Multiply);
    clear();
    renderer.Draw(width, height);
    const auto multiplyPixel = palettePixel(width, height);
    for (const auto channel : multiplyPixel) {
        check(std::abs(channel - 127.5F) <= 2,
              "Multiply did not map the product of elevations (zero) to grayscale.");
    }
    topLayer.SetVisible(false);
    clear();
    renderer.Draw(width, height);
    const auto hiddenPixel = palettePixel(width, height);
    check(hiddenPixel[1] > hiddenPixel[0] * 2 && hiddenPixel[1] > hiddenPixel[2] * 2,
          "Hidden layer remained visible or obscured the base layer.");
    topLayer.SetVisible(true);
    renderer.SetLayerStack({
        GlobeRenderLayer(topLayer, defaultMap, grayscaleMap),
        GlobeRenderLayer(baseLayer, grayscaleMap, grayscaleMap)
    });
    const auto checkElevationPixel = [&](float elevation) {
        clear();
        renderer.Draw(width, height);
        const auto actual = palettePixel(width, height);
        const auto expected = expectedColor(elevation);
        for (int channel = 0; channel < 3; ++channel) {
            check(std::abs(actual[channel] - expected[channel] * 255.0F) <= 2,
                  "Layer composition did not colour the combined elevation.");
        }
    };
    renderer.UpdateLayerElevations(topLayer, std::vector<float>(vertexCount, 0));
    topLayer.SetBlendMode(LayerBlendMode::Add);
    checkElevationPixel(0);
    checkElevationPixel(0);
    renderer.UpdateLayerElevations(baseLayer, std::vector<float>(vertexCount, 1000));
    checkElevationPixel(1000);
    renderer.UpdateLayerElevations(topLayer, std::vector<float>(vertexCount, 10000));
    for (const auto& [mode, elevation] : std::array{
             std::pair{LayerBlendMode::Overlay, 10000.0F},
             std::pair{LayerBlendMode::Add, 11000.0F},
             std::pair{LayerBlendMode::Subtract, -9000.0F},
             std::pair{LayerBlendMode::Multiply, 32767.0F},
             std::pair{LayerBlendMode::Minimum, 1000.0F},
             std::pair{LayerBlendMode::Maximum, 10000.0F}}) {
        topLayer.SetBlendMode(mode);
        checkElevationPixel(elevation);
    }
    topLayer.SetOpacity(0.5F);
    for (const auto& [mode, elevation] : std::array{
             std::pair{LayerBlendMode::Overlay, 10000.0F},
             std::pair{LayerBlendMode::Add, 11000.0F},
             std::pair{LayerBlendMode::Subtract, -9000.0F},
             std::pair{LayerBlendMode::Minimum, 1000.0F},
             std::pair{LayerBlendMode::Maximum, 10000.0F},
             std::pair{LayerBlendMode::Multiply, 32767.0F},
             std::pair{LayerBlendMode::Custom, 10000.0F}}) {
        topLayer.SetBlendMode(mode);
        for (const bool equirectangular : {false, true}) {
            renderer.SetEquirectangular(equirectangular);
            clear();
            renderer.Draw(width, height);
            const auto actual = palettePixel(width, height);
            const auto expected = glm::mix(grayscaleMap.Sample(1000), defaultMap.Sample(elevation), 0.5F);
            for (int channel = 0; channel < 3; ++channel) {
                check(std::abs(actual[channel] - expected[channel] * 255.0F) <= 2,
                      "Layer opacity did not blend mapped colours.");
            }
        }
    }
    renderer.SetEquirectangular(false);
    topLayer.SetBlendMode(LayerBlendMode::Add);
    for (const float opacity : {0.25F, 0.75F}) {
        baseLayer.SetOpacity(0.5F);
        topLayer.SetOpacity(opacity);
        for (const bool equirectangular : {false, true}) {
            renderer.SetEquirectangular(equirectangular);
            clear();
            renderer.Draw(width, height);
            const auto actual = palettePixel(width, height);
            const glm::vec3 background(corner[0] / 255.0F, corner[1] / 255.0F,
                                       corner[2] / 255.0F);
            const auto lower = glm::mix(background, grayscaleMap.Sample(1000), 0.5F);
            const auto expected = glm::mix(lower, defaultMap.Sample(11000), opacity);
            for (int channel = 0; channel < 3; ++channel) {
                check(std::abs(actual[channel] - expected[channel] * 255.0F) <= 2,
                      "Translucent layers did not composite mapped colours over the background.");
            }
        }
    }
    renderer.SetEquirectangular(false);
    baseLayer.SetOpacity(1.0F);
    topLayer.SetBlendMode(LayerBlendMode::Add);
    topLayer.SetOpacity(1.0F);
    checkElevationPixel(11000);
    topLayer.SetOpacity(0.0F);
    clear();
    renderer.Draw(width, height);
    const auto transparentTop = palettePixel(width, height);
    for (const auto channel : transparentTop) {
        check(std::abs(static_cast<float>(channel) -
                       (1000.0F + 32767.0F) / 65534.0F * 255.0F) <= 2,
              "Zero-opacity upper layer did not reveal the lower layer and colour map.");
    }
    baseLayer.SetOpacity(0.0F);
    clear();
    renderer.Draw(width, height);
    check(palettePixel(width, height) == corner,
          "A zero-opacity layer stack did not reveal the background.");
    baseLayer.SetOpacity(1.0F);
    topLayer.SetOpacity(1.0F);
    baseLayer.SetOpacity(0.0F);
    topLayer.SetBlendMode(LayerBlendMode::Add);
    checkElevationPixel(11000);
    baseLayer.SetOpacity(1.0F);
    baseLayer.SetVisible(false);
    topLayer.SetOpacity(0.5F);
    topLayer.SetBlendMode(LayerBlendMode::Custom);
    for (const bool equirectangular : {false, true}) {
        renderer.SetEquirectangular(equirectangular);
        clear();
        renderer.Draw(width, height);
        const auto actual = palettePixel(width, height);
        const auto mapped = defaultMap.Sample(10000);
        for (int channel = 0; channel < 3; ++channel) {
            const float expected = (mapped[channel] * 255.0F + corner[channel]) * 0.5F;
            check(std::abs(actual[channel] - expected) <= 2,
                  "A translucent standalone layer did not blend over the background.");
        }
    }
    renderer.SetEquirectangular(false);
    baseLayer.SetVisible(true);
    topLayer.SetOpacity(1.0F);
    topLayer.SetValidity(std::vector<std::uint8_t>(vertexCount, 0));
    renderer.SetLayerStack({
        GlobeRenderLayer(topLayer, defaultMap, grayscaleMap),
        GlobeRenderLayer(baseLayer, grayscaleMap, grayscaleMap)
    });
    topLayer.SetBlendMode(LayerBlendMode::Add);
    clear();
    renderer.Draw(width, height);
    const auto lowerColor = palettePixel(width, height);
    for (const auto channel : lowerColor) {
        check(std::abs(static_cast<float>(channel) - (1000.0F + 32767.0F) / 65534.0F * 255.0F) <= 2,
              "An empty upper layer obscured the lower layer or its colour map.");
    }
    baseLayer.SetValidity(std::vector<std::uint8_t>(vertexCount, 0));
    renderer.SetLayerStack({
        GlobeRenderLayer(topLayer, defaultMap, grayscaleMap),
        GlobeRenderLayer(baseLayer, grayscaleMap, grayscaleMap)
    });
    clear();
    renderer.Draw(width, height);
    check(palettePixel(width, height) == corner,
          "A no-data stack did not reveal the background.");
    topLayer.SetValidity(std::vector<std::uint8_t>(vertexCount, 1));
    renderer.SetLayerStack({
        GlobeRenderLayer(topLayer, defaultMap, grayscaleMap),
        GlobeRenderLayer(baseLayer, grayscaleMap, grayscaleMap)
    });
    checkElevationPixel(10000);
    for (const bool equirectangular : {false, true}) {
        renderer.SetEquirectangular(equirectangular);
        clear();
        renderer.Draw(width, height);
        std::vector<std::array<unsigned char, 3>> reference;
        for (int y = height / 2 - 16; y <= height / 2 + 16; y += 4) {
            for (int x = width / 2 - 16; x <= width / 2 + 16; x += 4) {
                reference.push_back(pixel(x, y));
            }
        }
        std::vector<std::uint8_t> partial(vertexCount);
        for (std::size_t i = 0; i < vertexCount; ++i) partial[i] = i % 2;
        topLayer.SetValidity(partial);
        renderer.SetLayerStack({
            GlobeRenderLayer(topLayer, defaultMap, grayscaleMap),
            GlobeRenderLayer(baseLayer, grayscaleMap, grayscaleMap)
        });
        clear();
        renderer.Draw(width, height);
        std::size_t index = 0;
        int compared = 0;
        for (int y = height / 2 - 16; y <= height / 2 + 16; y += 4) {
            for (int x = width / 2 - 16; x <= width / 2 + 16; x += 4, ++index) {
                const auto actual = pixel(x, y);
                if (actual == corner) continue;
                ++compared;
                for (int channel = 0; channel < 3; ++channel) {
                    check(std::abs(static_cast<int>(actual[channel]) -
                                   static_cast<int>(reference[index][channel])) <= 2,
                          "No-data vertices affected interpolation of valid elevations.");
                }
            }
        }
        check(compared > 0, "Partial coverage test did not render any valid pixels.");
        topLayer.SetValidity(std::vector<std::uint8_t>(vertexCount, 1));
        renderer.SetLayerStack({
            GlobeRenderLayer(topLayer, defaultMap, grayscaleMap),
            GlobeRenderLayer(baseLayer, grayscaleMap, grayscaleMap)
        });
    }
    renderer.SetEquirectangular(false);
    baseLayer.SetValidity(std::vector<std::uint8_t>(vertexCount, 1));
    renderer.SetLayerStack({
        GlobeRenderLayer(topLayer, defaultMap, grayscaleMap),
        GlobeRenderLayer(baseLayer, grayscaleMap, grayscaleMap)
    });
    renderer.SetLayerStack({
        GlobeRenderLayer(baseLayer, defaultMap, grayscaleMap),
        GlobeRenderLayer(topLayer, grayscaleMap, grayscaleMap)
    });
    baseLayer.SetBlendMode(LayerBlendMode::Subtract);
    checkElevationPixel(9000);
    baseLayer.SetVisible(false);
    topLayer.SetVisible(false);
    clear();
    renderer.Draw(width, height);
    check(palettePixel(width, height) == corner,
          "A stack with all layers hidden still rendered a globe.");
    renderer.ClearLayerStack();
    renderer.UpdateElevations(snapshot->GetVertices());
    renderer.SetGraticuleEnabled(true);

    clear();
    renderer.Draw(width, height);
    const auto graticuleCrossing = pixel(width / 2, height / 2);
    check(graticuleCrossing[0] > center[0] + 50 &&
          graticuleCrossing[1] > center[1] + 10,
          "Equator and Prime Meridian are not highlighted over the base palette.");
    renderer.SetGraticuleColors(glm::vec3(0.75F), glm::vec3(1.0F));
    renderer.SetGraticuleColors(glm::vec3(0.25F, 0.5F, 0.75F),
                                glm::vec3(0.8F, 0.6F, 0.4F));
    expectFailure([&] {
        renderer.SetGraticuleColors(glm::vec3(1.1F), glm::vec3(1.0F));
    });
    expectFailure([&] {
        renderer.SetWireframeColors(glm::vec3(-0.1F), glm::vec3(0.5F));
    });
    const auto countWireframePixels = [&] {
        int count = 0;
        for (int y = 0; y < height; y += 4) {
            for (int x = 0; x < width; x += 4) {
                const auto p = pixel(x, y);
                count += p[0] > 200 && p[1] > 200 && p[2] < 60 ? 1 : 0;
            }
        }
        return count;
    };
    clear();
    renderer.Draw(width, height);
    const int withoutWireframe = countWireframePixels();
    renderer.SetWireframeEnabled(true);
    clear();
    renderer.Draw(width, height);
    check(countWireframePixels() > withoutWireframe + 50,
          "Voronoi wireframe did not draw in the default yellow.");
    check(pixel(width / 2, height / 2)[1] > 100,
          "Wireframe replaced the elevation layer instead of overlaying it.");
    renderer.SetWireframeEnabled(false);
    for (const float zoom : {0.4F, 1.0F, 4.0F}) {
        clear();
        renderer.Draw(width, height, glm::mat4(1.0F), zoom);
    }

    auto selectionVertices = snapshot->GetVertices();
    renderer.UpdateSelection(selectionVertices, true);
    expectFailure([&] { renderer.Draw(width, height); });
    renderer.SetSelectionColorMap(ColorMap::Load(resources / "assets/colormaps/grayscale.map"));
    for (const float elevation : {-32767.0F, -16383.5F, 0.0F, 16383.5F, 32767.0F}) {
        for (auto& vertex : selectionVertices) {
            vertex.elevation = elevation;
        }
        renderer.UpdateElevations(selectionVertices);
        for (const float weight : {0.0F, 0.25F, 0.5F, 1.0F}) {
            for (auto& vertex : selectionVertices) {
                vertex.selectionWeight = weight;
            }
            for (const bool active : {true, false}) {
                renderer.UpdateSelection(selectionVertices, active);
                clear();
                renderer.Draw(width, height);
                const auto actual = palettePixel(width, height);
                const glm::vec3 grayscale((elevation + 32767.0F) / 65534.0F);
                const auto expected = active
                    ? glm::mix(grayscale, expectedColor(elevation), weight)
                    : expectedColor(elevation);
                for (int channel = 0; channel < 3; ++channel) {
                    check(std::abs(actual[channel] - expected[channel] * 255.0F) <= 2.0F,
                          "Selection did not blend the two elevation palettes correctly.");
                }
            }
        }
    }

    {
        std::vector<float> weights(selectionVertices.size(), 0);
        std::vector<std::size_t> changed;
        for (std::size_t i = weights.size(); i-- > 0;) {
            if (i % 3 != 0) changed.push_back(i);
        }
        changed.push_back(changed.front());
        const auto frame = [&] {
            clear();
            renderer.Draw(width, height);
            std::vector<unsigned char> rgb(static_cast<std::size_t>(width) * height * 3);
            glPixelStorei(GL_PACK_ALIGNMENT, 1);
            glReadPixels(0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
            return rgb;
        };
        for (const bool active : {true, false}) {
            renderer.UpdateSelectionWeights(std::vector<float>(weights.size(), 0), active);
            for (const auto i : changed) weights[i] = 0.6F;
            renderer.UpdateSelectionWeights(weights, active, changed);
            renderer.SetWireframeEnabled(true);
            const auto sparse = frame();
            renderer.UpdateSelectionWeights(weights, active);
            check(frame() == sparse, "Sparse selection upload or cached wire weights differed from full upload.");
            renderer.SetWireframeEnabled(false);
        }
        const std::array<std::size_t, 1> invalidIndex{weights.size()}, validIndex{0};
        const auto beforeFailure = frame();
        expectFailure([&] { renderer.UpdateSelectionWeights({}, true); });
        expectFailure([&] { renderer.UpdateSelectionWeights(weights, true, invalidIndex); });
        for (const float invalid : {-0.1F, 1.1F, std::numeric_limits<float>::quiet_NaN(),
                                   std::numeric_limits<float>::infinity()}) {
            weights[0] = invalid;
            expectFailure([&] { renderer.UpdateSelectionWeights(weights, true, validIndex); });
            expectFailure([&] { renderer.UpdateSelectionWeights(weights, true); });
        }
        check(frame() == beforeFailure, "Rejected selection uploads changed the renderer.");
    }

    // Wire weights are rebuilt lazily, so selection changes made while the wireframe is
    // hidden must still appear when it is next drawn.
    renderer.SetWireframeColors(glm::vec3(1.0F, 0.0F, 0.0F), glm::vec3(0.0F, 0.0F, 1.0F));
    const auto countWireColor = [&](bool red) {
        std::vector<unsigned char> rgb(static_cast<std::size_t>(width) * height * 3);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
        int count = 0;
        for (std::size_t i = 0; i < rgb.size(); i += 3) {
            const auto r = rgb[i], g = rgb[i + 1], b = rgb[i + 2];
            count += (red ? r > 200 && g < 60 && b < 60 : b > 200 && r < 60 && g < 60) ? 1 : 0;
        }
        return count;
    };
    const auto wireColorGain = [&](float weight, bool red, bool active = true) {
        for (auto& vertex : selectionVertices) {
            vertex.selectionWeight = weight;
        }
        renderer.UpdateSelection(selectionVertices, active);
        clear();
        renderer.Draw(width, height);
        const int without = countWireColor(red);
        renderer.SetWireframeEnabled(true);
        clear();
        renderer.Draw(width, height);
        const int with = countWireColor(red);
        renderer.SetWireframeEnabled(false);
        return with - without;
    };
    for (const bool equirectangular : {false, true}) {
        renderer.SetEquirectangular(equirectangular);
        check(wireColorGain(1.0F, true) > 50 && wireColorGain(1.0F, false) < 10,
              "Wireframe ignored a fully weighted selection made while it was hidden.");
        check(wireColorGain(0.0F, false) > 50 && wireColorGain(0.0F, true) < 10,
              "Wireframe kept stale weights after a selection change made while it was hidden.");
        check(wireColorGain(0.0F, true, false) > 50 && wireColorGain(0.0F, false, false) < 10,
              "Wireframe used selection colours when selection was inactive.");
    }
    renderer.SetEquirectangular(false);
    renderer.SetWireframeColors(glm::vec3(1.0F, 1.0F, 0.0F), glm::vec3(0.5F, 0.5F, 0.0F));

    grid.SetSelectionWeights(std::vector<float>(selectionVertices.size(), 0.0F), true);
    renderer.UploadGrid(*grid.GetSnapshot());
    clear();
    renderer.Draw(width, height);
    const auto emptySelection = palettePixel(width, height);
    for (const auto channel : emptySelection) {
        check(std::abs(channel - 127.5F) <= 1.0F,
              "Uploading an active all-zero selection did not use grayscale.");
    }
    renderer.UploadGrid(*snapshot);
    clear();
    renderer.Draw(width, height);
    check(palettePixel(width, height) == center,
          "Uploading an inactive selection did not restore the default palette.");

    // Constant-elevation meshes isolate the colour map from elevation interpolation.
    auto vertices = snapshot->GetVertices();
    auto elevationUpdate = vertices;
    for (auto& vertex : elevationUpdate) {
        vertex.elevation = 32767.0F;
    }
    renderer.UpdateElevations(elevationUpdate);
    clear();
    renderer.Draw(width, height);
    const auto updatedPixel = palettePixel(width, height);
    const auto updatedColor = expectedColor(32767.0F);
    for (int channel = 0; channel < 3; ++channel) {
        check(std::abs(updatedPixel[channel] - updatedColor[channel] * 255.0F) <= 1.0F,
              "Elevation-only GPU subdata update did not change the rendered globe.");
    }
    renderer.UpdateElevations(snapshot->GetVertices());
    expectFailure([&] {
        renderer.UpdateElevations(std::span<const GridVertex>(elevationUpdate).first(
            elevationUpdate.size() - 1));
    });
    elevationUpdate[0].elevation = std::numeric_limits<float>::quiet_NaN();
    expectFailure([&] { renderer.UpdateElevations(elevationUpdate); });

    for (const float elevation : {-40000.0F, -32767.0F, -16383.5F, -1.0F, -.5F, -.01F, 0.0F,
                                  6553.4F, 13106.8F, 19660.2F, 26213.6F, 32767.0F, 40000.0F}) {
        for (auto& vertex : vertices) {
            vertex.elevation = elevation;
        }
        renderer.UploadMesh(vertices, snapshot->GetTriangleIndices());
        clear();
        renderer.Draw(width, height);
        const auto actual = palettePixel(width, height);
        const auto expected = expectedColor(elevation);
        for (int channel = 0; channel < 3; ++channel) {
            check(std::abs(actual[channel] - expected[channel] * 255.0F) <= 2.0F,
                  "GPU colour does not match the continuous elevation mapping.");
        }
    }

    const auto alternate = ColorMap::Load(temporary.write("alternate.map",
        "-32767 0000FF\n1000 0 0 255\n3000 1.0 0 0\n32767 FF0000\n"));
    renderer.SetColorMap(alternate);
    clear();
    renderer.Draw(width, height);
    const auto red = palettePixel(width, height);
    check(red[0] > 100 && red[1] == 0 && red[2] == 0,
          "Replacing palette did not update the maximum-elevation colour.");
    for (const float elevation : {-100.0F, 0.0F, 100.0F, 1000.0F, 2000.0F, 3000.0F}) {
        for (auto& vertex : vertices) {
            vertex.elevation = elevation;
        }
        renderer.UploadMesh(vertices, snapshot->GetTriangleIndices());
        clear();
        renderer.Draw(width, height);
        const auto actual = palettePixel(width, height);
        const float blend = glm::clamp((elevation - 1000.0F) / 2000.0F, 0.0F, 1.0F);
        check(std::abs(actual[0] - blend * 255.0F) <= 1.0F && actual[1] == 0 &&
              std::abs(actual[2] - (1.0F - blend) * 255.0F) <= 1.0F,
              "Palette transition was incorrectly tied to zero elevation.");
    }
    expectFailure([&] { renderer.UploadMesh({}, {}); });
    const std::array<std::uint32_t, 3> badIndices{0, 1, 1000};
    expectFailure([&] { renderer.UploadMesh(vertices, badIndices); });
    const auto validVertex = vertices[0];
    vertices[0].elevation = std::numeric_limits<float>::quiet_NaN();
    expectFailure([&] { renderer.UploadMesh(vertices, snapshot->GetTriangleIndices()); });
    vertices[0] = validVertex;
    vertices[0].position = glm::vec3(0);
    expectFailure([&] { renderer.UploadMesh(vertices, snapshot->GetTriangleIndices()); });
    vertices[0] = validVertex;
    expectFailure([&] { renderer.UploadMesh(vertices, std::span(badIndices).first(2)); });

    const auto irregular = ColorMap::Load(temporary.write("irregular.map",
        "-32767 0000FF\n-2000 FF0000\n2000 00FF00\n29000 0000FF\n32767 FFFFFF\n"));
    renderer.SetColorMap(irregular);
    for (auto& vertex : vertices) {
        vertex.elevation = 0.0F;
    }
    renderer.UploadMesh(vertices, snapshot->GetTriangleIndices());
    clear();
    renderer.Draw(width, height);
    const auto interpolated = palettePixel(width, height);
    check(interpolated[0] > 50 && std::abs(static_cast<int>(interpolated[0]) -
          static_cast<int>(interpolated[1])) <= 1 && interpolated[2] == 0,
          "Shader ignored irregular stops or failed to interpolate across zero.");

    renderer.SetColorMap(ColorMap::Load(resources / "assets/colormaps/default.map"));
    renderer.UploadGrid(*snapshot);
    const auto resize = [&](int requestedWidth, int requestedHeight) {
        glfwSetWindowSize(window.get(), requestedWidth, requestedHeight);
        // X11 resize notifications can arrive after the first event poll.
        // Do not render/read back using dimensions cached before that notification.
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        for (;;) {
            glfwPollEvents();
            int windowWidth = 0, windowHeight = 0;
            glfwGetWindowSize(window.get(), &windowWidth, &windowHeight);
            glfwGetFramebufferSize(window.get(), &width, &height);
            if (windowWidth == requestedWidth && windowHeight == requestedHeight) break;
            check(std::chrono::steady_clock::now() < deadline,
                  "Timed out waiting for the test window resize.");
            glfwWaitEventsTimeout(0.01);
        }
    };
    // A sphere's projected diameter must be equal in pixels in both aspect ratios.
    for (const auto dimensions : {std::array<int, 2>{256, 128}, std::array<int, 2>{128, 256}}) {
        resize(dimensions[0], dimensions[1]);
        clear();
        renderer.Draw(width, height);
        int horizontalPixels = 0;
        int verticalPixels = 0;
        for (int x = 0; x < width; ++x) {
            if (pixel(x, height / 2) != pixel(0, 0)) {
                ++horizontalPixels;
            }
        }
        for (int y = 0; y < height; ++y) {
            if (pixel(width / 2, y) != pixel(0, 0)) {
                ++verticalPixels;
            }
        }
        if (horizontalPixels <= 0 || std::abs(horizontalPixels - verticalPixels) > 2) {
            std::cerr << "Resize requested " << dimensions[0] << 'x' << dimensions[1]
                      << ", framebuffer " << width << 'x' << height
                      << ", sphere " << horizontalPixels << 'x' << verticalPixels
                      << ", GL error " << glGetError() << '\n';
        }
        check(horizontalPixels > 0 && std::abs(horizontalPixels - verticalPixels) <= 2,
              "Orthographic viewport distorts the sphere on resize.");
    }

        resize(256, 128);
        renderer.SetGraticuleEnabled(false);
        renderer.SetEquirectangular(true);
        clear();
        renderer.Draw(width, height);
        const auto mapCenter = pixel(width / 2, height / 2);
        const auto mapLeft = pixel(4, height / 2);
        const auto mapRight = pixel(width - 5, height / 2);
        check(mapCenter[1] > mapCenter[0] * 2 && mapCenter[1] > mapCenter[2] * 2 &&
              mapLeft[1] > mapLeft[0] * 2 && mapRight[1] > mapRight[2] * 2,
              "Equirectangular projection did not render a continuous, horizontally wrapped map.");
}

void testGlacialLinkProbe(std::string_view omittedStage) {
    const GlfwSession session;
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    const std::unique_ptr<GLFWwindow, decltype(&glfwDestroyWindow)> window(
        glfwCreateWindow(64, 64, "Glacial link probe", nullptr, nullptr), glfwDestroyWindow);
    check(window != nullptr, "Cannot create GPU link-probe context.");
    glfwMakeContextCurrent(window.get());
    check(gladLoadGL(glfwGetProcAddress) != 0 && GLAD_GL_VERSION_4_5,
          "Link probe requires OpenGL 4.5.");

    const auto shaderPath = resources / "shaders/compute/glacial.comp";
    std::ifstream input(shaderPath);
    check(static_cast<bool>(input), "Cannot read glacial compute shader.");
    std::string source(std::istreambuf_iterator<char>(input), {});

    if (omittedStage == "helpers") {
        const auto mainPosition = source.find("void main() {");
        check(mainPosition != std::string::npos, "Cannot find glacial main function.");
        const auto opening = source.find('{', mainPosition);
        std::size_t cursor = opening;
        int depth = 0;
        do {
            if (source[cursor] == '{') ++depth;
            if (source[cursor] == '}') --depth;
            ++cursor;
        } while (cursor < source.size() && depth > 0);
        check(depth == 0, "Cannot find end of glacial main function.");
        source.replace(mainPosition, cursor - mainPosition, "void main() {}\n");
    } else {
        const std::string marker = omittedStage == "4"
            ? "    } else {"
            : "if (uPass == " + std::string(omittedStage) + ") {";
        auto branch = source.find(marker, source.find("void main() {") );
        check(branch != std::string::npos, "Cannot find requested glacial pass.");
        const auto opening = source.find('{', branch);
        std::size_t cursor = opening;
        int depth = 0;
        do {
            if (source[cursor] == '{') ++depth;
            if (source[cursor] == '}') --depth;
            ++cursor;
        } while (cursor < source.size() && depth > 0);
        check(depth == 0, "Cannot find end of requested glacial pass.");
        source.replace(opening + 1, cursor - opening - 2, "\n        // omitted for link probe\n    ");
    }

    std::cerr << "Linking glacial shader with stage " << omittedStage << " omitted...\n";
    ComputeContext compute;
    (void)compute.LoadProgram(source, "glacial-link-probe-" + std::string(omittedStage));
    std::cerr << "Link completed.\n";
}

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string_view(argv[1]) == "--gpu") {
            testGpu();
        } else if (argc == 2 && std::string_view(argv[1]) == "--hill-shading") {
            testGpu(true);
        } else if (argc == 3 && std::string_view(argv[1]) == "--link-probe") {
            testGlacialLinkProbe(argv[2]);
        } else {
            testColorMap();
        }
        std::cout << "View tests passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "View test failed: " << error.what() << '\n';
        return 1;
    }
}
