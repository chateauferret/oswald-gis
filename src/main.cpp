#include <glad/gl.h>

#include <GLFW/glfw3.h>

#include "CameraController.hpp"
#include "ApplicationConfig.hpp"
#include "FileDialogTextures.hpp"
#include "GlobeRenderer.hpp"
#include "GraphicsStartup.hpp"
#include "MemoryStatusBar.hpp"
#include "ScrollInput.hpp"
#include "UIManager.hpp"
#ifdef OSWALD_AUTOMATION_HOST
#include "AutomationHost.hpp"
#endif

#include <imgui.h>

#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <future>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

namespace {

std::filesystem::path installationDirectory() {
#if defined(_WIN32)
    std::vector<wchar_t> buffer(32768);
    const auto length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (length == 0 || length == buffer.size()) {
        throw std::runtime_error("Cannot determine the application executable path.");
    }
    return std::filesystem::canonical(std::filesystem::path(std::wstring(buffer.data(), length))).parent_path();
#elif defined(__APPLE__)
    std::uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    std::vector<char> buffer(size);
    if (_NSGetExecutablePath(buffer.data(), &size) != 0) {
        throw std::runtime_error("Cannot determine the application executable path.");
    }
    return std::filesystem::canonical(buffer.data()).parent_path();
#elif defined(__linux__)
    return std::filesystem::canonical("/proc/self/exe").parent_path();
#else
    throw std::runtime_error("Cannot determine the application executable path on this platform.");
#endif
}

void reportGlfwError(int, const char* description) {
    std::cerr << "GLFW error: " << description << '\n';
}

void resizeFramebuffer(GLFWwindow*, int width, int height) {
    glViewport(0, 0, width, height);
}

struct GlfwSession {
    ~GlfwSession() { glfwTerminate(); }
};

CameraController* activeCamera = nullptr;
UIManager* activeUiManager = nullptr;
int navigationButton = -1;

void loadEditorFonts() {
    struct FontFile {
        const char* family;
        std::array<const char*, 3> paths;
    };
    constexpr std::array fonts{
        FontFile{"DejaVu Sans Mono", {"/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
            "/usr/share/fonts/TTF/DejaVuSansMono.ttf", "/usr/local/share/fonts/DejaVuSansMono.ttf"}},
        FontFile{"Liberation Mono", {"/usr/share/fonts/truetype/liberation/LiberationMono-Regular.ttf",
            "/usr/share/fonts/truetype/liberation2/LiberationMono-Regular.ttf", nullptr}},
        FontFile{"Noto Sans Mono", {"/usr/share/fonts/truetype/noto/NotoSansMono-Regular.ttf",
            "/usr/share/fonts/opentype/noto/NotoSansMono-Regular.ttf", nullptr}},
        FontFile{"Ubuntu Mono", {"/usr/share/fonts/truetype/ubuntu/UbuntuMono-R.ttf", nullptr, nullptr}},
    };
    auto* atlas = ImGui::GetIO().Fonts;
    for (const auto& font : fonts) {
        for (const auto* path : font.paths) {
            if (!path) continue;
            std::error_code error;
            if (!std::filesystem::is_regular_file(path, error)) continue;
            ImFontConfig config;
            std::snprintf(config.Name, sizeof(config.Name), "%s", font.family);
            if (!atlas->AddFontFromFileTTF(path, 16.0F, &config)) {
                throw std::runtime_error(std::string("Could not load editor font: ") + path);
            }
            break;
        }
    }
}

void mouseButton(GLFWwindow* window, int button, int action, int) {
    if (activeCamera == nullptr ||
        (button != GLFW_MOUSE_BUTTON_LEFT && button != GLFW_MOUSE_BUTTON_MIDDLE)) {
        return;
    }
    if (action == GLFW_RELEASE && button != navigationButton) {
        return;
    }
    if (action == GLFW_PRESS && button == GLFW_MOUSE_BUTTON_LEFT &&
        (navigationButton == GLFW_MOUSE_BUTTON_MIDDLE ||
         (activeUiManager != nullptr && activeUiManager->IsBrushActive()))) {
        return;
    }
    double x = 0.0;
    double y = 0.0;
    glfwGetCursorPos(window, &x, &y);
    int width = 0;
    int height = 0;
    glfwGetWindowSize(window, &width, &height);
    const bool captured = ImGui::GetCurrentContext() != nullptr && ImGui::GetIO().WantCaptureMouse;
    activeCamera->HandleMouseButton(action == GLFW_PRESS, x, y, glfwGetTime(), width, height,
                                    captured, button == GLFW_MOUSE_BUTTON_LEFT,
                                    button == GLFW_MOUSE_BUTTON_MIDDLE);
    navigationButton = action == GLFW_PRESS && !captured ? button : -1;
}

void cursorPosition(GLFWwindow* window, double x, double y) {
    if (activeCamera == nullptr || navigationButton != GLFW_MOUSE_BUTTON_MIDDLE) {
        return;
    }
    const bool down = glfwGetMouseButton(window, navigationButton) == GLFW_PRESS;
    const bool captured = ImGui::GetCurrentContext() != nullptr && ImGui::GetIO().WantCaptureMouse;
    activeCamera->HandleCursorPosition(x, y, down, captured);
}

void scroll(GLFWwindow* window, double xOffset, double yOffset) {
    if (activeCamera == nullptr) {
        ImGui_ImplGlfw_ScrollCallback(window, xOffset, yOffset);
        return;
    }
    const bool captured = ImGui::GetCurrentContext() != nullptr && ImGui::GetIO().WantCaptureMouse;
    const bool altDown = glfwGetKey(window, GLFW_KEY_LEFT_ALT) == GLFW_PRESS ||
                         glfwGetKey(window, GLFW_KEY_RIGHT_ALT) == GLFW_PRESS;
    const bool shiftDown = glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS ||
                           glfwGetKey(window, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS;
    const bool ctrlDown = glfwGetKey(window, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS ||
                          glfwGetKey(window, GLFW_KEY_RIGHT_CONTROL) == GLFW_PRESS;
    const auto [remainingX, remainingY] = RouteScroll(
        activeUiManager, *activeCamera, xOffset, yOffset, shiftDown, ctrlDown, altDown, captured);
    if (remainingX != 0.0 || remainingY != 0.0) {
        ImGui_ImplGlfw_ScrollCallback(window, remainingX, remainingY);
    }
}

struct ImGuiSession {
    explicit ImGuiSession(GLFWwindow* window) {
        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        ImGui::StyleColorsDark();
        loadEditorFonts();
        if (!ImGui_ImplGlfw_InitForOpenGL(window, true)) {
            ImGui::DestroyContext();
            throw std::runtime_error("Failed to initialize Dear ImGui GLFW backend.");
        }
        if (!ImGui_ImplOpenGL3_Init("#version 450 core")) {
            ImGui_ImplGlfw_Shutdown();
            ImGui::DestroyContext();
            throw std::runtime_error("Failed to initialize Dear ImGui OpenGL backend.");
        }
        textures_ = std::make_unique<FileDialogTextures>();
    }
    ~ImGuiSession() {
        textures_.reset();
        ImGui_ImplOpenGL3_Shutdown();
        ImGui_ImplGlfw_Shutdown();
        ImGui::DestroyContext();
    }
    void FlushFileDialogTextures() const { textures_->Flush(); }

private:
    std::unique_ptr<FileDialogTextures> textures_;
};

} // namespace

int runApplication() {
    const auto config = ApplicationConfig::Load(OSWALD_CONFIG_FILE);
    const auto installDirectory = installationDirectory();
    InitializeApplicationResourcesDirectory(
        ResolveApplicationResourcesDirectory(config.applicationResourcesDirectory, installDirectory),
        installDirectory / "resources/assets");
    glfwSetErrorCallback(reportGlfwError);
    if (glfwInit() != GLFW_TRUE) {
        std::cerr << "Failed to initialize GLFW.\n";
        return 1;
    }
    const GlfwSession session;

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);

    const std::unique_ptr<GLFWwindow, decltype(&glfwDestroyWindow)> window(
        glfwCreateWindow(1280, 800, "Oswald GIS", nullptr, nullptr), glfwDestroyWindow);
    if (window == nullptr) {
        std::cerr << "Failed to create an OpenGL 4.5 window.\n";
        return 1;
    }

    glfwMakeContextCurrent(window.get());
    glfwSwapInterval(1);

    if (gladLoadGL(glfwGetProcAddress) == 0) {
        std::cerr << "Failed to load OpenGL functions with GLAD.\n";
        return 1;
    }
    if (!GLAD_GL_VERSION_4_5) {
        std::cerr << "OpenGL 4.5 is not available.\n";
        return 1;
    }
    ReportGraphicsRenderer();

    glfwSetFramebufferSizeCallback(window.get(), resizeFramebuffer);
    CameraController camera;
    glfwSetMouseButtonCallback(window.get(), mouseButton);
    glfwSetCursorPosCallback(window.get(), cursorPosition);
    const ImGuiSession imgui(window.get());
    glfwSetScrollCallback(window.get(), scroll);

    int framebufferWidth = 0;
    int framebufferHeight = 0;
    glfwGetFramebufferSize(window.get(), &framebufferWidth, &framebufferHeight);
    resizeFramebuffer(window.get(), framebufferWidth, framebufferHeight);

    GridOptions gridOptions;
    gridOptions.relaxationIterations = 5;
    const auto& resources = ApplicationResourcesDirectory();
    UIManager ui(gridOptions, resources / "colormaps", true);
    activeCamera = &camera;
    activeUiManager = &ui;
    ui.SetCameraController(&camera);
    ui.SetBrushScriptDirectory(resources / "brushes");
    UIManager::StartupChoice startupChoice = UIManager::StartupChoice::Waiting;
    while (startupChoice == UIManager::StartupChoice::Waiting) {
        glfwPollEvents();
        if (glfwWindowShouldClose(window.get()) == GLFW_TRUE) {
            activeCamera = nullptr;
            activeUiManager = nullptr;
            return 0;
        }
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        startupChoice = ui.RenderStartup();
        glfwGetFramebufferSize(window.get(), &framebufferWidth, &framebufferHeight);
        glClearColor(0.06F, 0.08F, 0.12F, 1.0F);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        imgui.FlushFileDialogTextures();
        glfwSwapBuffers(window.get());
    }
    if (startupChoice == UIManager::StartupChoice::CloseOswald) {
        activeCamera = nullptr;
        activeUiManager = nullptr;
        return 0;
    }
    if (startupChoice == UIManager::StartupChoice::NewProject ||
        startupChoice == UIManager::StartupChoice::NewProjectFromMap) {
        gridOptions = ui.GetStartupGridOptions();
    }

    GridGenerationControl generationControl;
    auto gridFuture = std::async(std::launch::async, [&] {
        return std::make_unique<SphericalGrid>(gridOptions, &generationControl);
    });
    bool cancelRequested = false;
    while (gridFuture.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        glfwPollEvents();
        if (glfwWindowShouldClose(window.get()) == GLFW_TRUE) {
            generationControl.Cancel();
            break;
        }
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        const auto display = ImGui::GetIO().DisplaySize;
        ImGui::SetNextWindowPos(ImVec2(display.x * 0.5F, display.y * 0.5F),
                                ImGuiCond_Always, ImVec2(0.5F, 0.5F));
        ImGui::Begin("Generating Grid", nullptr,
                     ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings);
        ImGui::Text("Generating %zu points...", gridOptions.pointCount);
        ImGui::ProgressBar(generationControl.GetProgress(), ImVec2(320.0F, 0.0F));
        ImGui::BeginDisabled(cancelRequested);
        if (ImGui::Button("Cancel")) {
            generationControl.Cancel();
            cancelRequested = true;
        }
        ImGui::EndDisabled();
        if (cancelRequested) {
            ImGui::SameLine();
            ImGui::TextUnformatted("Cancelling after the current stage.");
        }
        ImGui::End();
        glfwGetFramebufferSize(window.get(), &framebufferWidth, &framebufferHeight);
        glClearColor(0.06F, 0.08F, 0.12F, 1.0F);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        imgui.FlushFileDialogTextures();
        glfwSwapBuffers(window.get());
    }
    if (generationControl.IsCancelled()) {
        try {
            gridFuture.get();
        } catch (const GridGenerationCancelled&) {
        }
        return 0;
    }
    auto grid = gridFuture.get();
    const auto snapshot = grid->GetSnapshot();
    std::cout << "Generated " << snapshot->GetVertices().size() << " vertices and "
              << snapshot->GetTriangleIndices().size() / 3 << " spherical faces.\n"
              << std::flush;

    GlobeRenderer renderer(ApplicationShadersDirectory());
    renderer.UploadGrid(*snapshot);
    renderer.SetColorMap(ColorMap::Load(resources / "colormaps/default.map"));
    renderer.SetSelectionColorMap(ColorMap::Load(resources / "colormaps/grayscale.map"));
    renderer.SetDensityColorMap(ColorMap::Load(resources / "colormaps/density.map"));
    ui.StartStartupAction(startupChoice, *grid, renderer);
#ifdef OSWALD_AUTOMATION_HOST
    auto automationOperations = ui.CreateOperationsService(*grid, renderer);
    automation::Host automationHost(automationOperations, config, [](std::string_view message) {
        std::cerr << "Automation: " << message << '\n';
    }, [&ui] { return ui.TryBeginAutomationEdit(); }, [&ui] { ui.EndAutomationEdit(); },
       std::filesystem::canonical("/proc/self/exe").parent_path() / "oswald_native_worker");
    automationHost.EnableDataValueInput();
    automationHost.SetGeolocationQuery([&camera] {
        const auto location = camera.GetCenterGeolocation();
        return std::pair{location.x, location.y};
    });
    ui.SetAutomationHost(&automationHost);
#endif
    MemoryStatusBar memoryStatusBar;
    double previousTime = glfwGetTime();

    while (true) {
        if (glfwWindowShouldClose(window.get()) == GLFW_TRUE) {
            if (!ui.IsAutomationEditActive() && ui.CloseMacroEditor()) break;
            glfwSetWindowShouldClose(window.get(), GLFW_FALSE);
        }
        const double currentTime = glfwGetTime();
        const float deltaSeconds = static_cast<float>(std::max(0.0, currentTime - previousTime));
        previousTime = currentTime;
        camera.Update(deltaSeconds);
        glfwPollEvents();
#ifdef OSWALD_AUTOMATION_HOST
        automationHost.Pump();
#endif
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        try {
            if (ui.Render(*grid, renderer, camera.GetModelMatrix(), camera.GetZoom())) {
                glfwSetWindowShouldClose(window.get(), GLFW_TRUE);
            }
        } catch (const std::exception& error) {
            // Keep the application alive: report the error, then unwind any ImGui windows and
            // stacks the interrupted frame left open so the frame can still be rendered.
            std::cerr << "Oswald GIS error: " << error.what() << '\n';
            ImGui::ErrorCheckEndFrameRecover(nullptr);
        }

        glfwGetFramebufferSize(window.get(), &framebufferWidth, &framebufferHeight);
        glClearColor(0.06F, 0.08F, 0.12F, 1.0F);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        renderer.Draw(framebufferWidth, framebufferHeight, camera.GetModelMatrix(), camera.GetZoom());
        memoryStatusBar.Render(ui.GetUndoStack(), &renderer);
        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        imgui.FlushFileDialogTextures();

        glfwSwapBuffers(window.get());
    }

    activeCamera = nullptr;
    activeUiManager = nullptr;
    return 0;
}

int main(int argc, char** argv) {
    try {
        const auto probe = PrepareGraphicsStartup(argc, argv);
        if (probe >= 0) return probe;
        return runApplication();
    } catch (const std::exception& error) {
        std::cerr << "Oswald GIS failed: " << error.what() << '\n';
        return 1;
    }
}
