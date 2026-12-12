#include "GlobeRenderer.hpp"

#include <GLFW/glfw3.h>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <vector>

namespace {
struct GlfwSession {
    GlfwSession() {
        glfwSetErrorCallback([](int code, const char* message) {
            std::cerr << "GLFW " << code << ": " << message << '\n';
        });
        if (!glfwInit()) throw std::runtime_error("GLFW initialization failed.");
    }
    ~GlfwSession() { glfwTerminate(); }
};

std::vector<unsigned char> render(GlobeRenderer& renderer, const glm::mat4& model,
                                  float zoom) {
    constexpr int width = 320, height = 200;
    glClearColor(0.06F, 0.08F, 0.12F, 1.0F);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    renderer.Draw(width, height, model, zoom);
    std::vector<unsigned char> pixels(width * height * 4);
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    if (glGetError() != GL_NO_ERROR) throw std::runtime_error("Pixel readback failed.");
    return pixels;
}
}

int main() {
    try {
        const GlfwSession glfw;
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        const std::unique_ptr<GLFWwindow, decltype(&glfwDestroyWindow)> window(
            glfwCreateWindow(320, 200, "Globe shader equivalence", nullptr, nullptr),
            glfwDestroyWindow);
        if (!window) throw std::runtime_error("Cannot create OpenGL context.");
        glfwMakeContextCurrent(window.get());
        if (!gladLoadGL(glfwGetProcAddress) || !GLAD_GL_VERSION_4_5)
            throw std::runtime_error("OpenGL 4.5 required.");

        GridOptions options;
        options.pointCount = 1000;
        SphericalGrid grid(options);
        const auto snapshot = grid.GetSnapshot();
        auto vertices = snapshot->GetVertices();
        for (auto& vertex : vertices) {
            vertex.elevation = vertex.position.z * 10000.0F;
            vertex.selectionWeight = std::clamp((vertex.position.x + 1.0F) * 0.5F, 0.0F, 1.0F);
        }
        const std::filesystem::path resources(OSWALD_RESOURCE_DIR);
        GlobeRenderer reference(resources / "shaders", GlobeRenderer::GlobeShader::GeometryReference);
        GlobeRenderer variant(resources / "shaders");
        const auto color = ColorMap::Load(resources / "assets/colormaps/default.map");
        const auto selection = ColorMap::Load(resources / "assets/colormaps/grayscale.map");
        for (auto* renderer : {&reference, &variant}) {
            renderer->UploadMesh(vertices, snapshot->GetTriangleIndices(), true);
            renderer->SetColorMap(color);
            renderer->SetSelectionColorMap(selection);
        }
        for (bool wireframe : {false, true}) {
            for (auto* renderer : {&reference, &variant})
                renderer->SetWireframeEnabled(wireframe);
          for (bool selectionActive : {false, true}) {
            for (auto* renderer : {&reference, &variant})
                renderer->UpdateSelection(vertices, selectionActive);
            for (bool graticule : {false, true}) {
                for (auto* renderer : {&reference, &variant})
                    renderer->SetGraticuleEnabled(graticule);
                for (float angle : {0.0F, 0.7F, 1.9F}) {
                    for (float zoom : {1.0F, 2.0F}) {
                        const auto model = glm::rotate(glm::mat4(1.0F), angle,
                                                       glm::normalize(glm::vec3(1, 0, 1)));
                        const auto expected = render(reference, model, zoom);
                        const auto actual = render(variant, model, zoom);
                        bool varied = false;
                        for (std::size_t i = 4; i < expected.size(); i += 4) {
                            if (!std::equal(expected.begin(), expected.begin() + 3,
                                            expected.begin() + i)) {
                                varied = true;
                                break;
                            }
                        }
                        if (!varied) throw std::runtime_error("Reference globe image is blank.");
                        std::size_t changed = 0;
                        int maxDifference = 0;
                        for (std::size_t i = 0; i < expected.size(); ++i) {
                            const int difference = std::abs(int(expected[i]) - int(actual[i]));
                            if (difference) ++changed;
                            maxDifference = std::max(maxDifference, difference);
                        }
                        if (changed != 0) {
                            throw std::runtime_error("Shader images differ: " +
                                std::to_string(changed) + " channels, maximum difference " +
                                std::to_string(maxDifference));
                        }
                      }
                    }
                }
            }
        }
        reference.SetEquirectangular(true);
        variant.SetEquirectangular(true);
        if (render(reference, glm::mat4(1.0F), 1.0F) !=
            render(variant, glm::mat4(1.0F), 1.0F))
            throw std::runtime_error("Map projection differs after switching programs.");
        variant.SetEquirectangular(false);
        reference.SetEquirectangular(false);
        if (render(reference, glm::mat4(1.0F), 1.0F) !=
            render(variant, glm::mat4(1.0F), 1.0F))
            throw std::runtime_error("Globe differs after switching back from map.");
        const auto vertexCount = vertices.size();
        ElevationLayer base("base", "default.map", "grayscale.map",
                            std::vector<float>(vertexCount, 2000.0F));
        ElevationLayer top("top", "default.map", "grayscale.map",
                           std::vector<float>(vertexCount, 500.0F));
        top.SetBlendMode(LayerBlendMode::Add);
        base.SetOpacity(0.65F);
        top.SetOpacity(0.45F);
        for (auto* renderer : {&reference, &variant}) {
            renderer->SetLayerStack({GlobeRenderLayer(top, color, selection),
                                     GlobeRenderLayer(base, color, selection)});
        }
        const auto beforePreview = render(variant, glm::mat4(1.0F), 1.0F);
        for (auto* renderer : {&reference, &variant})
            renderer->UpdateLayerElevations(top, std::vector<float>(vertexCount, 10000.0F));
        if (beforePreview == render(variant, glm::mat4(1.0F), 1.0F))
            throw std::runtime_error("Layer preview produced no visible change.");
        for (bool map : {false, true, false}) {
            reference.SetEquirectangular(map);
            variant.SetEquirectangular(map);
            if (render(reference, glm::mat4(1.0F), 1.0F) !=
                render(variant, glm::mat4(1.0F), 1.0F))
                throw std::runtime_error("Layer preview differs after projection switch.");
        }
        std::cout << "48 globe image comparisons, projection switching and layer preview passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Globe shader equivalence failed: " << error.what() << '\n';
        return 1;
    }
}
