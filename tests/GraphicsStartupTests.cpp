#include "GraphicsStartup.hpp"

#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
}

int main(int argc, char** argv) {
    try {
        const auto probe = PrepareGraphicsStartup(argc, argv);
        if (probe >= 0) return probe;
        for (const auto* renderer : {"llvmpipe (LLVM 21)", "softpipe", "Software Rasterizer",
                                     "GDI Generic", "Google SwiftShader", "Mesa SWRAST"}) {
            check(IsSoftwareRenderer(renderer), "Software renderer was classified as hardware.");
        }
        for (const auto* renderer : {"NVIDIA GeForce RTX 4070 SUPER/PCIe/SSE2",
                                     "AMD Radeon RX 7900", "Mesa Intel(R) UHD Graphics"}) {
            check(!IsSoftwareRenderer(renderer), "Hardware renderer was classified as software.");
        }
        check(glfwInit() == GLFW_TRUE, "GLFW initialization failed after renderer selection.");
        struct Session { ~Session() { glfwTerminate(); } } session;
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        auto* window = glfwCreateWindow(64, 64, "Graphics startup test", nullptr, nullptr);
        check(window != nullptr, "Selected renderer could not create the application context.");
        glfwMakeContextCurrent(window);
        check(gladLoadGL(glfwGetProcAddress) && GLAD_GL_VERSION_4_5,
              "Selected renderer does not support OpenGL 4.5.");
        ReportGraphicsRenderer();
        const auto* renderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
        if (argc == 2 && std::string_view(argv[1]) == "--expect-hardware") {
            check(!IsSoftwareRenderer(renderer), "Hardware was available but software was selected.");
        }
        if (argc == 2 && std::string_view(argv[1]) == "--expect-software") {
            check(IsSoftwareRenderer(renderer), "Explicit software-renderer choice was not respected.");
        }
        glfwDestroyWindow(window);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Graphics startup test failed: " << error.what() << '\n';
        return 1;
    }
}
