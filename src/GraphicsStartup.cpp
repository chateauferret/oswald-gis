#include "GraphicsStartup.hpp"

#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <stdexcept>
#include <thread>
#include <vector>

#ifdef __linux__
#include <cerrno>
#include <cstring>
#include <spawn.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;
#endif

namespace {
constexpr const char* probeArgument = "--oswald-graphics-probe";

int probeRenderer() {
    if (!glfwInit()) {
        const char* description = nullptr;
        glfwGetError(&description);
        std::clog << "Graphics probe failed to initialize GLFW: "
                  << (description ? description : "unknown error") << '\n';
        return 1;
    }
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    auto* window = glfwCreateWindow(64, 64, "Oswald graphics probe", nullptr, nullptr);
    int result = 1;
    if (window) {
        glfwMakeContextCurrent(window);
        if (gladLoadGL(glfwGetProcAddress) && GLAD_GL_VERSION_4_5) {
            const auto* renderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
            if (renderer) {
                std::clog << "Graphics probe: " << renderer << '\n';
                result = IsSoftwareRenderer(renderer) ? 2 : 0;
            }
        }
        glfwDestroyWindow(window);
    }
    if (result == 1) {
        const char* description = nullptr;
        glfwGetError(&description);
        std::clog << "Graphics probe failed: "
                  << (description ? description : "OpenGL 4.5 unavailable") << '\n';
    }
    glfwTerminate();
    return result;
}

#ifdef __linux__
int runProbe(const std::string& vendor) {
    std::vector<std::string> environment;
    for (auto** entry = environ; *entry; ++entry) {
        const std::string_view value(*entry);
        if (!vendor.empty() && value.starts_with("__EGL_VENDOR_LIBRARY_FILENAMES=")) continue;
        environment.emplace_back(value);
    }
    if (!vendor.empty()) environment.push_back("__EGL_VENDOR_LIBRARY_FILENAMES=" + vendor);
    std::vector<char*> env;
    for (auto& entry : environment) env.push_back(entry.data());
    env.push_back(nullptr);
    auto executable = std::filesystem::read_symlink("/proc/self/exe").string();
    std::string argument(probeArgument);
    char* arguments[] = {executable.data(), argument.data(), nullptr};
    pid_t pid;
    const auto error = posix_spawn(&pid, executable.c_str(), nullptr, nullptr,
                                   arguments, env.data());
    if (error) {
        throw std::runtime_error(std::string("Cannot start graphics probe: ") + std::strerror(error));
    }
    int status = 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    for (;;) {
        const auto waited = waitpid(pid, &status, WNOHANG);
        if (waited == pid) break;
        if (waited < 0 && errno != EINTR) {
            throw std::runtime_error(std::string("Cannot wait for graphics probe: ") +
                                     std::strerror(errno));
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            std::clog << "Graphics probe timed out; rejecting candidate.\n";
            if (kill(pid, SIGKILL) < 0 && errno != ESRCH) {
                throw std::runtime_error("Cannot terminate the timed-out graphics probe.");
            }
            while (waitpid(pid, &status, 0) < 0) {
                if (errno != EINTR) throw std::runtime_error("Cannot reap the graphics probe.");
            }
            return 1;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (!WIFEXITED(status)) {
        std::clog << "Graphics probe terminated abnormally; rejecting candidate.\n";
        return 1;
    }
    return WEXITSTATUS(status);
}

bool hasGraphicsOverride() {
    for (const auto* name : {"__EGL_VENDOR_LIBRARY_FILENAMES",
                             "LIBGL_ALWAYS_SOFTWARE", "GALLIUM_DRIVER", "MESA_LOADER_DRIVER_OVERRIDE",
                             "DRI_PRIME", "__NV_PRIME_RENDER_OFFLOAD", "__GLX_VENDOR_LIBRARY_NAME"}) {
        if (std::getenv(name)) return true;
    }
    return false;
}
#endif
}

bool IsSoftwareRenderer(std::string_view renderer) {
    std::string lower(renderer);
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    for (const auto* marker : {"llvmpipe", "softpipe", "swrast", "software rasterizer",
                               "software renderer", "gdi generic", "swiftshader", "lavapipe"}) {
        if (lower.find(marker) != std::string::npos) return true;
    }
    return false;
}

int PrepareGraphicsStartup(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == probeArgument) return probeRenderer();
#ifdef __linux__
    if (hasGraphicsOverride()) {
        std::clog << "Graphics: respecting explicit driver/adapter environment override.\n";
        return -1;
    }
    // EGL caches vendor discovery. Isolate attempts so a failed/software context
    // cannot lock the application into that vendor for its lifetime.
    const auto defaultResult = runProbe({});
    if (defaultResult == 0) return -1;
    std::vector<std::filesystem::path> directories;
    if (const auto* configured = std::getenv("__EGL_VENDOR_LIBRARY_DIRS")) {
        std::string_view remaining(configured);
        while (!remaining.empty()) {
            const auto delimiter = remaining.find(':');
            const auto directory = remaining.substr(0, delimiter);
            if (!directory.empty()) directories.emplace_back(directory);
            if (delimiter == std::string_view::npos) break;
            remaining.remove_prefix(delimiter + 1);
        }
    }
    directories.emplace_back("/etc/glvnd/egl_vendor.d");
    directories.emplace_back("/usr/share/glvnd/egl_vendor.d");
    std::vector<std::filesystem::path> vendors;
    for (const auto& directory : directories) {
        if (!std::filesystem::exists(directory)) continue;
        for (const auto& entry : std::filesystem::directory_iterator(directory)) {
            if (entry.is_regular_file() && entry.path().extension() == ".json") {
                vendors.push_back(entry.path());
            }
        }
    }
    std::sort(vendors.begin(), vendors.end());
    vendors.erase(std::unique(vendors.begin(), vendors.end()), vendors.end());
    std::filesystem::path softwareFallback;
    const auto selectVendor = [](const std::filesystem::path& vendor) {
        if (setenv("__EGL_VENDOR_LIBRARY_FILENAMES", vendor.c_str(), 1) != 0) {
            throw std::runtime_error("Cannot select the OpenGL vendor.");
        }
    };
    for (const auto& vendor : vendors) {
        std::clog << "Graphics: trying EGL vendor " << vendor << '\n';
        const auto result = runProbe(vendor.string());
        if (result == 0) {
            selectVendor(vendor);
            std::clog << "Graphics: selected hardware EGL vendor " << vendor << '\n';
            return -1;
        }
        if (result == 2 && softwareFallback.empty()) softwareFallback = vendor;
    }
    if (defaultResult != 2 && !softwareFallback.empty()) {
        selectVendor(softwareFallback);
        std::clog << "Graphics warning: using software EGL vendor " << softwareFallback
                  << "; no accelerated OpenGL 4.5 context found. Dense grids may be slow.\n";
        return -1;
    }
    std::clog << "Graphics warning: no accelerated OpenGL 4.5 context found; "
                 "retaining the default renderer. Dense grids may be slow.\n";
#endif
    return -1;
}

void ReportGraphicsRenderer() {
    const auto text = [](GLenum name) {
        const auto* value = reinterpret_cast<const char*>(glGetString(name));
        if (!value) throw std::runtime_error("Cannot inspect the current OpenGL renderer.");
        return value;
    };
    std::clog << "OpenGL vendor: " << text(GL_VENDOR)
              << "\nOpenGL renderer: " << text(GL_RENDERER)
              << "\nOpenGL version: " << text(GL_VERSION) << '\n';
    if (IsSoftwareRenderer(text(GL_RENDERER))) {
        std::clog << "Graphics warning: software rendering is active; dense grids may be slow.\n";
    }
}
