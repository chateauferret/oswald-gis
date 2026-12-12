#include "UIManager.hpp"
#include "BrushScriptFile.hpp"
#include "MemoryStatusBar.hpp"
#include "ProjectFile.hpp"
#include "ScrollInput.hpp"

#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

class UIManagerTestAccess {
public:
    static BrushSettings& brush(UIManager& ui) { return ui.brushTools_.GetSettings(); }
    static SelectionSettings& selection(UIManager& ui) { return ui.selectionSettings_; }
    static StampSettings& stamp(UIManager& ui) { return ui.stampSettings_; }
    static double scale(const UIManager& ui) { return ui.stampScale_; }
    static bool pasteActive(const UIManager& ui) { return ui.pasteActive_; }
    static int transformMode(const UIManager& ui) { return static_cast<int>(ui.transformMode_); }
    static double transformScale(const UIManager& ui) { return ui.pasteScale_; }
    static double transformRotation(const UIManager& ui) { return ui.pasteRotation_; }
    static glm::dvec3 transformCentre(const UIManager& ui) { return ui.pasteCentre_; }
    static bool flipLongitude(const UIManager& ui) { return ui.pasteFlipLongitude_; }
    static bool flipLatitude(const UIManager& ui) { return ui.pasteFlipLatitude_; }
    static GLuint editBufferTexture(const UIManager& ui) { return ui.editBufferTexture_; }
    static bool brushActive(const UIManager& ui) { return ui.brushTools_.IsActive(); }
    static ScriptedBrushTool& scriptedBrush(UIManager& ui) {
        return dynamic_cast<ScriptedBrushTool&>(ui.brushTools_.GetSelectedTool());
    }
    static void setBrushActive(UIManager& ui, bool active) {
        ui.brushTools_.SetActive(active);
    }
    static void renderBrush(UIManager& ui, SphericalGrid& grid, GlobeRenderer& renderer) {
        ui.RenderBrushPanel(grid, renderer);
    }
    static void renderSelection(UIManager& ui) { ui.RenderSelectionPanel(); }
    static void renderStamp(UIManager& ui, const SphericalGrid& grid) { ui.RenderStampPanel(grid); }
    static void renderEditActions(UIManager& ui, SphericalGrid& grid, GlobeRenderer& renderer) {
        ui.RenderEditActions(grid, renderer, false);
    }
    static void fillSelection(UIManager& ui, SphericalGrid& grid, GlobeRenderer& renderer) {
        ui.FillSelection(grid, renderer);
    }
    static void applyFilter(UIManager& ui, const Filter& filter, SphericalGrid& grid,
                            GlobeRenderer& renderer) {
        ui.ApplyTerrainFilter(filter, grid, renderer);
    }
    static void syncLayers(UIManager& ui, SphericalGrid& grid, GlobeRenderer& renderer) {
        ui.SyncLayerStack(grid, renderer);
    }
    static void renderLayers(UIManager& ui, SphericalGrid& grid, GlobeRenderer& renderer) {
        ui.RenderLayerPanel(grid, renderer);
    }
    static void openLayerProperties(UIManager& ui, ElevationLayer& layer) {
        ui.OpenLayerProperties(layer);
    }
    static const std::string& layerError(const UIManager& ui) { return ui.layerError_; }
    static bool layerSelected(const UIManager& ui, const std::string& name) {
        return ui.selectedLayerNames_.count(name) != 0;
    }
    static const std::string& propertiesName(const UIManager& ui) {
        return ui.propertiesLayerNameBuffer_;
    }
    static const auto& layerAnchor(const UIManager& ui) { return ui.layerSelectionAnchor_; }
    static void processBrush(UIManager& ui, SphericalGrid& grid, GlobeRenderer& renderer) {
        ui.ProcessBrushInput(grid, renderer, glm::mat4(1.0F), 1.0F);
    }
    static void setStamp(UIManager& ui, StampRaster image) {
        ui.stampImage_ = std::move(image);
        ui.stampActive_ = true;
    }
    static void processStamp(UIManager& ui, SphericalGrid& grid, GlobeRenderer& renderer) {
        ui.ProcessStampInput(grid, renderer, glm::mat4(1.0F), 1.0F);
    }
    static UndoStack& history(UIManager& ui) { return ui.undoStack_; }
};

namespace {

void check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

struct GlfwSession {
    GlfwSession() {
        glfwSetErrorCallback([](int, const char* message) {
            std::cerr << "GLFW: " << message << '\n';
        });
        check(glfwInit(), "UI test requires a working display and GLFW.");
    }
    ~GlfwSession() { glfwTerminate(); }
};

struct ImGuiSession {
    ImGuiSession() {
        ImGui::CreateContext();
        auto& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        io.DisplaySize = ImVec2(1280.0F, 800.0F);
        io.DeltaTime = 1.0F / 60.0F;
        unsigned char* pixels = nullptr;
        int width = 0;
        int height = 0;
        io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    }
    ~ImGuiSession() { ImGui::DestroyContext(); }
};

std::string renderMemoryStatusBar(MemoryStatusBar& statusBar, const UndoStack& history,
                                  const GlobeRenderer* renderer = nullptr) {
    std::string text;
    auto& io = ImGui::GetIO();
    io.ClipboardUserData = &text;
    io.SetClipboardTextFn = [](void* data, const char* value) {
        *static_cast<std::string*>(data) = value;
    };
    ImGui::NewFrame();
    ImGui::LogToClipboard();
    statusBar.Render(history, renderer);
    ImGui::Render();
    io.SetClipboardTextFn = nullptr;
    io.ClipboardUserData = nullptr;
    return text;
}

void testMemoryStatusBar() {
    const ImGuiSession imgui;
    MemoryStatusBar statusBar;
    const UndoStack history;
    const auto frame = [&](float width) {
        ImGui::GetIO().DisplaySize = ImVec2(width, 600.0F);
        const auto text = renderMemoryStatusBar(statusBar, history);
        const auto* bar = ImGui::FindWindowByName("##MemoryStatusBar");
        check(bar && bar->Active && bar->Pos.x == 0.0F && bar->Size.x == width &&
              bar->Pos.y + bar->Size.y == 600.0F,
              "Memory status bar did not span the bottom of the window.");
#ifdef __linux__
        check(text.find("CPU RAM: ") != std::string::npos &&
              text.find(" / ") != std::string::npos &&
              text.find(" MiB") != std::string::npos &&
              text.find("Oswald RAM: unavailable") == std::string::npos &&
              text.find("Oswald RAM: ") != std::string::npos,
              "Expected numeric used and total Linux RAM readings.");
#endif
        return std::pair{text, bar->Size.y};
    };

    const auto [firstText, wideHeight] = frame(800.0F);
    check(firstText.find("GPU VRAM: unavailable") != std::string::npos,
          "Expected an unavailable VRAM indication without a GL driver.");
    const auto [narrowText, narrowHeight] = frame(250.0F);
    check(narrowText.find("GPU VRAM: unavailable") != std::string::npos &&
          narrowHeight > wideHeight,
          "Expected both readouts to fit on separate lines in a narrow window.");
}

struct TemporaryDirectory {
    std::filesystem::path original = std::filesystem::current_path();
    std::filesystem::path path = std::filesystem::temp_directory_path() /
        ("oswald-dialog-test-" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));

    TemporaryDirectory() {
        std::filesystem::create_directories(path / "images");
        std::ofstream output(path / "images" / "white raster##1.PPM", std::ios::binary);
        output << "P6\n2 1\n255\n";
        for (int i = 0; i < 6; ++i) {
            output.put(static_cast<char>(255));
        }
        output.close();
        check(static_cast<bool>(output), "Could not write dialog raster fixture.");
        std::ofstream(path / "images" / "broken.png") << "not an image";
        std::ofstream(path / "images" / "unsupported.xyz") << "not supported";
        std::filesystem::current_path(path);
    }
    ~TemporaryDirectory() {
        std::error_code error;
        std::filesystem::current_path(original, error);
        if (error) {
            std::cerr << "Dialog test working directory cleanup failed: " << error.message() << '\n';
            return;
        }
        std::filesystem::remove_all(path, error);
        if (error) {
            std::cerr << "Dialog test cleanup failed: " << error.message() << '\n';
        }
    }
};

auto createTestWindow() {
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    std::unique_ptr<GLFWwindow, decltype(&glfwDestroyWindow)> window(
        glfwCreateWindow(256, 256, "Oswald dialog test", nullptr, nullptr), glfwDestroyWindow);
    check(window != nullptr, "Cannot create UI test OpenGL context.");
    glfwMakeContextCurrent(window.get());
    check(gladLoadGL(glfwGetProcAddress) != 0 && GLAD_GL_VERSION_4_5,
          "UI test requires OpenGL 4.5.");
    return window;
}

void testMemoryStatusBarWithDriver() {
    const GlfwSession glfw;
    const auto window = createTestWindow();
    const ImGuiSession imgui;
    GlobeRenderer renderer(std::filesystem::path(OSWALD_RESOURCE_DIR) / "shaders");
    const SphericalGridSnapshot small({1000, 0.0, 42});
    const SphericalGridSnapshot large({2000, 0.0, 42});
    renderer.UploadGrid(small);

    class ResizeCommand final : public UndoableCommand {
    public:
        ResizeCommand(GlobeRenderer& renderer, const SphericalGridSnapshot& before,
                      const SphericalGridSnapshot& after)
            : renderer_(renderer), before_(before), after_(after) {}
        void redo() override { renderer_.UploadGrid(after_); }
        void undo() override { renderer_.UploadGrid(before_); }

    private:
        GlobeRenderer& renderer_;
        const SphericalGridSnapshot& before_;
        const SphericalGridSnapshot& after_;
    };

    UndoStack history;
    MemoryStatusBar statusBar;
    const auto render = [&] { return renderMemoryStatusBar(statusBar, history, &renderer); };
    const auto text = render();
    const auto gpuPosition = text.find("GPU VRAM: ");
    check(gpuPosition != std::string::npos, "Expected a GPU memory readout.");
    GLint total = 0;
    GLint available = -1;
    if (GLAD_GL_NVX_gpu_memory_info) {
        glGetIntegerv(GL_GPU_MEMORY_INFO_DEDICATED_VIDMEM_NVX, &total);
        glGetIntegerv(GL_GPU_MEMORY_INFO_CURRENT_AVAILABLE_VIDMEM_NVX, &available);
    }
    if (total > 0 && available >= 0 && available <= total) {
        const auto gpuText = std::string_view(text).substr(gpuPosition);
        check(gpuText.find(" / ") != std::string_view::npos &&
              gpuText.find(" MiB") != std::string_view::npos,
              "Expected numeric used and total GPU memory readings.");
    } else {
        check(text.find("GPU VRAM: unavailable") != std::string::npos,
              "Expected unavailable VRAM indication for unsupported counters.");
    }

    const auto terrainMiB = [](const std::string& labels) {
        constexpr std::string_view prefix = "Terrain buffers: ";
        const auto pos = labels.find(prefix);
        check(pos != std::string::npos, "Expected a terrain buffer readout.");
        return std::stod(labels.substr(pos + prefix.size()));
    };
    const auto pointCount = [](const std::string& labels) {
        constexpr std::string_view prefix = "Data points: ";
        const auto pos = labels.find(prefix);
        check(pos != std::string::npos, "Expected a data point count readout.");
        return std::stoull(labels.substr(pos + prefix.size()));
    };
    const auto smallMiB = terrainMiB(text);
    check(smallMiB > 0.0 && pointCount(text) == small.GetVertices().size(),
          "A loaded terrain must report buffer allocations and its data point count.");
    history.Execute(std::make_unique<ResizeCommand>(renderer, small, large));
    const auto edited = render();
    check(terrainMiB(edited) > smallMiB &&
          pointCount(edited) == large.GetVertices().size() &&
          edited.find("Undo: 1 / Redo: 0") != std::string::npos,
          "A larger mesh and new undo entry must be reflected without waiting.");
    check(history.Undo() && terrainMiB(render()) == smallMiB &&
          pointCount(render()) == small.GetVertices().size(),
          "Undo must immediately reflect the smaller mesh.");
    check(render().find("Undo: 0 / Redo: 1") != std::string::npos,
          "Undo must immediately expose the redo entry.");
    check(history.Redo() && terrainMiB(render()) == terrainMiB(edited) &&
          pointCount(render()) == large.GetVertices().size(),
          "Redo must immediately reflect the larger mesh.");
    renderer.UploadGrid(small);
    history.Clear();
    const auto cleared = render();
    check(terrainMiB(cleared) == smallMiB && cleared.find("Undo: 0 / Redo: 0") != std::string::npos,
          "Replacing the grid and clearing history must refresh the bar immediately.");
    renderer.UploadGrid(large);
    history.Clear();
    check(terrainMiB(render()) == terrainMiB(edited),
          "Grid replacement must refresh the bar even if history was already empty.");
}

void testLayerCardBorders() {
    const GlfwSession glfw;
    const auto window = createTestWindow();
    GlobeRenderer renderer(std::filesystem::path(OSWALD_RESOURCE_DIR) / "shaders");
    SphericalGrid grid({1000, 0.0, 42});
    renderer.UploadGrid(*grid.GetSnapshot());
    grid.AddElevationLayer("Top", "default.map", "grayscale.map");
    UIManager ui(grid.GetSnapshot()->GetOptions(),
                 std::filesystem::path(OSWALD_RESOURCE_DIR) / "assets/colormaps");
    const ImGuiSession imgui;
    ImGui::GetStyle().Colors[ImGuiCol_TextDisabled] = ImVec4(0.82F, 0.63F, 0.24F, 1.0F);
    ImGui::GetStyle().Colors[ImGuiCol_Text] = ImVec4(0.70F, 0.87F, 0.91F, 1.0F);
    const auto borderColor = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    const auto activeColor = ImGui::GetColorU32(ImVec4(1, 1, 1, 1));
    float width = 500.0F;
    const auto frame = [&] {
        ImGui::NewFrame();
        ImGui::SetNextWindowSize(ImVec2(width, 420.0F), ImGuiCond_Always);
        UIManagerTestAccess::renderLayers(ui, grid, renderer);
        ImGui::Render();
    };

    for (const float panelWidth : {500.0F, 300.0F}) {
        width = panelWidth;
        ImGui::GetIO().AddMousePosEvent(-1.0F, -1.0F);
        frame();
        frame();
        auto* panel = ImGui::FindWindowByName("Layers");
        check(panel && panel->Active, "Layer panel is not visible.");
        float left = std::numeric_limits<float>::max();
        float right = std::numeric_limits<float>::lowest();
        std::vector<float> ys;
        for (const auto& vertex : panel->DrawList->VtxBuffer) {
            if (vertex.col == borderColor || vertex.col == activeColor) {
                left = std::min(left, vertex.pos.x);
                right = std::max(right, vertex.pos.x);
                ys.push_back(vertex.pos.y);
            }
        }
        check(right - left > panelWidth - 40.0F,
              "Layer borders do not span the available panel width.");
        std::sort(ys.begin(), ys.end());
        std::vector<std::pair<float, float>> edges;
        for (float y : ys) {
            if (edges.empty() || y - edges.back().second > ImGui::GetFontSize() * 2.0F) {
                edges.emplace_back(y, y);
            } else {
                edges.back().second = y;
            }
        }
        check(edges.size() == 3 && edges[0].second < edges[1].first &&
                  edges[1].first < edges[1].second && edges[1].second < edges[2].first,
              "Layer cards do not have separate enclosing borders.");

        const auto titleId = ImHashStr("##layer", 0, panel->GetID(0));
        bool foundTitle = false;
        for (float y = edges[0].second + 2.0F; y < edges[1].first; y += 2.0F) {
            ImGui::GetIO().AddMousePosEvent(right - 10.0F, y);
            frame();
            if (ImGui::GetCurrentContext()->HoveredId == titleId) {
                foundTitle = true;
                break;
            }
        }
        check(foundTitle, "Layer title does not extend inside the card's right border.");
        const auto hasBorder = [&](ImU32 color, float top, float bottom) {
            return std::ranges::any_of(panel->DrawList->VtxBuffer,
                [&](const ImDrawVert& vertex) {
                    return vertex.col == color && vertex.pos.x < left + 6.0F &&
                           vertex.pos.y > top && vertex.pos.y < bottom;
                });
        };
        check(hasBorder(activeColor, edges[0].first - 2.0F, edges[1].first) &&
                  hasBorder(borderColor, edges[1].second, edges[2].second + 2.0F) &&
                  !hasBorder(activeColor, edges[1].second, edges[2].second + 2.0F),
              "Only the active layer must have a white border.");
        grid.SetActiveLayer("Elevation");
        frame();
        check(hasBorder(borderColor, edges[0].first - 2.0F, edges[1].first) &&
                  hasBorder(activeColor, edges[1].second, edges[2].second + 2.0F),
              "White border did not follow the active layer.");
        grid.DeactivateActiveLayer();
        frame();
        check(hasBorder(borderColor, edges[0].first - 2.0F, edges[1].first) &&
                  hasBorder(borderColor, edges[1].second, edges[2].second + 2.0F) &&
                  !hasBorder(activeColor, edges[0].first - 2.0F, edges[2].second + 2.0F),
              "A layer retained the active border when no layer was active.");
        grid.SetActiveLayer("Top");
        frame();

        ImGui::GetIO().AddMousePosEvent(right - 3.0F, edges[1].first - 3.0F);
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
        frame();
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, false);
        frame();
        const auto& popups = ImGui::GetCurrentContext()->OpenPopupStack;
        check(!popups.empty() && popups.back().PopupId == panel->GetID("Layer Operations"),
              "Right-clicking within the layer border did not open its context menu.");
        ImGui::ClosePopupsOverWindow(nullptr, false);
        frame();
    }
}

void testLayerNames() {
    const GlfwSession glfw;
    const auto window = createTestWindow();
    GlobeRenderer renderer(std::filesystem::path(OSWALD_RESOURCE_DIR) / "shaders");
    SphericalGrid grid({1000, 0.0, 42});
    renderer.UploadGrid(*grid.GetSnapshot());
    auto& top = grid.AddElevationLayer("Top", "default.map", "grayscale.map");
    UIManager ui(grid.GetSnapshot()->GetOptions(),
                 std::filesystem::path(OSWALD_RESOURCE_DIR) / "assets/colormaps");
    const ImGuiSession imgui;
    auto& io = ImGui::GetIO();
    std::string logged;
    bool capture = false;
    io.ClipboardUserData = &logged;
    io.SetClipboardTextFn = [](void* data, const char* text) {
        *static_cast<std::string*>(data) = text;
    };
    const auto frame = [&] {
        ImGui::NewFrame();
        if (capture) ImGui::LogToClipboard();
        ImGui::SetNextWindowSize(ImVec2(500.0F, 420.0F), ImGuiCond_Always);
        UIManagerTestAccess::renderLayers(ui, grid, renderer);
        ImGui::Render();
    };
    const auto key = [&](ImGuiKey code) {
        io.AddKeyEvent(code, true);
        frame();
        io.AddKeyEvent(code, false);
        frame();
    };
    const auto locate = [&](ImGuiWindow* panel, ImGuiID id) {
        for (float y = panel->InnerRect.Min.y + 3; y < panel->InnerRect.Max.y; y += 4) {
            for (float x = panel->InnerRect.Min.x + 4; x < panel->InnerRect.Max.x; x += 6) {
                io.AddMousePosEvent(x, y);
                frame();
                if (ImGui::GetCurrentContext()->HoveredId == id) {
                    return ImVec2(x, y);
                }
            }
        }
        throw std::runtime_error("Layer name test could not locate a control.");
    };
    const auto click = [&](ImVec2 point) {
        io.AddMousePosEvent(point.x, point.y);
        frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
    };
    const auto replaceText = [&](const char* text) {
        io.AddKeyEvent(ImGuiMod_Ctrl, true);
        key(ImGuiKey_A);
        io.AddKeyEvent(ImGuiMod_Ctrl, false);
        io.AddInputCharactersUTF8(text);
        frame();
    };
    frame();
    frame();
    auto* panel = ImGui::FindWindowByName("Layers");
    check(panel && panel->Active, "Layer panel is not visible.");
    auto point = locate(panel, ImHashStr("##layer", 0, panel->GetID(0)));
    click(point);
    click(point);
    frame();
    check(ImGui::GetCurrentContext()->ActiveId ==
              ImHashStr("##LayerName", 0, panel->GetID(0)),
          "Double-click did not focus the inline name editor.");
    replaceText("Terrain");
    check(top.GetName() == "Top", "Inline rename committed before focus was lost.");
    key(ImGuiKey_Enter);
    check(top.GetName() == "Terrain" && UIManagerTestAccess::layerSelected(ui, "Terrain") &&
              UIManagerTestAccess::layerAnchor(ui) == "Terrain",
          "Inline rename did not update the layer and selection references.");

    UIManagerTestAccess::openLayerProperties(ui, top);
    frame();
    frame();
    auto* properties = ImGui::FindWindowByName("Layer Properties");
    check(properties && properties->Active, "Layer properties did not open.");
    check(UIManagerTestAccess::propertiesName(ui) == "Terrain",
          "Properties did not display the name committed inline.");
    point = locate(properties, properties->GetID("Layer Name"));
    point.x += 20.0F;
    point.y += 5.0F;
    click(point);
    replaceText("Mountains");
    check(top.GetName() == "Terrain", "Properties rename committed before focus was lost.");
    frame();
    capture = true;
    frame();
    capture = false;
    check(logged.find("Mountains") != std::string::npos &&
              logged.find("Terrain") == std::string::npos,
          "Layer list did not show the name being edited in properties.");
    key(ImGuiKey_Enter);
    check(top.GetName() == "Mountains" &&
              UIManagerTestAccess::layerSelected(ui, "Mountains") &&
              UIManagerTestAccess::layerAnchor(ui) == "Mountains",
          "Properties rename did not update the layer and selection references.");
    click(point);
    replaceText("Elevation");
    key(ImGuiKey_Enter);
    check(top.GetName() == "Mountains" && !UIManagerTestAccess::layerError(ui).empty(),
          "Duplicate name was not rejected and reported.");
    frame();
    check(UIManagerTestAccess::propertiesName(ui) == "Mountains",
          "Rejected name was not restored in properties.");
    point = locate(properties, properties->GetID("Close"));
    click(point);
    check(ImGui::GetCurrentContext()->OpenPopupStack.empty(),
          "Layer properties did not close.");
    frame();
    point = locate(panel, ImHashStr("##layer", 0, panel->GetID(0)));
    click(point);
    click(point);
    frame();
    check(ImGui::GetCurrentContext()->ActiveId ==
              ImHashStr("##LayerName", 0, panel->GetID(0)),
          "Renamed layer could not be edited inline.");
    io.AddKeyEvent(ImGuiMod_Ctrl, true);
    key(ImGuiKey_A);
    io.AddKeyEvent(ImGuiMod_Ctrl, false);
    io.AddInputCharactersUTF8("Summit");
    frame();
    click(ImVec2(panel->Pos.x + 10.0F, panel->Pos.y + 10.0F));
    check(top.GetName() == "Summit", "Inline name did not commit on focus loss.");
    UIManagerTestAccess::openLayerProperties(ui, top);
    frame();
    frame();
    check(ImGui::FindWindowByName("Layer Properties")->Active,
          "Properties could not reopen after an inline rename.");
    check(UIManagerTestAccess::propertiesName(ui) == "Summit",
          "Properties name did not reflect the latest inline rename.");
    const std::string longName = std::string(150, 'a') + "##tail";
    grid.RenameLayer("Summit", longName);
    frame();
    check(UIManagerTestAccess::propertiesName(ui) == longName,
          "Properties truncated or retained a stale layer name.");
    capture = true;
    frame();
    capture = false;
    check(logged.find(longName) != std::string::npos,
          "Layer list did not display the full layer name including ##.");
}

void testLayerDisplayControls() {
    const GlfwSession glfw;
    const auto window = createTestWindow();
    GlobeRenderer renderer(std::filesystem::path(OSWALD_RESOURCE_DIR) / "shaders");
    SphericalGrid grid({1000, 0.0, 42});
    renderer.UploadGrid(*grid.GetSnapshot());
    auto& layer = grid.GetElevationLayer();
    UIManager ui(grid.GetSnapshot()->GetOptions(),
                 std::filesystem::path(OSWALD_RESOURCE_DIR) / "assets/colormaps");
    const ImGuiSession imgui;
    auto& io = ImGui::GetIO();
    std::string logged;
    bool capture = false;
    io.ClipboardUserData = &logged;
    io.SetClipboardTextFn = [](void* data, const char* text) {
        *static_cast<std::string*>(data) = text;
    };
    const auto frame = [&] {
        ImGui::NewFrame();
        if (capture) ImGui::LogToClipboard();
        ImGui::SetNextWindowSize(ImVec2(500.0F, 680.0F), ImGuiCond_Always);
        UIManagerTestAccess::renderLayers(ui, grid, renderer);
        ImGui::Render();
    };
    const auto locate = [&](ImGuiWindow* panel, ImGuiID id) {
        for (float y = panel->InnerRect.Min.y + 3; y < panel->InnerRect.Max.y; y += 4) {
            for (float x = panel->InnerRect.Min.x + 4; x < panel->InnerRect.Max.x; x += 8) {
                io.AddMousePosEvent(x, y);
                frame();
                if (ImGui::GetCurrentContext()->HoveredId == id) return ImVec2(x, y + 3.0F);
            }
        }
        throw std::runtime_error("Layer display control was not interactive.");
    };
    const auto click = [&](ImVec2 point) {
        io.AddMousePosEvent(point.x, point.y);
        frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
    };
    const auto choose = [&](ImGuiWindow* panel, ImGuiID comboId, const char* option) {
        click(locate(panel, comboId));
        auto* popup = ImGui::FindWindowByName("##Combo_00");
        check(popup && popup->Active, "Layer control combo did not open.");
        click(locate(popup, popup->GetID(option)));
    };
    frame();
    frame();
    auto* panel = ImGui::FindWindowByName("Layers");
    check(panel && panel->Active, "Layer panel is not visible.");
    const auto item = [&](const char* label) { return ImHashStr(label, 0, panel->GetID(0)); };

    auto slider = locate(panel, item("##Opacity"));
    const auto mapControl = locate(panel, item("##SelectedColourMap"));
    const auto blendControl = locate(panel, item("##BlendMode"));
    const float rowHeight = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y;
    check(std::abs(mapControl.x - slider.x) < 8.0F &&
              std::abs(blendControl.x - slider.x) < 8.0F &&
              std::abs(mapControl.y - slider.y - rowHeight) < 5.0F &&
              std::abs(blendControl.y - mapControl.y - rowHeight) < 5.0F,
          "Layer controls are not aligned in consecutive compact rows.");
    io.AddMousePosEvent(panel->Pos.x + 5.0F, panel->Pos.y + 5.0F);
    frame();
    capture = true;
    frame();
    capture = false;
    check(logged.find("default.map") == std::string::npos,
          "Colour map name was displayed in the combo preview.");
    io.AddMousePosEvent(mapControl.x, mapControl.y);
    frame();
    capture = true;
    frame();
    capture = false;
    check(logged.find("default.map") != std::string::npos,
          "Colour map name was not displayed in the hover tooltip.");
    const auto defaultMap = ColorMap::Load(std::filesystem::path(OSWALD_RESOURCE_DIR) /
                                           "assets/colormaps/default.map");
    const auto stops = defaultMap.GetStops();
    const ImU32 firstColor = ImGui::GetColorU32(
        ImVec4(stops.front().y, stops.front().z, stops.front().w, 1.0F));
    const ImU32 lastColor = ImGui::GetColorU32(
        ImVec4(stops.back().y, stops.back().z, stops.back().w, 1.0F));
    bool firstFound = false;
    bool lastFound = false;
    for (const auto& vertex : panel->DrawList->VtxBuffer) {
        if (vertex.pos.y >= mapControl.y - 5.0F &&
            vertex.pos.y <= mapControl.y + ImGui::GetFrameHeight()) {
            firstFound |= vertex.col == firstColor;
            lastFound |= vertex.col == lastColor;
        }
    }
    check(firstFound && lastFound, "Colour map preview did not draw the gradient endpoints.");
    slider.x += 120.0F;
    click(slider);
    check(layer.GetOpacity() > 0.1F && layer.GetOpacity() < 0.9F,
          "List opacity slider did not change layer opacity.");
    const float listOpacity = layer.GetOpacity();
    choose(panel, item("##SelectedColourMap"), "density.map");
    check(layer.GetColorMap() == "density.map" && layer.GetSelectionColorMap() == "grayscale.map",
          "List colour map did not change the selected-region map.");
    io.AddMousePosEvent(mapControl.x, mapControl.y);
    frame();
    capture = true;
    frame();
    capture = false;
    check(logged.find("density.map") != std::string::npos,
          "Colour map tooltip did not update after changing the map.");
    choose(panel, item("##BlendMode"), "Custom");
    check(layer.GetBlendMode() == LayerBlendMode::Custom,
          "List blend control did not select Custom.");
    const auto customButton = locate(panel, item("..."));
    click(customButton);
    check(ImGui::GetCurrentContext()->OpenPopupStack.empty(),
          "Custom blend button unexpectedly opened a dialog.");
    choose(panel, item("##BlendMode"), "Replace");
    io.AddMousePosEvent(customButton.x, customButton.y);
    frame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    frame();
    check(ImGui::GetCurrentContext()->ActiveId != item("..."),
          "Custom blend button was enabled for a non-Custom blend.");
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    frame();
    choose(panel, item("##BlendMode"), "Custom");

    UIManagerTestAccess::openLayerProperties(ui, layer);
    frame();
    frame();
    auto* properties = ImGui::FindWindowByName("Layer Properties");
    check(properties && properties->Active && layer.GetOpacity() == listOpacity,
          "Properties did not open with the list's opacity.");
    choose(properties, properties->GetID("##BlendMode"), "Minimum");
    check(layer.GetBlendMode() == LayerBlendMode::Minimum,
          "Properties blend control did not update the layer.");
    slider = locate(properties, properties->GetID("##Opacity"));
    slider.x += 150.0F;
    click(slider);
    check(layer.GetOpacity() != listOpacity, "Properties opacity slider did not update the layer.");
    choose(properties, properties->GetID("##SelectedColourMap"), "default.map");
    check(layer.GetColorMap() == "default.map",
          "Properties colour map did not update the layer.");
    click(locate(properties, properties->GetID("Close")));
    frame();
    choose(panel, item("##BlendMode"), "Maximum");
    check(layer.GetBlendMode() == LayerBlendMode::Maximum,
          "List blend control did not reflect the properties change.");
}

void testDialog(bool densityOnly, bool stampOnly = false, bool brushScrollOnly = false,
                bool editBufferDragOnly = false, bool affineOnly = false,
                bool layerExportOnly = false) {
    const GlfwSession glfw;
    const auto window = createTestWindow();
    GlobeRenderer renderer(std::filesystem::path(OSWALD_RESOURCE_DIR) / "shaders");
    SphericalGrid grid({1000, 0.0, 42});
    renderer.UploadGrid(*grid.GetSnapshot());
    UIManager ui(grid.GetSnapshot()->GetOptions(),
                 std::filesystem::path(OSWALD_RESOURCE_DIR) / "assets/colormaps");
    ui.SetBrushScriptDirectory(OSWALD_BRUSH_SCRIPT_DIR);
    const ImGuiSession imgui;
    const TemporaryDirectory temporary;
    auto frame = [&] {
        ImGui::NewFrame();
        check(!ui.Render(grid, renderer), "Dialog unexpectedly requested application exit.");
        ImGui::Render();
    };
    frame();
    const auto* layersPanel = ImGui::FindWindowByName("Layers");
    check(layersPanel != nullptr && layersPanel->Active,
          "The layer management panel was not rendered.");
    auto key = [&](ImGuiKey key) {
        ImGui::GetIO().AddKeyEvent(key, true);
        frame();
        ImGui::GetIO().AddKeyEvent(key, false);
        frame();
    };
    auto shortcut = [&](ImGuiKey keyCode) {
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
        key(keyCode);
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
        frame();
    };
    auto dialogOpen = [] {
        return ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId |
                                          ImGuiPopupFlags_AnyPopupLevel);
    };
    auto openDialog = [&] {
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
        key(ImGuiKey_O);
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
        frame();
        check(dialogOpen(),
              "Ctrl+Shift+O did not open the raster file dialog.");
    };
    auto selectRow = [&](int row) {
        ImGuiWindow* listing = nullptr;
        for (auto* candidate : ImGui::GetCurrentContext()->Windows) {
            if (candidate->Active &&
                std::string_view(candidate->Name).find("/RasterFiles_") != std::string_view::npos) {
                listing = candidate;
                break;
            }
        }
        check(listing != nullptr, "File dialog did not render its directory listing.");
        ImGui::GetIO().AddMousePosEvent(listing->DC.CursorStartPos.x + 30.0F,
            listing->DC.CursorStartPos.y + row * ImGui::GetTextLineHeightWithSpacing() +
            ImGui::GetTextLineHeight() * 0.5F);
        frame();
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame();
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
    };

    const auto panelClick = [&](const char* label, int parameterIndex = -1,
                                int pushedId = -1) {
        frame();
        auto* panel = ImGui::FindWindowByName("###BrushParameters");
        check(panel != nullptr && panel->Active, "Brush panel is not visible.");
        ImGui::FocusWindow(panel);
        auto seed = parameterIndex < 0 ? panel->IDStack.back() :
            ImHashData(&parameterIndex, sizeof(parameterIndex), panel->IDStack.back());
        if (pushedId >= 0) {
            seed = ImHashData(&pushedId, sizeof(pushedId), seed);
        }
        const auto id = ImHashStr(label, 0, seed);
        for (float scroll = 0.0F;; scroll += panel->InnerRect.GetHeight() * 0.5F) {
            ImGui::SetScrollY(panel, std::min(scroll, panel->ScrollMax.y));
            frame();
            for (float y = panel->InnerRect.Min.y + 2.0F; y < panel->InnerRect.Max.y; y += 5.0F) {
                for (float x = panel->InnerRect.Min.x + 10.0F; x < panel->InnerRect.Max.x; x += 14.0F) {
                    ImGui::GetIO().AddMousePosEvent(x, y);
                    frame();
                    if (ImGui::GetCurrentContext()->HoveredId == id) {
                        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
                        frame();
                        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
                        frame();
                        frame();
                        return ImVec2(x, y);
                    }
                }
            }
            if (scroll >= panel->ScrollMax.y) {
                break;
            }
        }
        throw std::runtime_error(std::string("Brush item was not interactive: ") + label);
    };
    auto selectBrushCombo = [&](const char* label, int, int selectedItem,
                                const char* expectedItem) {
        auto* panel = ImGui::FindWindowByName("###BrushParameters");
        check(panel != nullptr && panel->Active, "Brush panel is not visible.");
        const bool parameter = std::string_view(label) == "Operation" ||
                               std::string_view(label) == "Blur distance unit";
        panelClick(parameter ? "###ScriptParameter" : label, parameter ? 0 : -1);
        frame();
        auto* popup = ImGui::FindWindowByName("##Combo_00");
        check(panel->Active && popup != nullptr && popup->Active &&
              !ImGui::GetCurrentContext()->OpenPopupStack.empty() &&
              !ImGui::GetCurrentContext()->OpenPopupStack.empty(),
              "Clicking a brush combo arrow did not keep its dropdown and panel visible.");

        ImGui::GetIO().AddMousePosEvent(popup->DC.CursorStartPos.x + 10.0F,
            popup->DC.CursorStartPos.y + selectedItem * ImGui::GetTextLineHeightWithSpacing() +
            ImGui::GetTextLineHeight() * 0.5F);
        frame();
        check(ImGui::GetCurrentContext()->HoveredId ==
                  (parameter ? popup->GetID(expectedItem) :
                               ImHashStr(expectedItem, 0, popup->GetID(selectedItem))),
              "Brush combo did not point to the expected option.");
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame();
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
        check(!dialogOpen() && panel->Active,
              "Selecting a brush combo option did not close the dropdown.");
    };
    auto checkBrushSlider = [&](const char* label, int, bool enabled, float relativeX = 0.25F) {
        auto* panel = ImGui::FindWindowByName("###BrushParameters");
        check(panel != nullptr && panel->Active, "Brush panel is not visible.");
        const bool parameter = std::string_view(label) == "Elevation" ||
                               std::string_view(label) == "Intensity (%)";
        const auto point = panelClick(parameter ? "###ScriptParameter" : label, parameter ? 1 : -1);
        const int index = 1;
        const ImGuiID sliderId = parameter ? ImHashStr("###ScriptParameter", 0,
            ImHashData(&index, sizeof(index), panel->IDStack.back())) : panel->GetID(label);
        ImGui::GetIO().AddMousePosEvent(panel->DC.CursorStartPos.x + panel->ItemWidthDefault * relativeX,
                                      point.y);
        frame();
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame();
        check((ImGui::GetCurrentContext()->ActiveId == sliderId) == enabled,
              enabled ? "Brush slider should be enabled." : "Brush slider should be disabled.");
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
    };
    auto click = [&](float x, float y) {
        ImGui::GetIO().AddMousePosEvent(x, y);
        frame();
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame();
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
    };
    auto selectMenuItem = [&](int menu, int row, const char* label) {
        auto* bar = ImGui::FindWindowByName("##MainMenuBar");
        check(bar != nullptr && bar->Active, "Main menu bar was not rendered.");
        constexpr std::array names{"File", "Edit", "Select", "Brushes", "Filter", "Mesh",
                                   "View", "Layer"};
        float x = bar->DC.CursorStartPos.x + ImGui::GetStyle().ItemSpacing.x * 0.5F;
        for (int i = 0; i < menu; ++i) {
            x += ImGui::CalcTextSize(names[i]).x + ImGui::GetStyle().ItemSpacing.x * 2.0F;
        }
        click(x + ImGui::CalcTextSize(names[menu]).x * 0.5F,
              bar->Pos.y + bar->Size.y * 0.5F);
        frame();
        auto& popups = ImGui::GetCurrentContext()->OpenPopupStack;
        check(!popups.empty() && popups.back().Window != nullptr, "Menu did not open.");
        auto* popup = popups.back().Window;
        if (menu == 3) {
            for (float y = popup->InnerRect.Min.y + 1; y < popup->InnerRect.Max.y; y += 2) {
                ImGui::GetIO().AddMousePosEvent(popup->DC.CursorStartPos.x + 20.0F, y);
                frame();
                if (ImGui::GetCurrentContext()->HoveredId == popup->GetID(label)) {
                    break;
                }
            }
        } else {
            ImGui::GetIO().AddMousePosEvent(popup->DC.CursorStartPos.x + 20.0F,
                popup->DC.CursorStartPos.y + row * ImGui::GetTextLineHeightWithSpacing() +
                (menu == 0 && row >= 5 ? ImGui::GetStyle().ItemSpacing.y : 0.0F) +
                ImGui::GetTextLineHeight() * 0.5F);
            frame();
        }
        check(ImGui::GetCurrentContext()->HoveredId == popup->GetID(label),
              "Menu did not point to the expected item.");
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame();
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
        frame();
    };

    const auto clickDialogItem = [&](const char* windowName, const char* label) {
        frame();
        auto* dialog = ImGui::FindWindowByName(windowName);
        check(dialog && dialog->Active, "Expected project dialog is not active.");
        auto id = dialog->GetID(label);
        if (std::string_view(windowName) == "Planet" &&
            std::string_view(label) != "Apply" && std::string_view(label) != "Cancel") {
            const auto* tabs = ImGui::GetCurrentContext()->TabBars.GetByKey(dialog->GetID("PlanetTabs"));
            check(tabs != nullptr, "Planet tabs were not rendered.");
            id = ImHashStr(label, 0, tabs->SelectedTabId);
        }
        const float x = dialog->DC.CursorStartPos.x + 12;
        const float firstY = dialog->DC.CursorStartPos.y;
        const float lastY = dialog->Pos.y + dialog->Size.y - 8;
        for (float y = firstY; y < lastY; y += 4) {
            ImGui::GetIO().AddMousePosEvent(x, y);
            frame();
            if (ImGui::GetCurrentContext()->HoveredId == id) {
                click(x, y);
                return;
            }
        }
        throw std::runtime_error(std::string("Project dialog item was not interactive: ") + label);
    };
    const auto replaceDialogText = [&](const char* window, const char* label, const char* text) {
        clickDialogItem(window, label);
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
        key(ImGuiKey_A);
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
        ImGui::GetIO().AddInputCharactersUTF8(text);
        frame();
        key(ImGuiKey_Tab);
    };
    const auto planetTab = [&](const char* label) {
        frame();
        auto* dialog = ImGui::FindWindowByName("Planet");
        check(dialog && dialog->Active, "Planet menu did not open its dialog.");
        const auto barId = dialog->GetID("PlanetTabs");
        const auto tabId = ImHashStr(label, 0, barId);
        const float y = dialog->DC.CursorStartPos.y + ImGui::GetFrameHeight() * 0.5F;
        for (float x = dialog->DC.CursorStartPos.x + 4; x < dialog->InnerRect.Max.x; x += 4) {
            ImGui::GetIO().AddMousePosEvent(x, y);
            frame();
            if (ImGui::GetCurrentContext()->HoveredId == tabId) {
                click(x, y);
                frame();
                return;
            }
        }
        throw std::runtime_error(std::string("Planet tab is not interactive: ") + label);
    };
    const auto enterPointCount = [&] {
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
        clickDialogItem("Planet", "Point Count (N)");
        key(ImGuiKey_A);
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
        ImGui::GetIO().AddInputCharactersUTF8("100000");
        frame();
        key(ImGuiKey_Enter);
    };
    const auto editPlanetSlider = [&](const char* label, const char* value) {
        frame();
        auto* dialog = ImGui::FindWindowByName("Planet");
        check(dialog && dialog->Active, "Planet dialog is not active.");
        const auto* tabs = ImGui::GetCurrentContext()->TabBars.GetByKey(dialog->GetID("PlanetTabs"));
        check(tabs != nullptr, "Planet tabs were not rendered.");
        const auto id = ImHashStr(label, 0, tabs->SelectedTabId);
        const float x = dialog->DC.CursorStartPos.x + 12.0F;
        for (float y = dialog->DC.CursorStartPos.y;
             y < dialog->Pos.y + dialog->Size.y - 8.0F; y += 4.0F) {
            ImGui::GetIO().AddMousePosEvent(x, y);
            frame();
            if (ImGui::GetCurrentContext()->HoveredId == id) {
                ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
                ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
                frame();
                ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
                frame();
                key(ImGuiKey_A);
                ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
                ImGui::GetIO().AddInputCharactersUTF8(value);
                frame();
                key(ImGuiKey_Enter);
                return;
            }
        }
        throw std::runtime_error(std::string("Planet slider was not interactive: ") + label);
    };
    const auto hasHistoryWarning = [](const char* dialogName) {
        const auto* dialog = ImGui::FindWindowByName(dialogName);
        check(dialog && dialog->Active, "Expected dialog is not active.");
        const auto warningColor = ImGui::GetColorU32(ImVec4(1.0F, 0.72F, 0.32F, 1.0F));
        return std::ranges::any_of(dialog->DrawList->VtxBuffer,
            [&](const ImDrawVert& vertex) { return vertex.col == warningColor; });
    };
    if (layerExportOnly) {
        const auto count = grid.GetSnapshot()->GetVertices().size();
        grid.SetElevations(std::vector<float>(count, -20000.0F));
        auto& top = grid.AddElevationLayer("Top", "default.map", "grayscale.map");
        grid.SetElevations(std::vector<float>(count, 20000.0F));
        top.SetBlendMode(LayerBlendMode::Add);
        top.SetValidity(std::vector<std::uint8_t>(count, 1));
        frame();
        auto* layers = ImGui::FindWindowByName("Layers");
        check(layers && layers->Active, "Layer panel is not visible.");
        for (const auto& [index, item] : std::array{
                 std::pair{0, "##layer"}, std::pair{0, "##visible"},
                 std::pair{0, "##Opacity"}, std::pair{0, "##SelectedColourMap"},
                 std::pair{0, "##BlendMode"},
                 std::pair{1, "##visible"}, std::pair{1, "##layer"}}) {
            const auto itemId = ImHashStr(item, 0, layers->GetID(index));
            bool foundItem = false;
            for (float scroll = 0.0F; !foundItem; scroll += layers->InnerRect.GetHeight() * 0.5F) {
                ImGui::SetScrollY(layers, std::min(scroll, layers->ScrollMax.y));
                frame();
                for (float y = layers->InnerRect.Min.y + 2;
                     y < layers->InnerRect.Max.y && !foundItem; y += 3) {
                    for (float x = layers->InnerRect.Min.x + 2;
                         x < layers->InnerRect.Max.x; x += 8) {
                        ImGui::GetIO().AddMousePosEvent(x, y);
                        frame();
                        if (ImGui::GetCurrentContext()->HoveredId == itemId) {
                            ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
                            frame();
                            ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, false);
                            frame();
                            foundItem = true;
                            break;
                        }
                    }
                }
                if (scroll >= layers->ScrollMax.y) break;
            }
            if (!foundItem) {
                throw std::runtime_error(std::string("Could not right-click layer control: ") + item);
            }
            const auto& popups = ImGui::GetCurrentContext()->OpenPopupStack;
            check(!popups.empty() && popups.back().Window &&
                      popups.back().PopupId == layers->GetID("Layer Operations"),
                  "Right-clicking a layer panel control did not open its context menu.");
            const auto* bar = ImGui::FindWindowByName("##MainMenuBar");
            check(bar && bar->Active, "Main menu bar was not rendered.");
            click(bar->Pos.x + bar->Size.x - 5.0F, bar->Pos.y + bar->Size.y * 0.5F);
            check(!dialogOpen(), "Layer context menu did not close on an outside click.");
        }
        ImGui::SetScrollY(layers, 0.0F);
        frame();
        selectMenuItem(7, 1, "Export layer...");
        check(dialogOpen(), "Layer menu did not open the export dialog.");
        replaceDialogText("Project File", "File name", "top.png");
        replaceDialogText("Project File", "Width (pixels)", "64");
        clickDialogItem("Project File", "Export");
        check(!dialogOpen() && std::filesystem::exists(temporary.path / "top.png"),
              "Layer menu export did not write the requested image.");
        const auto topImage = ElevationRaster::Load(temporary.path / "top.png");
        check(std::abs(topImage.SampleLuminosity(0.5, 0.5) -
                       (20000.0F + 32767.0F) / 65534.0F) < 1.0F / 255,
              "Layer menu export included lower-layer values or blending.");
        frame();
        auto* panel = ImGui::FindWindowByName("Layers");
        check(panel && panel->Active, "Layer panel is not visible.");
        const auto id = ImHashStr("##layer", 0, panel->GetID(1));
        bool found = false;
        for (float scroll = 0.0F; !found; scroll += panel->InnerRect.GetHeight() * 0.5F) {
            ImGui::SetScrollY(panel, std::min(scroll, panel->ScrollMax.y));
            frame();
            for (float y = panel->InnerRect.Min.y + 2; y < panel->InnerRect.Max.y && !found; y += 3) {
                for (float x = panel->InnerRect.Min.x + 2; x < panel->InnerRect.Max.x; x += 8) {
                    ImGui::GetIO().AddMousePosEvent(x, y);
                    frame();
                    if (ImGui::GetCurrentContext()->HoveredId == id) {
                        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
                        frame();
                        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, false);
                        frame();
                        found = true;
                        break;
                    }
                }
            }
            if (scroll >= panel->ScrollMax.y) break;
        }
        check(found, "Could not right-click the inactive layer.");
        auto& popups = ImGui::GetCurrentContext()->OpenPopupStack;
        check(!popups.empty() && popups.back().Window, "Layer context menu did not open.");
        auto* popup = popups.back().Window;
        found = false;
        for (float y = popup->InnerRect.Min.y + 1; y < popup->InnerRect.Max.y; y += 2) {
            ImGui::GetIO().AddMousePosEvent(popup->DC.CursorStartPos.x + 20, y);
            frame();
            if (ImGui::GetCurrentContext()->HoveredId == popup->GetID("Export layer...")) {
                click(popup->DC.CursorStartPos.x + 20, y);
                found = true;
                break;
            }
        }
        check(found && dialogOpen() && grid.GetActiveLayer().GetName() == "Elevation",
              "Context export did not select the clicked layer and open its dialog.");
        replaceDialogText("Project File", "File name", "top.png");
        clickDialogItem("Project File", "Export");
        check(ImGui::FindWindowByName("Overwrite File?") &&
              ImGui::FindWindowByName("Overwrite File?")->Active,
              "Layer export did not request overwrite confirmation.");
        clickDialogItem("Overwrite File?", "Replace");
        const auto bottomImage = ElevationRaster::Load(temporary.path / "top.png");
        check(!dialogOpen() && std::abs(bottomImage.SampleLuminosity(0.5, 0.5) -
              (-20000.0F + 32767.0F) / 65534.0F) < 1.0F / 255,
              "Context export did not write the clicked layer.");
        selectMenuItem(7, 1, "Export layer...");
        replaceDialogText("Project File", "File name", "coloured.tif");
        clickDialogItem("Project File", "Use layer colourmap");
        clickDialogItem("Project File", "Export");
        check(!dialogOpen() && std::filesystem::exists(temporary.path / "coloured.tif") &&
              std::filesystem::exists(temporary.path / "coloured.tfw") &&
              std::filesystem::exists(temporary.path / "coloured.tif.aux.xml"),
              "Colour layer TIFF export did not write its image and georeferencing.");
        const auto color = ColorMap::Load(std::filesystem::path(OSWALD_RESOURCE_DIR) /
                                          "assets/colormaps/default.map").Sample(-20000.0F);
        const float expectedLuminance = 0.2126F * color.r + 0.7152F * color.g + 0.0722F * color.b;
        check(std::abs(ElevationRaster::Load(temporary.path / "coloured.tif")
                           .SampleLuminosity(0.5, 0.5) - expectedLuminance) < 0.01F,
              "Colour layer export did not use the layer's colourmap.");
        selectMenuItem(7, 1, "Export layer...");
        clickDialogItem("Project File", "Use layer colourmap");
        clickDialogItem("Project File", "Grayscale depth");
        frame();
        ImGuiWindow* depthCombo = nullptr;
        for (auto* candidate : ImGui::GetCurrentContext()->Windows) {
            if (candidate->Active && std::string_view(candidate->Name).starts_with("##Combo_")) {
                depthCombo = candidate;
                break;
            }
        }
        check(depthCombo != nullptr, "Grayscale depth selector did not open.");
        click(depthCombo->DC.CursorStartPos.x + 10,
              depthCombo->DC.CursorStartPos.y + ImGui::GetTextLineHeightWithSpacing() +
              ImGui::GetTextLineHeight() * 0.5F);
        replaceDialogText("Project File", "File name", "sixteen.bmp");
        clickDialogItem("Project File", "Export");
        check(dialogOpen() && !std::filesystem::exists(temporary.path / "sixteen.bmp"),
              "16-bit BMP was silently exported in the wrong format.");
        replaceDialogText("Project File", "File name", "sixteen.png");
        clickDialogItem("Project File", "Export");
        check(!dialogOpen() && std::filesystem::exists(temporary.path / "sixteen.png"),
              "16-bit layer export failed from the UI.");
        const auto precision = ElevationRaster::Load(temporary.path / "sixteen.png")
                                   .SampleElevations(*grid.GetSnapshot());
        check(std::abs(precision[0] + 20000.0F) < 0.51F,
              "16-bit layer export lost elevation precision.");
        return;
    }
    if (affineOnly) {
        CameraController camera;
        ui.SetCameraController(&camera);
        const auto movePointer = [&](float x, float y) {
            ImGui::GetIO().AddMousePosEvent(x, y);
            frame();
        };
        const auto button = [&](bool down) {
            ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, down);
            frame();
        };
        const auto rightClick = [&](float x, float y) {
            movePointer(x, y);
            ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
            frame();
            ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, false);
            frame();
        };
        const auto hoverItem = [&](ImGuiWindow* popup, const char* label) {
            for (float y = popup->InnerRect.Min.y + 1; y < popup->InnerRect.Max.y; y += 2) {
                movePointer(popup->DC.CursorStartPos.x + 20.0F, y);
                if (ImGui::GetCurrentContext()->HoveredId == popup->GetID(label)) return;
            }
            throw std::runtime_error(std::string("Menu item was not interactive: ") + label);
        };
        const auto editMenu = [&] {
            auto* bar = ImGui::FindWindowByName("##MainMenuBar");
            const auto spacing = ImGui::GetStyle().ItemSpacing.x;
            const float x = bar->DC.CursorStartPos.x + spacing * 0.5F +
                ImGui::CalcTextSize("File").x + spacing * 2.0F +
                ImGui::CalcTextSize("Edit").x * 0.5F;
            click(x, bar->Pos.y + bar->Size.y * 0.5F);
            frame();
            return ImGui::GetCurrentContext()->OpenPopupStack.back().Window;
        };
        const auto chooseTransform = [&](const char* label, int expectedMode) {
            auto* menu = editMenu();
            hoverItem(menu, "Transform");
            for (int i = 0; i < 20; ++i) frame();
            auto& popups = ImGui::GetCurrentContext()->OpenPopupStack;
            check(popups.size() == 2, "Edit -> Transform submenu did not open.");
            hoverItem(popups.back().Window, label);
            button(true);
            button(false);
            frame();
            check(UIManagerTestAccess::transformMode(ui) == expectedMode,
                  "Transform menu did not select the requested exclusive mode.");
        };
        const auto valuesOf = [&] {
            const auto values = grid.GetElevationLayer().GetValues();
            return std::vector<float>(values.begin(), values.end());
        };
        const auto weightsOf = [&] {
            std::vector<float> result;
            for (const auto& vertex : grid.GetSnapshot()->GetVertices()) {
                result.push_back(vertex.selectionWeight);
            }
            return result;
        };

        auto* menu = editMenu();
        hoverItem(menu, "Transform");
        for (int i = 0; i < 20; ++i) frame();
        check(ImGui::GetCurrentContext()->OpenPopupStack.size() == 1,
              "Transform submenu was enabled without a selection.");
        key(ImGuiKey_Escape);
        rightClick(640.0F, 400.0F);
        check(ImGui::GetCurrentContext()->OpenPopupStack.empty(),
              "Right-click opened a context menu without a selection.");

        for (const auto projection : {ViewProjection::Orthographic,
                                      ViewProjection::Equirectangular}) {
            camera.SetProjection(projection);
            const auto geometry = grid.GetSnapshot();
            const auto count = geometry->GetVertices().size();
            std::vector<float> selection(count, 0.0F);
            std::vector<float> elevations(count, 100.0F);
            for (std::size_t i = 0; i < count; ++i) {
                const auto& position = geometry->GetVertices()[i].position;
                const double angle = std::acos(std::clamp(-static_cast<double>(position.y),
                                                         -1.0, 1.0));
                if (angle < 0.22) {
                    selection[i] = angle < 0.1 ? 1.0F : 0.5F;
                    elevations[i] = 1000.0F + static_cast<float>(i);
                }
            }
            selection[geometry->FindNearest({0.0, -1.0, 0.0})] = 0.5F;
            grid.SetElevations(elevations);
            grid.SetSelectionWeights(selection);
            renderer.UploadGrid(*grid.GetSnapshot());
            const auto history = ui.GetUndoStack().UndoCount();
            UIManagerTestAccess::setBrushActive(ui, true);
            frame();
            auto* panel = ImGui::FindWindowByName("###BrushParameters");
            ImGui::SetWindowPos(panel, ImVec2(900.0F, 40.0F), ImGuiCond_Always);
            frame();

            rightClick(980.0F, 400.0F);
            check(ImGui::GetCurrentContext()->OpenPopupStack.empty(),
                  "Right-click outside the selected region opened a context menu.");
            rightClick(-10.0F, -10.0F);
            check(ImGui::GetCurrentContext()->OpenPopupStack.empty(),
                  "Right-click outside the viewport opened a context menu.");
            rightClick(30.0F, 35.0F);
            check(ImGui::GetCurrentContext()->OpenPopupStack.empty(),
                  "Right-click over a widget opened a selection context menu.");

            const auto contextMenu = [&] {
                rightClick(640.0F, 400.0F);
                auto& popups = ImGui::GetCurrentContext()->OpenPopupStack;
                check(popups.size() == 1 && popups.back().Window,
                      "Right-click on the selection did not open the context menu.");
                auto* popup = popups.back().Window;
                check(std::abs(popup->Pos.x - 640.0F) < 3.0F &&
                      std::abs(popup->Pos.y - 400.0F) < 3.0F,
                      "Selection context menu did not open at the click position.");
                return popup;
            };
            const auto selectContextItem = [&](const char* label) {
                hoverItem(contextMenu(), label);
                button(true);
                button(false);
                frame();
            };
            contextMenu();
            std::string menuText;
            auto& io = ImGui::GetIO();
            io.ClipboardUserData = &menuText;
            io.SetClipboardTextFn = [](void* data, const char* text) {
                *static_cast<std::string*>(data) = text;
            };
            ImGui::NewFrame();
            check(ImGui::BeginPopup("Selection Edit Context"),
                  "Selection context popup was not available for inspection.");
            ImGui::LogToClipboard();
            UIManagerTestAccess::renderEditActions(ui, grid, renderer);
            ImGui::LogFinish();
            ImGui::EndPopup();
            ImGui::Render();
            io.SetClipboardTextFn = nullptr;
            io.ClipboardUserData = nullptr;
            for (const auto* item : {"Cut", "Copy", "Clear", "Paste", "Transform"}) {
                check(menuText.find(item) != std::string::npos,
                      "Selection context menu omitted an Edit action.");
            }
            check(menuText.find("Undo") == std::string::npos &&
                  menuText.find("Redo") == std::string::npos,
                  "Selection context menu included Undo or Redo.");
            frame();
            key(ImGuiKey_Escape);
            auto* contents = contextMenu();
            for (const auto* item : {"Cut", "Copy", "Clear", "Transform"}) {
                hoverItem(contents, item);
            }
            hoverItem(contents, "Copy");
            button(true);
            button(false);
            frame();
            check(valuesOf() == elevations && weightsOf() == selection &&
                  ui.GetUndoStack().UndoCount() == history,
                  "Context-menu Copy changed terrain, selection, or history.");
            selectContextItem("Paste");
            check(UIManagerTestAccess::pasteActive(ui),
                  "Context-menu Paste did not use the copied edit buffer.");
            key(ImGuiKey_Escape);
            selectContextItem("Clear");
            auto cleared = elevations;
            for (std::size_t i = 0; i < count; ++i) cleared[i] *= 1.0F - selection[i];
            check(valuesOf() == cleared && weightsOf() == selection &&
                  ui.GetUndoStack().UndoCount() == history + 1,
                  "Context-menu Clear did not apply feathering as one undoable action.");
            shortcut(ImGuiKey_Z);
            check(valuesOf() == elevations && weightsOf() == selection,
                  "Undo did not restore the context-menu Clear.");
            selectContextItem("Cut");
            check(valuesOf() == cleared && weightsOf() == selection &&
                  ui.GetUndoStack().UndoCount() == history + 1,
                  "Context-menu Cut did not apply feathering as one undoable action.");
            shortcut(ImGuiKey_Z);
            check(valuesOf() == elevations && weightsOf() == selection,
                  "Undo did not restore the context-menu Cut.");
            auto* context = contextMenu();
            hoverItem(context, "Transform");
            for (int i = 0; i < 20; ++i) frame();
            auto& contextPopups = ImGui::GetCurrentContext()->OpenPopupStack;
            check(contextPopups.size() == 2, "Context-menu Transform submenu did not open.");
            for (const auto* item : {"Move", "Rotate", "Scale", "Flip longitudes"}) {
                hoverItem(contextPopups.back().Window, item);
            }
            hoverItem(contextPopups.back().Window, "Flip latitudes");
            button(true);
            button(false);
            check(UIManagerTestAccess::pasteActive(ui) && UIManagerTestAccess::flipLatitude(ui),
                  "Context-menu Transform did not start the requested flip.");
            key(ImGuiKey_Escape);

            const auto original = grid.GetSnapshot();
            chooseTransform("Move", 1);
            movePointer(640, 400);
            check(ImGui::GetMouseCursor() == ImGuiMouseCursor_ResizeAll,
                  "Move mode did not show a move cursor over the selection.");
            const bool copy = projection == ViewProjection::Equirectangular;
            if (copy) {
                ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
                frame();
            }
            button(true);
            movePointer(720, 400);
            button(false);
            if (copy) {
                ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
                frame();
            }
            check(UIManagerTestAccess::pasteActive(ui) &&
                  grid.GetSnapshot() == original &&
                  ui.GetUndoStack().UndoCount() == history,
                  "Advanced move committed on release or modified the document during preview.");
            const auto movedCentre = UIManagerTestAccess::transformCentre(ui);

            chooseTransform("Rotate", 2);
            movePointer(720, 400);
            check(ImGui::GetMouseCursor() == ImGuiMouseCursor_None,
                  "Rotate mode did not replace the pointer with the rotation cursor.");
            button(true);
            movePointer(750, 380);
            check(UIManagerTestAccess::transformRotation(ui) > 0.0,
                  "Moving right/up did not rotate clockwise.");
            movePointer(720, 400);
            check(std::abs(UIManagerTestAccess::transformRotation(ui)) < 1e-8,
                  "Moving left/down did not reverse the rotation.");
            movePointer(750, 380);
            button(false);
            const auto rotation = UIManagerTestAccess::transformRotation(ui);
            check(grid.GetSnapshot() == original &&
                  glm::length(UIManagerTestAccess::transformCentre(ui) - movedCentre) < 1e-10,
                  "Switching to Rotate moved or committed the preview.");

            chooseTransform("Scale", 3);
            movePointer(720, 400);
            check(ImGui::GetMouseCursor() == ImGuiMouseCursor_ResizeNESW,
                  "Scale mode did not show a scale cursor.");
            button(true);
            movePointer(740, 380);
            check(UIManagerTestAccess::transformScale(ui) > 1.0,
                  "Moving right/up did not enlarge the preview.");
            movePointer(720, 400);
            check(std::abs(UIManagerTestAccess::transformScale(ui) - 1.0) < 1e-8,
                  "Moving left/down did not shrink the preview.");
            movePointer(740, 380);
            button(false);
            const auto scale = UIManagerTestAccess::transformScale(ui);
            chooseTransform("Flip longitudes", 3);
            chooseTransform("Move", 1);
            check(UIManagerTestAccess::transformRotation(ui) == rotation &&
                  UIManagerTestAccess::transformScale(ui) == scale &&
                  UIManagerTestAccess::flipLongitude(ui),
                  "Changing transform mode discarded accumulated rotation, scale, or flip.");

            EditBuffer buffer;
            buffer.Capture(*original, elevations);
            StampProjectionTransform transform(StampProjection::AzimuthalEquidistant,
                movedCentre, original->GetOptions().planetRadius, rotation);
            auto expected = elevations;
            std::vector<float> expectedSelection(count, 0.0F);
            bool feathered = false;
            for (std::size_t i = 0; i < count; ++i) {
                if (!copy) expected[i] *= 1.0F - selection[i];
                const auto point = transform.Project(glm::dvec3(original->GetVertices()[i].position));
                const auto sample = point ? buffer.GetSample(
                    glm::dvec2(-point->x, point->y) / scale) : std::nullopt;
                if (!sample || sample->weight <= 0.0F) continue;
                expectedSelection[i] = sample->weight;
                feathered |= sample->weight > 0.0F && sample->weight < 1.0F;
                expected[i] += sample->weight *
                    (sample->weightedValue / sample->weight - expected[i]);
            }
            check(feathered && expectedSelection != selection,
                  "Test fixture did not produce a moved, feathered destination selection.");

            movePointer(720, 400);
            for (int i = 0; i < 30; ++i) frame();
            button(true);
            button(false);
            button(true);
            check(!UIManagerTestAccess::pasteActive(ui) &&
                  UIManagerTestAccess::transformMode(ui) == 0 &&
                  UIManagerTestAccess::brushActive(ui) &&
                  ui.GetUndoStack().UndoCount() == history + 1,
                  "Double-click did not commit one transform and restore the previous brush.");
            UIManagerTestAccess::setBrushActive(ui, false);
            button(false);
            const auto committed = valuesOf();
            const auto committedSelection = weightsOf();
            for (std::size_t i = 0; i < count; ++i) {
                check(std::abs(committed[i] - expected[i]) < 0.001F &&
                      std::abs(committedSelection[i] - expectedSelection[i]) < 1e-5F,
                      "Transform commit did not match the preview geometry and feathering.");
            }
            auto& targetLayer = grid.GetElevationLayer();
            const auto targetName = std::string(targetLayer.GetName());
            grid.AddElevationLayer("Undo target check", "default.map", "grayscale.map");
            grid.SetActiveLayer("Undo target check");
            const auto otherValues = valuesOf();
            shortcut(ImGuiKey_Z);
            check(std::ranges::equal(targetLayer.GetValues(), elevations) &&
                  valuesOf() == otherValues && weightsOf() == selection &&
                  grid.GetActiveLayer().GetName() == "Undo target check",
                  "Undo did not restore the source layer and selection after switching layers.");
            shortcut(ImGuiKey_Y);
            check(std::ranges::equal(targetLayer.GetValues(), committed) &&
                  valuesOf() == otherValues && weightsOf() == committedSelection,
                  "Redo did not restore transformed terrain and selection on the original layer.");
            shortcut(ImGuiKey_Z);
            grid.SetActiveLayer(targetName);
            grid.RemoveLayer("Undo target check");

            chooseTransform("Scale", 3);
            movePointer(640, 400);
            button(true);
            movePointer(660, 380);
            button(false);
            key(ImGuiKey_Escape);
            check(!UIManagerTestAccess::pasteActive(ui) && valuesOf() == elevations &&
                  weightsOf() == selection && ui.GetUndoStack().UndoCount() == history,
                  "Escape changed terrain, selection, or undo history during an advanced transform.");

            for (const int axes : {1, 2, 3}) {
                const auto initialHistory = ui.GetUndoStack().UndoCount();
                if (axes & 1) chooseTransform("Flip longitudes", 1);
                if (axes & 2) chooseTransform("Flip latitudes", 1);
                check(UIManagerTestAccess::pasteActive(ui) &&
                      UIManagerTestAccess::flipLongitude(ui) == bool(axes & 1) &&
                      UIManagerTestAccess::flipLatitude(ui) == bool(axes & 2) &&
                      grid.GetSnapshot()->GetVertices().size() == count &&
                      valuesOf() == elevations && weightsOf() == selection &&
                      ui.GetUndoStack().UndoCount() == initialHistory,
                      "Flip did not start an uncommitted transform preview.");

                const auto* draw = ImGui::GetBackgroundDrawList();
                double leftX = 0.0, rightX = 0.0, topY = 0.0, bottomY = 0.0;
                int leftCount = 0, rightCount = 0, topCount = 0, bottomCount = 0;
                const auto texture = reinterpret_cast<ImTextureID>(
                    static_cast<std::uintptr_t>(UIManagerTestAccess::editBufferTexture(ui)));
                for (const auto& command : draw->CmdBuffer) {
                    if (command.GetTexID() != texture) continue;
                    for (unsigned int j = 0; j < command.ElemCount; ++j) {
                        const auto& vertex = draw->VtxBuffer[
                            command.VtxOffset + draw->IdxBuffer[command.IdxOffset + j]];
                        if (vertex.uv.x == 0.0F) { leftX += vertex.pos.x; ++leftCount; }
                        if (vertex.uv.x == 1.0F) { rightX += vertex.pos.x; ++rightCount; }
                        if (vertex.uv.y == 0.0F) { topY += vertex.pos.y; ++topCount; }
                        if (vertex.uv.y == 1.0F) { bottomY += vertex.pos.y; ++bottomCount; }
                    }
                }
                check(leftCount && rightCount && topCount && bottomCount,
                      "Flip preview did not draw the full selection texture.");
                check(((leftX / leftCount > rightX / rightCount) == bool(axes & 1)) &&
                      ((topY / topCount > bottomY / bottomCount) == bool(axes & 2)),
                      "Flip preview texture did not reflect along the requested axes.");

                EditBuffer flippedBuffer;
                flippedBuffer.Capture(*grid.GetSnapshot(), elevations);
                StampProjectionTransform flippedTransform(StampProjection::AzimuthalEquidistant,
                    flippedBuffer.GetCentre(), original->GetOptions().planetRadius, 0.0);
                auto flippedValues = elevations;
                std::vector<float> flippedSelection(count, 0.0F);
                for (std::size_t i = 0; i < count; ++i) {
                    flippedValues[i] *= 1.0F - selection[i];
                    auto point = flippedTransform.Project(
                        glm::dvec3(original->GetVertices()[i].position));
                    if (!point) continue;
                    if (axes & 1) point->x = -point->x;
                    if (axes & 2) point->y = -point->y;
                    const auto sample = flippedBuffer.GetSample(*point);
                    if (!sample || sample->weight <= 0.0F) continue;
                    flippedSelection[i] = sample->weight;
                    flippedValues[i] += sample->weight *
                        (sample->weightedValue / sample->weight - flippedValues[i]);
                }
                check(flippedSelection != selection,
                      "Flip test fixture did not produce a different selection.");
                movePointer(640, 400);
                for (int i = 0; i < 30; ++i) frame();
                button(true);
                button(false);
                button(true);
                button(false);
                check(!UIManagerTestAccess::pasteActive(ui) &&
                      ui.GetUndoStack().UndoCount() == initialHistory + 1,
                      "Double-click did not commit the flip as one action.");
                const auto actualValues = valuesOf();
                const auto actualSelection = weightsOf();
                for (std::size_t i = 0; i < count; ++i) {
                    check(std::abs(actualValues[i] - flippedValues[i]) < 0.001F &&
                          std::abs(actualSelection[i] - flippedSelection[i]) < 1e-5F,
                          "Flip did not reflect terrain and feathered selection around the centre.");
                }
                shortcut(ImGuiKey_Z);
                check(valuesOf() == elevations && weightsOf() == selection,
                      "Undo did not restore the terrain and selection before the flip.");
                shortcut(ImGuiKey_Y);
                check(valuesOf() == actualValues && weightsOf() == actualSelection,
                      "Redo did not restore the flipped terrain and selection.");
                shortcut(ImGuiKey_Z);
            }
            chooseTransform("Flip latitudes", 1);
            chooseTransform("Flip latitudes", 1);
            check(!UIManagerTestAccess::flipLatitude(ui),
                  "Repeating a flip did not reverse it.");
            movePointer(640, 400);
            for (int i = 0; i < 30; ++i) frame();
            button(true);
            button(false);
            button(true);
            button(false);
            check(!UIManagerTestAccess::pasteActive(ui) && valuesOf() == elevations &&
                  weightsOf() == selection && ui.GetUndoStack().UndoCount() == history,
                  "Committing reversed flips changed terrain, selection, or history.");

            chooseTransform("Rotate", 2);
            chooseTransform("Flip latitudes", 2);
            check(UIManagerTestAccess::pasteActive(ui) &&
                  UIManagerTestAccess::flipLatitude(ui),
                  "Flip did not start a preview in the already selected transform mode.");
            key(ImGuiKey_Escape);
            check(!UIManagerTestAccess::pasteActive(ui) && valuesOf() == elevations &&
                  weightsOf() == selection,
                  "Escape did not discard a flip preview.");
        }
        return;
    }
    if (editBufferDragOnly) {
        const auto sourceCentre = glm::dvec3(0.0, -1.0, 0.0);
        const auto sourceIndex = grid.GetSnapshot()->FindNearest(sourceCentre);
        std::vector<float> selection(grid.GetSnapshot()->GetVertices().size(), 0.0F);
        const auto selectedIndices = grid.GetSnapshot()->FindWithinRadius(
            sourceCentre, 1000.0, grid.GetSnapshot()->GetOptions().planetRadius);
        for (const auto index : selectedIndices) selection[index] = 0.5F;
        selection[sourceIndex] = 1.0F;
        const auto featherIndex = *std::min_element(selectedIndices.begin(), selectedIndices.end(),
            [&](auto left, auto right) {
                return grid.GetSnapshot()->GetVertices()[left].position.x <
                       grid.GetSnapshot()->GetVertices()[right].position.x;
            });
        grid.SetSelectionWeights(selection);
        renderer.UpdateSelection(grid.GetSnapshot()->GetVertices(), true);
        std::vector<float> elevations(selection.size(), 100.0F);
        for (const auto index : selectedIndices) elevations[index] = 1200.0F;
        grid.SetElevations(elevations);
        renderer.UpdateLayerElevations(grid.GetElevationLayer(), elevations);
        const auto changedOutsideSelection = [&](std::span<const float> values) {
            for (std::size_t i = 0; i < values.size(); ++i) {
                if (selection[i] == 0.0F && values[i] > 100.0F) return true;
            }
            return false;
        };
        UIManagerTestAccess::setBrushActive(ui, true);
        frame();
        ImGui::SetWindowPos(ImGui::FindWindowByName("###BrushParameters"),
                            ImVec2(900.0F, 40.0F), ImGuiCond_Always);
        frame();

        const auto drag = [&](bool copy, bool cancel) {
            ImGui::GetIO().AddMousePosEvent(640.0F, 400.0F);
            frame();
            if (copy) ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
            ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
            frame();
            if (!UIManagerTestAccess::pasteActive(ui)) {
                const auto* hovered = ImGui::GetCurrentContext()->HoveredWindow;
                throw std::runtime_error(std::string(
                    "Dragging a selected region did not start an edit-buffer operation (capture=") +
                    (ImGui::GetIO().WantCaptureMouse ? "true" : "false") + ", hovered=" +
                    (hovered == nullptr ? "none" : hovered->Name) + ").");
            }
            const auto brushFalloff = UIManagerTestAccess::brush(ui).falloffPercent;
            const auto selectionFalloff = UIManagerTestAccess::selection(ui).falloffPercent;
            check(ui.HandleBrushScroll(1.0, true, false, false) &&
                  ui.HandleStampScroll(1.0, true, false) &&
                  ui.HandleBrushScroll(1.0, false, true, false) &&
                  UIManagerTestAccess::brush(ui).falloffPercent == brushFalloff &&
                  UIManagerTestAccess::selection(ui).falloffPercent == selectionFalloff,
                  "Modifier-wheel input changed brush feathering while dragging a selection.");
            ImGui::GetIO().AddMousePosEvent(720.0F, 400.0F);
            frame();
            const auto* pastePanel = ImGui::FindWindowByName("###EditBuffer");
            check(pastePanel == nullptr || !pastePanel->Active,
                  "Dragging a selection opened a paste dialog.");
            if (cancel) {
                key(ImGuiKey_Escape);
            } else {
                ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
                frame();
            }
            if (copy) {
                ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
                frame();
            }
            check(!UIManagerTestAccess::pasteActive(ui),
                  "Completing or cancelling a drag left paste mode active.");
        };

        drag(true, false);
        const auto copiedValues = grid.GetElevationLayer().GetValues();
        const bool copiedToDestination = changedOutsideSelection(copiedValues);
        if (!(grid.GetElevationLayer().GetValues()[sourceIndex] == 1200.0F &&
              copiedToDestination && ui.GetUndoStack().Size() == 1 &&
              ui.IsBrushActive())) {
            throw std::runtime_error(std::string("Ctrl-drag check failed: source=") +
                std::to_string(grid.GetElevationLayer().GetValues()[sourceIndex]) +
                ", destination=" + (copiedToDestination ? "true" : "false") +
                ", history=" + std::to_string(ui.GetUndoStack().Size()) +
                ", brush=" + (ui.IsBrushActive() ? "true" : "false"));
        }
        shortcut(ImGuiKey_Z);
        check(grid.GetElevationLayer().GetValues()[sourceIndex] == 1200.0F,
              "Undoing a copied drag changed its source.");

        elevations.assign(selection.size(), 100.0F);
        for (const auto index : selectedIndices) elevations[index] = 1200.0F;
        grid.SetElevations(elevations);
        renderer.UpdateLayerElevations(grid.GetElevationLayer(), elevations);
        UIManagerTestAccess::setBrushActive(ui, true);
        drag(false, false);
        check(grid.GetElevationLayer().GetValues()[sourceIndex] == 0.0F &&
              grid.GetElevationLayer().GetValues()[featherIndex] == 600.0F &&
              changedOutsideSelection(grid.GetElevationLayer().GetValues()) &&
              ui.GetUndoStack().UndoCount() == 1 && ui.IsBrushActive(),
              "A non-Ctrl drag did not clear the source in one undoable move.");
        shortcut(ImGuiKey_Z);
        check(grid.GetElevationLayer().GetValues()[sourceIndex] == 1200.0F,
              "Undoing a moved selection did not restore its source.");

        UIManagerTestAccess::setBrushActive(ui, true);
        drag(false, true);
        check(grid.GetElevationLayer().GetValues()[sourceIndex] == 1200.0F &&
              ui.IsBrushActive() && !ui.GetUndoStack().CanUndo(),
              "Escape did not cancel the drag and restore its previous brush.");
        UIManagerTestAccess::setBrushActive(ui, false);
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
        for (const float x : {800.0F, 840.0F}) {
            auto* bar = ImGui::FindWindowByName("##MainMenuBar");
            const auto spacing = ImGui::GetStyle().ItemSpacing.x;
            click(bar->DC.CursorStartPos.x + spacing * 0.5F +
                      ImGui::CalcTextSize("File").x + spacing * 2.0F +
                      ImGui::CalcTextSize("Edit").x * 0.5F,
                  bar->Pos.y + bar->Size.y * 0.5F);
            frame();
            auto* menu = ImGui::GetCurrentContext()->OpenPopupStack.back().Window;
            for (float y = menu->InnerRect.Min.y + 1; y < menu->InnerRect.Max.y; y += 2) {
                ImGui::GetIO().AddMousePosEvent(menu->DC.CursorStartPos.x + 20, y);
                frame();
                if (ImGui::GetCurrentContext()->HoveredId == menu->GetID("Paste")) break;
            }
            ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
            frame();
            ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
            frame();
            check(UIManagerTestAccess::pasteActive(ui),
                  "The captured edit buffer was not available for another menu paste.");
            click(x, 400);
            check(!UIManagerTestAccess::pasteActive(ui),
                  "Repeated paste did not commit on mouse release.");
        }
        check(ui.GetUndoStack().UndoCount() == 2 &&
              grid.GetElevationLayer().GetValues()[sourceIndex] == 1200.0F,
              "Repeated pastes did not each record one action while leaving the source intact.");
        return;
    }
    if (brushScrollOnly) {
        CameraController camera;
        const auto scroll = [&](double offset, bool shift, bool ctrl, bool alt, bool captured) {
            RouteScroll(&ui, camera, 0.0, offset, shift, ctrl, alt, captured);
        };
        const auto panelText = [&](int panel) {
            std::string text;
            auto& io = ImGui::GetIO();
            io.ClipboardUserData = &text;
            io.SetClipboardTextFn = [](void* data, const char* value) {
                *static_cast<std::string*>(data) = value;
            };
            ImGui::NewFrame();
            ImGui::LogToClipboard();
            if (panel == 0) UIManagerTestAccess::renderBrush(ui, grid, renderer);
            else if (panel == 1) UIManagerTestAccess::renderSelection(ui);
            else UIManagerTestAccess::renderStamp(ui, grid);
            ImGui::LogFinish();
            ImGui::Render();
            io.SetClipboardTextFn = nullptr;
            io.ClipboardUserData = nullptr;
            frame();
            return text;
        };
        scroll(1.0, true, false, false, false);
        check(camera.GetZoom() > 1.0F, "Shift+wheel without a brush did not zoom.");
        camera.Reset();
        selectMenuItem(3, 0, "Elevation Brush");
        auto& brush = UIManagerTestAccess::brush(ui);
        brush.radius = 100.0;
        scroll(1.0, false, false, true, false);
        scroll(1.0, false, true, false, false);
        check(std::abs(brush.radius - 110.0) < 0.001 && brush.falloffPercent == 30.0 &&
              camera.GetZoom() == 1.0F, "Brush wheel shortcuts changed the wrong values or zoomed.");
        const auto text = panelText(0);
        if (text.find("110.0") == std::string::npos || text.find("30%") == std::string::npos) {
            throw std::runtime_error("Brush panel did not display wheel-adjusted values: " + text);
        }
        scroll(-1.0, false, false, true, false);
        scroll(-2.0, false, true, false, false);
        check(std::abs(brush.radius - 100.0) < 0.001 && brush.falloffPercent == 20.0,
              "Negative wheel input did not decrease brush parameters.");
        scroll(1.0, false, true, true, false);
        check(std::abs(brush.radius - 110.0) < 0.001 && brush.falloffPercent == 20.0,
              "Alt did not take precedence over Ctrl.");
        scroll(1.0, false, false, true, true);
        scroll(1.0, false, true, false, true);
        check(std::abs(brush.radius - 110.0) < 0.001 && brush.falloffPercent == 20.0 &&
              camera.GetZoom() == 1.0F, "Captured scrolling changed the brush or zoom.");
        scroll(1000.0, false, false, true, false);
        scroll(-1000.0, false, true, false, false);
        check(brush.radius == 500.0 && brush.falloffPercent == 0.0,
              "Brush wheel values did not clamp to their panel ranges.");
        scroll(-1000.0, false, false, true, false);
        scroll(1000.0, false, true, false, false);
        check(std::abs(brush.radius - 0.1) < 1e-10 && brush.falloffPercent == 100.0,
              "Brush wheel values did not clamp at the opposite bounds.");
        brush.distanceUnit = BrushDistanceUnit::Miles;
        brush.radius = 100.0;
        scroll(0.5, false, false, true, false);
        scroll(-0.5, false, true, false, false);
        check(std::abs(brush.radius - 100.0 * std::sqrt(1.1)) < 0.001 &&
              brush.falloffPercent == 97.5, "Fractional wheel input was not preserved.");
        scroll(1000.0, false, false, true, false);
        check(brush.radius == static_cast<float>(MaximumBrushRadius(BrushDistanceUnit::Miles)),
              "Brush wheel did not respect the radius limit in miles.");
        scroll(std::numeric_limits<double>::quiet_NaN(), false, false, true, false);
        check(std::isfinite(brush.radius) && camera.GetZoom() == 1.0F,
              "Non-finite wheel input changed the brush or zoom.");
        scroll(1.0, false, false, false, false);
        check(camera.GetZoom() > 1.0F, "Unmodified wheel did not zoom with a brush active.");
        camera.Reset();

        panelClick("Falloff (%)");
        const double falloffStart = brush.falloffPercent;
        const auto horizontal = RouteScroll(&ui, camera, 1.0, 0.0, false, false, false, false);
        check(horizontal.first == 0.0 && horizontal.second == 0.0,
              "Horizontal wheel was not handled.");
        frame();
        check(std::abs(brush.falloffPercent - (falloffStart + 1.0)) < 0.001,
              "Horizontal wheel did not adjust the selected common slider.");
        const auto captured = RouteScroll(&ui, camera, 0.0, -1.0, true, false, false, true);
        frame();
        check(captured.second == 0.0 && std::abs(brush.falloffPercent - falloffStart) < 0.001,
              "Shift+wheel over the brush panel did not adjust the selected control.");
        const auto mixed = RouteScroll(&ui, camera, 1.0, 1.0, false, false, false, false);
        frame();
        check(mixed.first == 0.0 && mixed.second == 1.0 && camera.GetZoom() > 1.0F &&
              std::abs(brush.falloffPercent - (falloffStart + 1.0)) < 0.001,
              "Combined horizontal and vertical scrolling did not adjust and zoom independently.");
        camera.Reset();
        selectBrushCombo("Distance unit", 0, 0, "Kilometres");
        const double kilometres = brush.radius;
        scroll(1.0, true, false, false, false);
        frame();
        check(brush.distanceUnit == BrushDistanceUnit::Miles &&
              std::abs(brush.radius - kilometres * 0.621371192) < 0.001,
              "Selected common combo did not update its associated units.");

        auto& scripted = UIManagerTestAccess::scriptedBrush(ui);
        const auto controls = BrushScriptFile::Parse(
            "name='controls'\nscript='amount + count + logarithmic'\n"
            "[[parameter]]\nname='amount'\ntype='float'\ncontrol='slider'\n"
            "min=0\nmax=100\ndefault=50\n"
            "[[parameter]]\nname='count'\ntype='integer'\ncontrol='spin'\n"
            "min=0\nmax=10\ndefault=5\n"
            "[[parameter]]\nname='mode'\ntype='choice'\nchoices=['one','two','three']\ndefault='one'\n"
            "[[parameter]]\nname='logarithmic'\ntype='float'\ncontrol='slider'\n"
            "min=1\nmax=10000\nscale='log'\ndefault=100\n"
            "[[parameter]]\nname='text'\ntype='float'\ncontrol='text'\n"
            "min=0\nmax=100\ndefault=7\n"
            "[[parameter]]\nname='integerSlider'\ntype='integer'\ncontrol='slider'\n"
            "min=0\nmax=10\ndefault=5\n"
            "[[parameter]]\nname='floatSpin'\ntype='float'\ncontrol='spin'\n"
            "min=1\nmax=10000\nscale='log'\ndefault=100\n");
        scripted.SetScript(controls.script, controls.parameters);
        frame();
        panelClick("###ScriptParameter", 0);
        const double start = std::get<double>(scripted.GetParameterValues()[0]);
        scroll(1.0, true, false, false, false);
        frame();
        check(std::abs(std::get<double>(scripted.GetParameterValues()[0]) - start - 1.0) < 1e-8 &&
              camera.GetZoom() == 1.0F, "Shift+wheel did not adjust the selected slider.");
        key(ImGuiKey_UpArrow);
        check(std::abs(std::get<double>(scripted.GetParameterValues()[0]) - start - 2.0) < 1e-8,
              "Up did not increase the selected slider.");
        key(ImGuiKey_DownArrow);
        check(std::abs(std::get<double>(scripted.GetParameterValues()[0]) - start - 1.0) < 1e-8,
              "Down did not decrease the selected slider.");
        RouteScroll(&ui, camera, -1000.0, 0.0, false, false, false, false);
        frame();
        check(std::get<double>(scripted.GetParameterValues()[0]) == 0.0,
              "Horizontal wheel did not clamp the selected slider.");

        panelClick("###ScriptParameter", 1);
        const double spinStart = std::get<double>(scripted.GetParameterValues()[1]);
        scroll(0.5, true, false, false, false);
        frame();
        check(std::get<double>(scripted.GetParameterValues()[1]) == spinStart,
              "Fractional spin input should wait for a whole step.");
        scroll(0.5, true, false, false, false);
        frame();
        check(std::get<double>(scripted.GetParameterValues()[1]) == spinStart + 1.0,
              "Shift+wheel did not adjust the selected spin box.");
        key(ImGuiKey_UpArrow);
        check(std::get<double>(scripted.GetParameterValues()[1]) == spinStart + 2.0,
              "Up did not increase the selected spin box.");
        key(ImGuiKey_DownArrow);
        check(std::get<double>(scripted.GetParameterValues()[1]) == spinStart + 1.0,
              "Down did not decrease the selected spin box.");

        panelClick("###ScriptParameter", 2);
        frame();
        auto* choices = ImGui::FindWindowByName("##Combo_00");
        check(choices && choices->Active, "Parameter choice did not open.");
        click(choices->DC.CursorStartPos.x + 10.0F,
              choices->DC.CursorStartPos.y + ImGui::GetTextLineHeight() * 0.5F);
        scroll(1.0, true, false, false, false);
        frame();
        check(std::get<std::string>(scripted.GetParameterValues()[2]) == "two",
              "Shift+wheel did not advance the selected choice.");
        key(ImGuiKey_DownArrow);
        check(std::get<std::string>(scripted.GetParameterValues()[2]) == "one",
              "Down did not decrement the selected choice.");

        panelClick("###ScriptParameter", 3);
        const double logStart = std::get<double>(scripted.GetParameterValues()[3]);
        scroll(1.0, true, false, false, false);
        frame();
        check(std::abs(std::get<double>(scripted.GetParameterValues()[3]) -
                       logStart * std::pow(10000.0, 0.01)) < 1e-7,
              "Logarithmic slider did not use logarithmic wheel steps.");

        panelClick("###ScriptParameter", 4);
        const auto logBeforeText = std::get<double>(scripted.GetParameterValues()[3]);
        const auto textWheel = RouteScroll(&ui, camera, 0.0, 1.0, true, false, false, true);
        check(textWheel.second == 1.0, "Text editing did not retain its UI wheel event.");
        scroll(1.0, true, false, false, false);
        frame();
        key(ImGuiKey_UpArrow);
        check(std::get<double>(scripted.GetParameterValues()[4]) == 7.0 &&
              std::get<double>(scripted.GetParameterValues()[3]) == logBeforeText,
              "Input while editing text changed a parameter.");

        panelClick("###ScriptParameter", 5);
        const double integerStart = std::get<double>(scripted.GetParameterValues()[5]);
        scroll(1.0, true, false, false, false);
        frame();
        check(std::get<double>(scripted.GetParameterValues()[5]) == integerStart + 1.0,
              "Integer slider did not use whole steps.");
        scroll(1000.0, true, false, false, false);
        frame();
        check(std::get<double>(scripted.GetParameterValues()[5]) == 10.0,
              "Integer slider did not clamp at its maximum.");

        panelClick("###ScriptParameter", 6);
        const double floatStart = std::get<double>(scripted.GetParameterValues()[6]);
        scroll(1.0, true, false, false, false);
        frame();
        check(std::abs(std::get<double>(scripted.GetParameterValues()[6]) - floatStart * 1.01) < 1e-8,
              "Float spin box did not use its configured step.");

        selectMenuItem(2, 0, "Radius Selection");
        auto& selection = UIManagerTestAccess::selection(ui);
        selection.radius = 100.0;
        scroll(1.0, true, false, false, false);
        scroll(1.0, false, true, false, false);
        check(std::abs(selection.radius - 110.0) < 0.001 && selection.falloffPercent == 30.0 &&
              camera.GetZoom() == 1.0F, "Radius selection wheel shortcuts failed.");
        const auto selectionText = panelText(1);
        check(selectionText.find("110.0") != std::string::npos &&
              selectionText.find("30%") != std::string::npos,
              "Selection panel did not display wheel-adjusted values.");
        selectMenuItem(2, 1, "Polygon Selection");
        scroll(1.0, true, false, false, false);
        check(camera.GetZoom() > 1.0F, "Polygon selection unexpectedly intercepted wheel zoom.");
        camera.Reset();

        selectMenuItem(3, 0, "Raster Stamp");
        scroll(1.0, true, false, false, false);
        scroll(1.0, false, true, false, false);
        check(std::abs(UIManagerTestAccess::scale(ui) - 1.1) < 0.001 &&
              UIManagerTestAccess::stamp(ui).falloffPercent == 30.0 &&
              camera.GetZoom() == 1.0F, "Stamp wheel shortcuts failed.");
        const auto stampText = panelText(2);
        check(stampText.find("1.1") != std::string::npos &&
              stampText.find("30%") != std::string::npos &&
              std::abs(UIManagerTestAccess::stamp(ui).kilometresPerPixel - 1.1) < 0.001,
              "Stamp panel or scale did not reflect wheel-adjusted values.");
        scroll(1.0, false, false, true, false);
        check(UIManagerTestAccess::stamp(ui).clockwiseDegrees == 5.0 && camera.GetZoom() == 1.0F,
              "Alt+wheel no longer rotates the stamp.");
        scroll(1.0, false, true, true, false);
        check(UIManagerTestAccess::stamp(ui).clockwiseDegrees == 5.0 &&
              UIManagerTestAccess::stamp(ui).falloffPercent == 35.0,
              "Ctrl did not take precedence over stamp rotation.");
        return;
    }
    if (stampOnly) {
        CameraController camera;
        const auto scroll = [&](double offset, bool alt, bool captured) {
            if (!ui.HandleStampScroll(offset, alt, captured)) {
                camera.HandleScroll(offset, captured);
            }
        };
        scroll(1.0, true, false);
        check(camera.GetZoom() > 1.0F, "Alt+wheel without the stamp did not zoom.");
        camera.Reset();
        selectMenuItem(3, 0, "Raster Stamp");
        check(ui.IsBrushActive(), "Raster stamp did not activate.");
        panelClick("Browse##stamp");
        frame();
        check(dialogOpen(), "Stamp file browser did not open.");
        selectRow(0);
        key(ImGuiKey_Enter);
        selectRow(1);
        key(ImGuiKey_Enter);
        check(!dialogOpen(), "Stamp file browser did not load the image.");
        panelClick("Distance per pixel");
        shortcut(ImGuiKey_A);
        ImGui::GetIO().AddInputCharactersUTF8("2000");
        frame();
        key(ImGuiKey_Enter);
        auto* panel = ImGui::FindWindowByName("###BrushParameters");
        ImGui::SetWindowPos(panel, ImVec2(10.0F, 50.0F));
        frame();
        const auto target = grid.GetSnapshot()->FindNearest({0.0, -1.0, 0.0});
        const auto point = grid.GetSnapshot()->GetVertices()[target].position;
        const auto display = ImGui::GetIO().DisplaySize;
        const float horizontal = 1.15F * display.x / display.y;
        const ImVec2 screen((point.x / horizontal + 1.0F) * display.x * 0.5F,
                            (1.0F - point.z / 1.15F) * display.y * 0.5F);
        const auto previewVertex = [&] {
            ImGui::GetIO().AddMousePosEvent(screen.x, screen.y);
            frame();
            const auto& vertices = ImGui::GetBackgroundDrawList()->VtxBuffer;
            check(!vertices.empty(), "Stamp preview was not drawn.");
            return vertices[0].pos;
        };
        const auto samePosition = [](ImVec2 a, ImVec2 b) {
            return std::abs(a.x - b.x) < 0.02F && std::abs(a.y - b.y) < 0.02F;
        };
        const auto setScale = [&](const char* value) {
            panelClick("Distance per pixel");
            shortcut(ImGuiKey_A);
            ImGui::GetIO().AddInputCharactersUTF8(value);
            frame();
            key(ImGuiKey_Enter);
        };
        const ImVec2 originalPreview = previewVertex();
        check(ui.HandleBrushScroll(1.0, true, false, false),
              "Shift+wheel did not adjust the stamp.");
        check(!samePosition(previewVertex(), originalPreview),
              "Shift+wheel did not resize the stamp preview.");
        check(ui.HandleBrushScroll(-1.0, true, false, false),
              "Negative Shift+wheel did not adjust the stamp.");
        check(samePosition(previewVertex(), originalPreview),
              "Opposite wheel input did not restore the stamp preview size.");
        selectBrushCombo("Distance unit", 0, 2, "Degrees");
        check(samePosition(previewVertex(), originalPreview),
              "Changing kilometres to degrees changed the stamp size.");
        setScale("10");
        const ImVec2 degreesPreview = previewVertex();
        check(!samePosition(degreesPreview, originalPreview),
              "Editing the degree scale did not change the stamp size.");
        click(screen.x, screen.y);
        std::vector<float> degreeElevations;
        for (const auto& vertex : grid.GetSnapshot()->GetVertices()) {
            degreeElevations.push_back(vertex.elevation);
        }
        check(degreeElevations[target] > 32000.0F, "Degree-scale stamp did not apply.");
        shortcut(ImGuiKey_Z);
        grid.SetPlanetRadius(12742.0);
        check(samePosition(previewVertex(), degreesPreview),
              "Changing planet radius did not preserve the degree scale.");
        grid.SetPlanetRadius(6371.0);
        selectBrushCombo("Distance unit", 0, 0, "Kilometres");
        setScale("1111.94926644559");
        check(samePosition(previewVertex(), degreesPreview),
              "Degrees per pixel did not match projected distance at the planet radius.");
        click(screen.x, screen.y);
        const auto kilometreStamp = grid.GetSnapshot();
        for (std::size_t i = 0; i < degreeElevations.size(); ++i) {
            check(kilometreStamp->GetVertices()[i].elevation == degreeElevations[i],
                  "Degree and equivalent kilometre stamps changed different elevations.");
        }
        shortcut(ImGuiKey_Z);
        selectBrushCombo("Distance unit", 0, 1, "Miles");
        check(samePosition(previewVertex(), degreesPreview),
              "Changing kilometres to miles changed the stamp size.");
        selectBrushCombo("Distance unit", 0, 2, "Degrees");
        check(samePosition(previewVertex(), degreesPreview),
              "Changing miles to degrees changed the stamp size.");
        selectBrushCombo("Distance unit", 0, 0, "Kilometres");
        setScale("2000");
        ImGui::GetIO().AddMousePosEvent(screen.x, screen.y);
        frame();
        check(!ImGui::GetIO().WantCaptureMouse, "Stamp target is covered by a UI window.");
        check(!ImGui::GetBackgroundDrawList()->VtxBuffer.empty(),
              "Stamp preview did not appear immediately on the globe.");
        const auto firstPreviewVertex = ImGui::GetBackgroundDrawList()->VtxBuffer[0].pos;
        ImGui::GetIO().AddMousePosEvent(screen.x + 20.0F, screen.y);
        frame();
        const auto& movedPreview = ImGui::GetBackgroundDrawList()->VtxBuffer;
        check(!movedPreview.empty() &&
              (movedPreview[0].pos.x != firstPreviewVertex.x ||
               movedPreview[0].pos.y != firstPreviewVertex.y),
              "Stamp preview did not follow the moving pointer.");
        ImGui::GetIO().AddMousePosEvent(-10.0F, -10.0F);
        frame();
        check(ImGui::GetBackgroundDrawList()->VtxBuffer.empty(),
              "Stamp preview appeared outside the globe.");
        ImGui::GetIO().AddMousePosEvent(screen.x, screen.y);
        frame();
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame();
        const auto stamped = grid.GetSnapshot();
        check(stamped->GetVertices()[target].elevation > 32000.0F,
              "Stamp click did not change the target vertex.");
        ImGui::GetIO().AddMousePosEvent(screen.x + 100.0F, screen.y);
        frame();
        check(!ImGui::GetBackgroundDrawList()->VtxBuffer.empty(),
              "Stamp preview disappeared while dragging.");
        frame();
        check(grid.GetSnapshot() == stamped, "Dragging applied an additional stamp.");
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Middle, true);
        frame();
        check(!ImGui::GetBackgroundDrawList()->VtxBuffer.empty(),
              "Stamp preview disappeared during middle-button navigation.");
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Middle, false);
        frame();
        shortcut(ImGuiKey_Z);
        check(grid.GetSnapshot()->GetVertices()[target].elevation == 0.0F,
              "Undo did not restore the layer.");
        shortcut(ImGuiKey_Y);
        check(grid.GetSnapshot()->GetVertices()[target].elevation > 32000.0F,
              "Redo did not restore the stamp.");
        const auto checkRotation = [&](double value) {
            frame();
            auto* rotationPanel = ImGui::FindWindowByName("###BrushParameters");
            const auto id = rotationPanel->GetID("Clockwise rotation");
            ImGui::SetScrollY(rotationPanel, 0.0F);
            frame();
            bool found = false;
            for (float y = rotationPanel->InnerRect.Min.y + 2.0F;
                 y < rotationPanel->InnerRect.Max.y && !found; y += 5.0F) {
                for (float x = rotationPanel->InnerRect.Min.x + 10.0F;
                     x < rotationPanel->InnerRect.Max.x; x += 14.0F) {
                    ImGui::GetIO().AddMousePosEvent(x, y);
                    frame();
                    if (ImGui::GetCurrentContext()->HoveredId == id) {
                        found = true;
                        break;
                    }
                }
            }
            check(found, "Stamp rotation slider was not found.");
            ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
            ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
            frame();
            ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
            ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
            frame();
            const auto* state = ImGui::GetInputTextState(id);
            check(state != nullptr, "Stamp rotation slider did not enter text mode.");
            check(std::abs(std::stod(state->InitialTextA.Data) - value) < 0.01,
                  "Stamp rotation panel did not show the expected angle.");
            key(ImGuiKey_Enter);
        };
        const ImVec2 unrotated = previewVertex();
        scroll(1.0, true, false);
        check(camera.GetZoom() == 1.0F, "Alt+wheel zoomed while the stamp was selected.");
        checkRotation(5.0);
        check(!samePosition(previewVertex(), unrotated), "Alt+wheel did not rotate the preview.");
        scroll(35.0, true, false);
        checkRotation(180.0);
        scroll(1.0, true, false);
        checkRotation(-175.0);
        scroll(-2.0, true, false);
        checkRotation(175.0);
        scroll(0.5, true, false);
        checkRotation(177.5);
        scroll(1.0, true, true);
        checkRotation(177.5);
        check(camera.GetZoom() == 1.0F, "Captured mouse wheel zoomed the globe.");
        scroll(1.0, false, false);
        check(camera.GetZoom() > 1.0F, "Unmodified mouse wheel did not zoom.");
        checkRotation(177.5);
        camera.Reset();
        selectBrushCombo("Projection", 0, 2, "Equirectangular");
        scroll(1.0, true, false);
        check(camera.GetZoom() == 1.0F, "Alt+wheel zoomed for an equirectangular stamp.");
        selectBrushCombo("Projection", 0, 1, "Azimuthal equidistant");
        checkRotation(177.5);
        scroll(1.0, true, false);
        checkRotation(-177.5);
        selectMenuItem(3, 0, "Refresh brushes");
        check(ui.IsBrushActive(), "Refreshing scripts deactivated the raster stamp.");
        selectMenuItem(3, 0, "Raster Stamp");
        check(!ui.IsBrushActive(), "Raster stamp did not deactivate.");
        scroll(1.0, true, false);
        check(camera.GetZoom() > 1.0F, "Alt+wheel still intercepted zoom after deactivation.");
        return;
    }

    const auto verifyDensityChange = [&] {
        grid.SetSelectionWeights(std::vector<float>(grid.GetSnapshot()->GetVertices().size(), 0.25F));
        selectMenuItem(0, 4, "Planet...");
        planetTab("Geometry");
        enterPointCount();
        check(hasHistoryWarning("Planet") == (ui.GetUndoStack().Size() != 0),
              "Planet warning did not match the pending density change and history.");
        replaceDialogText("Planet", "Planet radius (km)", "4000");
        clickDialogItem("Planet", "Apply");
        const auto generationDeadline = std::chrono::steady_clock::now() +
                                        std::chrono::seconds(25);
        while (grid.GetSnapshot()->GetVertices().size() != 100'000 &&
               std::chrono::steady_clock::now() < generationDeadline) {
            frame();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        check(!dialogOpen() && grid.GetSnapshot()->GetVertices().size() == 100'000 &&
              grid.GetSnapshot()->GetOptions().pointCount == 100'000 &&
              grid.GetSnapshot()->GetOptions().planetRadius == 4000.0 &&
              grid.GetSnapshot()->HasSelection(),
              "Planet Geometry did not regenerate the requested point count with its shared radius.");
        for (const auto& vertex : grid.GetSnapshot()->GetVertices()) {
            check(vertex.elevation == 100.0F && vertex.selectionWeight == 0.25F,
                  "Planet density change discarded edited terrain or selection.");
        }
        renderer.Draw(256, 256);
    };
    if (densityOnly) {
        grid.SetElevations(std::vector<float>(grid.GetSnapshot()->GetVertices().size(), 100.0F));
        grid.SetSelectionWeights(std::vector<float>(grid.GetSnapshot()->GetVertices().size(), 0.25F));
        selectMenuItem(0, 4, "Planet...");
        planetTab("Geometry");
        editPlanetSlider("Relaxation Passes (Lloyd)", "1");
        clickDialogItem("Planet", "Apply");
        check(grid.GetSnapshot()->GetOptions().relaxationIterations == 1 &&
              grid.GetSnapshot()->GetVertices().size() == 1000 &&
              grid.GetSnapshot()->HasSelection(),
              "Changing Planet relaxation passes did not regenerate the grid with selection.");
        for (const auto& vertex : grid.GetSnapshot()->GetVertices()) {
            check(vertex.elevation == 100.0F && vertex.selectionWeight == 0.25F,
                  "Planet relaxation change discarded edited terrain or selection.");
        }
        grid.SetElevations(std::vector<float>(grid.GetSnapshot()->GetVertices().size(), 100.0F));
        selectMenuItem(0, 4, "Planet...");
        planetTab("Geometry");
        enterPointCount();
        check(!hasHistoryWarning("Planet"), "Planet warned with empty history.");
        key(ImGuiKey_Escape);
        check(!dialogOpen(), "Esc did not close the Planet dialog.");
        grid.SetSelectionWeights(std::vector<float>(grid.GetSnapshot()->GetVertices().size(), 0.25F));
        selectMenuItem(2, 3, "Clear Selection");
        shortcut(ImGuiKey_Z);
        check(!ui.GetUndoStack().CanUndo() && ui.GetUndoStack().CanRedo(),
              "Expected redo-only history for the regeneration warning test.");
        selectMenuItem(0, 4, "Planet...");
        planetTab("Geometry");
        editPlanetSlider("Relaxation Passes (Lloyd)", "2");
        check(hasHistoryWarning("Planet"),
              "Planet did not warn that changing relaxation passes clears history.");
        key(ImGuiKey_Escape);
        check(!dialogOpen() && grid.GetSnapshot()->GetOptions().relaxationIterations == 1,
              "Cancelling a relaxation change modified the grid.");
        selectMenuItem(0, 4, "Planet...");
        planetTab("Geometry");
        replaceDialogText("Planet", "Planet radius (km)", "4000");
        check(!hasHistoryWarning("Planet"), "Planet warned for a radius-only change.");
        key(ImGuiKey_Escape);
        check(!dialogOpen(), "Esc did not close the Planet dialog.");
        verifyDensityChange();
        check(ui.GetUndoStack().Size() == 0, "Regeneration did not clear history.");
        return;
    }

    frame();
    frame();
    frame();
    selectMenuItem(3, 0, "Elevation Brush");
    checkBrushSlider("Falloff (%)", 3, true);
    constexpr std::array operationNames{"Replace", "Minimum", "Maximum"};
    for (int operation = 0; operation <= 2; ++operation) {
        selectBrushCombo("Operation", 0, operation, operationNames[operation]);
        checkBrushSlider("Elevation", 4, true);
    }
    selectBrushCombo("Distance unit", 1, 1, "Miles");
    selectMenuItem(3, 1, "Raise/Lower Brush");
    checkBrushSlider("Intensity (%)", 4, true);
    selectBrushCombo("Operation", 0, 1, "Lower");
    checkBrushSlider("Intensity (%)", 4, true);
    selectMenuItem(3, 0, "Elevation Brush");
    checkBrushSlider("Elevation", 4, true);
    selectMenuItem(3, 0, "Gaussian Blur");
    const auto readParameterNumber = [&](int index) {
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
        panelClick("###ScriptParameter", index);
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
        frame();
        const auto* panel = ImGui::FindWindowByName("###BrushParameters");
        const auto id = ImHashStr("###ScriptParameter", 0,
            ImHashData(&index, sizeof(index), panel->IDStack.back()));
        const auto* input = ImGui::GetInputTextState(id);
        check(input != nullptr, "Script parameter did not enter numeric input mode.");
        const double value = std::stod(input->TextA.Data);
        key(ImGuiKey_Escape);
        return value;
    };
    check(std::abs(readParameterNumber(1) - 100.0) < 0.001,
          "Gaussian blur range did not use its TOML default.");
    selectBrushCombo("Blur distance unit", 0, 1, "Miles");
    check(std::abs(readParameterNumber(1) - 62.1371192) < 0.001,
          "Changing Gaussian blur units did not preserve the physical range.");
    selectMenuItem(3, 0, "Elevation Brush");
    openDialog();
    selectRow(0);
    key(ImGuiKey_Enter);
    check(dialogOpen(),
          "Opening a folder closed the file dialog.");
    selectRow(0);
    key(ImGuiKey_Enter);
    check(dialogOpen(),
          "Invalid image closed the dialog instead of allowing retry.");
    check(grid.GetSnapshot()->GetVertices()[0].elevation == 0.0F,
          "Invalid image changed the grid.");
    selectRow(1);
    key(ImGuiKey_Enter);
    check(!dialogOpen(),
          "Selecting a compatible raster did not close the dialog.");
    check(grid.GetSnapshot()->GetVertices()[0].elevation == 32767.0F,
          "Selected raster did not update grid elevations.");
    const auto paintedSnapshot = grid.GetSnapshot();
    selectMenuItem(0, 6, "Settings...");
    auto* settings = ImGui::FindWindowByName("Settings");
    check(settings != nullptr && settings->Active, "Settings dialog did not open.");
    const float rowHeight = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y;
    auto focusSpeed = [&] {
        click(settings->DC.CursorStartPos.x + 30.0F,
              settings->DC.CursorStartPos.y + rowHeight +
              ImGui::GetFrameHeight() * 0.5F);
    };
    auto editSpeed = [&](const char* text) {
        focusSpeed();
        shortcut(ImGuiKey_A);
        ImGui::GetIO().AddInputCharactersUTF8(text);
        frame();
        key(ImGuiKey_Enter);
    };
    auto settingsButton = [&](bool apply) {
        frame();
        frame();
        const float applyWidth = ImGui::CalcTextSize("Apply").x +
                                 ImGui::GetStyle().FramePadding.x * 2.0F;
        const float x = apply ? applyWidth * 0.5F :
            applyWidth + ImGui::GetStyle().ItemSpacing.x +
            ImGui::CalcTextSize("Cancel").x * 0.5F + ImGui::GetStyle().FramePadding.x;
        click(settings->DC.CursorStartPos.x + x,
              settings->DC.CursorPosPrevLine.y + ImGui::GetFrameHeight() * 0.5F);
    };
    focusSpeed();
    auto* speedInput = ImGui::GetInputTextState(settings->GetID("Raise/Lower speed (units/s)"));
    check(speedInput != nullptr && std::string_view(speedInput->TextA.Data) == "8192",
          "Settings did not expose the default Raise/Lower speed.");
    editSpeed("4096");
    settingsButton(true);
    check(!dialogOpen(), "Valid Raise/Lower speed did not apply.");
    check(grid.GetSnapshot() == paintedSnapshot, "Changing brush speed regenerated the terrain.");
    selectMenuItem(0, 6, "Settings...");
    focusSpeed();
    speedInput = ImGui::GetInputTextState(settings->GetID("Raise/Lower speed (units/s)"));
    check(speedInput != nullptr && std::string_view(speedInput->TextA.Data) == "4096",
          "Settings did not retain the configured Raise/Lower speed.");
    editSpeed("-1");
    settingsButton(true);
    check(dialogOpen() && grid.GetSnapshot() == paintedSnapshot,
          "Invalid Raise/Lower speed applied or changed the terrain.");
    settingsButton(false);
    check(!dialogOpen(), "Cancel did not close the Settings dialog.");
    selectMenuItem(0, 6, "Settings...");
    focusSpeed();
    speedInput = ImGui::GetInputTextState(settings->GetID("Raise/Lower speed (units/s)"));
    check(speedInput != nullptr && std::string_view(speedInput->TextA.Data) == "4096",
          "Invalid or cancelled speed edits changed the configured speed.");
    settingsButton(false);
    const auto target = grid.GetSnapshot()->FindNearest({0.0, -1.0, 0.0});
    const auto point = grid.GetSnapshot()->GetVertices()[target].position;
    const auto display = ImGui::GetIO().DisplaySize;
    const float horizontal = 1.15F * display.x / display.y;
    const ImVec2 targetScreen((point.x / horizontal + 1.0F) * display.x * 0.5F,
                              (1.0F - point.z / 1.15F) * display.y * 0.5F);
    selectBrushCombo("Operation", 0, 1, "Minimum");
    {
        auto* panel = ImGui::FindWindowByName("###BrushParameters");
        const auto point = panelClick("Outer radius");
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
        click(panel->DC.CursorStartPos.x + panel->ItemWidthDefault * 0.5F, point.y);
        key(ImGuiKey_A);
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
        frame();
        ImGui::GetIO().AddInputCharactersUTF8("1500");
        frame();
        key(ImGuiKey_Enter);
    }
    auto elevationStroke = [&](int heldFrames) {
        ImGui::GetIO().AddMousePosEvent(targetScreen.x, targetScreen.y);
        frame();
        ImGui::GetIO().DeltaTime = 0.5F;
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        for (int held = 0; held < heldFrames; ++held) {
            frame();
        }
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
        ImGui::GetIO().DeltaTime = 1.0F / 60.0F;
        std::vector<float> elevations;
        for (const auto& vertex : grid.GetSnapshot()->GetVertices()) {
            elevations.push_back(vertex.elevation);
        }
        shortcut(ImGuiKey_Z);
        return elevations;
    };
    const auto clicked = elevationStroke(1);
    check(clicked[target] < 32767.0F, "Elevation brush click did not change the terrain.");
    check(elevationStroke(6) == clicked,
          "Holding the elevation brush still applied it more than once.");
    check(grid.GetSnapshot()->GetVertices()[target].elevation == 32767.0F,
          "Undo did not restore the elevation brush stroke.");
    selectMenuItem(3, 1, "Raise/Lower Brush");
    selectBrushCombo("Operation", 0, 1, "Lower");
    checkBrushSlider("Intensity (%)", 4, true, 0.999F);
    ImGui::GetIO().AddMousePosEvent(targetScreen.x, targetScreen.y);
    frame();
    ImGui::GetIO().DeltaTime = 0.5F;
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    frame();
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    frame();
    ImGui::GetIO().DeltaTime = 1.0F / 60.0F;
    check(std::abs(grid.GetSnapshot()->GetVertices()[target].elevation - 30719.0F) < 0.01F,
          "Raise/Lower stroke did not use the speed configured in Settings.");
    shortcut(ImGuiKey_Z);
    check(grid.GetSnapshot()->GetVertices()[target].elevation == 32767.0F,
          "Undo did not restore the Raise/Lower stroke.");
    shortcut(ImGuiKey_Y);
    check(std::abs(grid.GetSnapshot()->GetVertices()[target].elevation - 30719.0F) < 0.01F,
          "Redo did not restore the Raise/Lower stroke.");
    shortcut(ImGuiKey_Z);
    shortcut(ImGuiKey_Z);
    check(grid.GetSnapshot()->GetVertices()[0].elevation == 0.0F,
          "Ctrl+Z did not undo the raster import.");
    shortcut(ImGuiKey_Y);
    check(grid.GetSnapshot()->GetVertices()[0].elevation == 32767.0F,
          "Ctrl+Y did not redo the raster import.");
    openDialog();
    for (int i = 0; i < 30; ++i) {
        frame();
    }
    selectRow(1);
    check(dialogOpen(), "Single-click opened a raster instead of selecting it.");
    selectRow(1);
    check(!dialogOpen(), "Double-click did not open the selected raster.");
    openDialog();
    key(ImGuiKey_Escape);
    check(!dialogOpen(),
          "Escape did not cancel the dialog.");
    check(grid.GetSnapshot()->GetVertices()[0].elevation == 32767.0F,
          "Cancel changed the loaded raster.");

    for (const int tool : {0, 1}) {
        selectMenuItem(2, tool, tool == 0 ? "Radius Selection" : "Polygon Selection");
        const auto restoreSelection = [&] {
            const std::vector<float> weights(grid.GetSnapshot()->GetVertices().size(), 0.25F);
            grid.SetSelectionWeights(weights);
            renderer.UpdateSelection(grid.GetSnapshot()->GetVertices(), true);
        };
        restoreSelection();
        const ImVec2 viewportBackground(1270.0F, 790.0F);
        for (const auto button : {ImGuiMouseButton_Middle, ImGuiMouseButton_Right}) {
            ImGui::GetIO().AddMousePosEvent(viewportBackground.x, viewportBackground.y);
            frame();
            ImGui::GetIO().AddMouseButtonEvent(button, true);
            frame();
            ImGui::GetIO().AddMouseButtonEvent(button, false);
            frame();
            check(grid.GetSnapshot()->HasSelection() &&
                  grid.GetSnapshot()->GetVertices()[0].selectionWeight == 0.25F,
                  "Middle or right click on the viewport background cleared selection.");
        }
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
        click(viewportBackground.x, viewportBackground.y);
        check(grid.GetSnapshot()->HasSelection() &&
              grid.GetSnapshot()->GetVertices()[0].selectionWeight == 0.25F,
              "Shift-click on the viewport background changed selection.");
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
        frame();
        click(viewportBackground.x, viewportBackground.y);
        check(!grid.GetSnapshot()->HasSelection(),
              "A viewport-background click did not clear the selection.");
        for (const auto& vertex : grid.GetSnapshot()->GetVertices()) {
            check(vertex.selectionWeight == 0.0F,
                  "A viewport-background click left nonzero selection weights.");
        }
        shortcut(ImGuiKey_Z);
        check(grid.GetSnapshot()->HasSelection() &&
              grid.GetSnapshot()->GetVertices()[0].selectionWeight == 0.25F,
              "Undo did not restore the selection cleared from the viewport.");
        shortcut(ImGuiKey_Y);
        check(!grid.GetSnapshot()->HasSelection(),
              "Redo did not clear the selection again.");
        check(ui.IsBrushActive(), "Clearing selection deactivated the Select tool.");

        for (const auto position : {ImVec2(1200.0F, 8.0F), ImVec2(-10.0F, 400.0F),
                                    ImVec2(1290.0F, 400.0F)}) {
            restoreSelection();
            const auto beforeClick = grid.GetSnapshot();
            click(position.x, position.y);
            check(grid.GetSnapshot() == beforeClick,
                  "A click on the menu bar or outside the viewport changed selection.");
        }

        restoreSelection();
        const auto beforeMenu = grid.GetSnapshot();
        selectMenuItem(2, 2, "By value...");
        check(dialogOpen() && grid.GetSnapshot() == beforeMenu,
              "Opening a menu item changed the selection.");
        key(ImGuiKey_Escape);
        check(!dialogOpen() && grid.GetSnapshot() == beforeMenu,
              "Cancelling a menu dialog changed the selection.");

        auto* panel = ImGui::FindWindowByName("###SelectionOptions");
        check(panel != nullptr && panel->Active, "Selection options panel is not visible.");
        const float height = ImGui::GetFrameHeight();
        const ImVec2 widgetPosition(
            panel->DC.CursorStartPos.x + panel->ItemWidthDefault * 0.25F,
            panel->DC.CursorStartPos.y +
                (tool == 0 ? 2.0F * (height + ImGui::GetStyle().ItemSpacing.y) : 0.0F) +
                height * 0.5F);
        ImGui::GetIO().AddMousePosEvent(widgetPosition.x, widgetPosition.y);
        frame();
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame();
        if (tool == 0) {
            check(ImGui::GetCurrentContext()->ActiveId == panel->GetID("Falloff (%)"),
                  "Selection falloff slider was not activated.");
        }
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
        check(grid.GetSnapshot() == beforeMenu,
              "Clicking the selection options panel changed the selection.");
        selectMenuItem(2, 3, "Clear Selection");
        check(!grid.GetSnapshot()->HasSelection(),
              "The Clear Selection menu command did not clear the selection.");
        shortcut(ImGuiKey_Z);
        check(grid.GetSnapshot()->HasSelection() &&
              grid.GetSnapshot()->GetVertices()[0].selectionWeight == 0.25F,
              "Undo did not restore the selection cleared by the menu command.");
    }

    for (const int tool : {0, 1}) {
        for (const bool additive : {false, true}) {
            selectMenuItem(2, tool, tool == 0 ? "Radius Selection" : "Polygon Selection");
            const std::vector<float> original(grid.GetSnapshot()->GetVertices().size(), 0.25F);
            grid.SetSelectionWeights(original);
            renderer.UpdateSelection(grid.GetSnapshot()->GetVertices(), true);
            const auto globeClick = [&](float x, float y) {
                for (int i = 0; i < 25; ++i) {
                    frame();
                }
                click(x, y);
            };
            ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, additive);
            globeClick(640.0F, 350.0F);
            ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
            frame();
            if (tool == 1) {
                globeClick(700.0F, 450.0F);
                selectMenuItem(2, 2, "By value...");
                key(ImGuiKey_Escape);
                globeClick(580.0F, 450.0F);
                key(ImGuiKey_Enter);
            }
            const auto selected = grid.GetSnapshot();
            bool added = false;
            bool outside = false;
            for (const auto& vertex : selected->GetVertices()) {
                added |= vertex.selectionWeight > 0.25F;
                outside |= vertex.selectionWeight == (additive ? 0.25F : 0.0F);
                if (additive) {
                    check(vertex.selectionWeight >= 0.25F,
                          "Shift selection reduced an existing selection weight.");
                }
            }
            check(added && outside, "Selection did not preserve the requested add/replace mode.");
            shortcut(ImGuiKey_Z);
            for (const auto& vertex : grid.GetSnapshot()->GetVertices()) {
                check(vertex.selectionWeight == 0.25F,
                      "Undo did not restore the selection before add/replace.");
            }
            shortcut(ImGuiKey_Y);
            const auto redone = grid.GetSnapshot();
            for (std::size_t i = 0; i < original.size(); ++i) {
                check(redone->GetVertices()[i].selectionWeight ==
                          selected->GetVertices()[i].selectionWeight,
                      "Redo did not restore the add/replace selection.");
            }
            if (tool == 0) {
                selectMenuItem(2, 0, "Radius Selection");
            }
        }
    }

    std::vector<float> valueElevations(grid.GetSnapshot()->GetVertices().size(), 0.0F);
    valueElevations[0] = -100.0F;
    valueElevations[1] = -75.0F;
    valueElevations[2] = 50.0F;
    valueElevations[3] = 100.0F;
    valueElevations[4] = 120.0F;
    grid.SetElevations(valueElevations);
    renderer.UpdateElevations(grid.GetSnapshot()->GetVertices());
    const auto beforeValueSelection = grid.GetSnapshot();
    const auto valueDialog = [&] {
        auto* dialog = ImGui::FindWindowByName("Select By Value");
        check(dialog != nullptr && dialog->Active, "By value dialog did not open.");
        return dialog;
    };
    const auto editValueBound = [&](int row, const char* text) {
        auto* dialog = valueDialog();
        click(dialog->DC.CursorStartPos.x + ImGui::CalcTextSize("Between").x +
                  ImGui::GetStyle().ItemSpacing.x + 30.0F,
              dialog->DC.CursorStartPos.y + row * rowHeight +
                  ImGui::GetFrameHeight() * 0.5F);
        shortcut(ImGuiKey_A);
        ImGui::GetIO().AddInputCharactersUTF8(text);
        frame();
        key(ImGuiKey_Enter);
    };
    const auto valueDialogButton = [&](bool ok) {
        frame();
        frame();
        auto* dialog = valueDialog();
        const float okWidth = ImGui::CalcTextSize("OK").x +
                              ImGui::GetStyle().FramePadding.x * 2.0F;
        const float x = ok ? okWidth * 0.5F :
            okWidth + ImGui::GetStyle().ItemSpacing.x +
                ImGui::CalcTextSize("Cancel").x * 0.5F + ImGui::GetStyle().FramePadding.x;
        click(dialog->DC.CursorStartPos.x + x,
              dialog->DC.CursorPosPrevLine.y + ImGui::GetFrameHeight() * 0.5F);
    };
    selectMenuItem(2, 2, "By value...");
    editValueBound(0, "-100");
    editValueBound(1, "100");
    valueDialogButton(false);
    check(!dialogOpen() && grid.GetSnapshot() == beforeValueSelection,
          "Cancelling By value changed the model or left the dialog open.");
    selectMenuItem(2, 2, "By value...");
    editValueBound(0, "40000");
    valueDialogButton(true);
    check(dialogOpen() && grid.GetSnapshot() == beforeValueSelection,
          "Invalid value bounds changed selection or closed the dialog.");
    editValueBound(0, "100");
    editValueBound(1, "-100");
    valueDialogButton(true);
    check(!dialogOpen(), "OK did not close the By value dialog.");
    const auto byValue = grid.GetSnapshot();
    check(byValue->HasSelection() &&
          byValue->GetVertices()[0].selectionWeight == 0.0F &&
          byValue->GetVertices()[1].selectionWeight == 0.5F &&
          byValue->GetVertices()[2].selectionWeight == 1.0F &&
          byValue->GetVertices()[3].selectionWeight == 0.0F &&
          byValue->GetVertices()[4].selectionWeight == 0.0F,
          "By value dialog did not swap reversed bounds and apply the requested range.");
    shortcut(ImGuiKey_Z);
    check(grid.GetSnapshot()->HasSelection() == beforeValueSelection->HasSelection(),
          "Undo did not restore the previous selection active state.");
    for (std::size_t i = 0; i < valueElevations.size(); ++i) {
        check(grid.GetSnapshot()->GetVertices()[i].selectionWeight ==
                  beforeValueSelection->GetVertices()[i].selectionWeight &&
              grid.GetSnapshot()->GetVertices()[i].elevation == valueElevations[i],
              "Undo By value did not restore selection or changed elevation.");
    }
    shortcut(ImGuiKey_Y);
    for (std::size_t i = 0; i < valueElevations.size(); ++i) {
        check(grid.GetSnapshot()->GetVertices()[i].selectionWeight ==
                  byValue->GetVertices()[i].selectionWeight,
              "Redo did not restore By value selection.");
    }
    selectMenuItem(2, 2, "By value...");
    editValueBound(0, "-100");
    auto* betweenInput = ImGui::GetInputTextState(valueDialog()->GetID("##LowerBound"));
    check(betweenInput != nullptr, "Between label did not precede the lower-bound input.");
    valueDialogButton(false);

    const auto fillDialog = [&] {
        auto* dialog = ImGui::FindWindowByName("Fill Filter");
        check(dialog != nullptr && dialog->Active, "Fill filter dialog did not open.");
        return dialog;
    };
    const auto setFillValueToMaximum = [&] {
        auto* dialog = fillDialog();
        ImGui::GetIO().AddMousePosEvent(
            dialog->DC.CursorStartPos.x + dialog->ItemWidthDefault - 1.0F,
            dialog->DC.CursorStartPos.y + rowHeight + ImGui::GetFrameHeight() * 0.5F);
        frame();
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame();
        check(ImGui::GetCurrentContext()->ActiveId == dialog->GetID("Fill value"),
              "Fill value is not controlled by an interactive slider.");
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
    };
    const auto fillDialogApply = [&] {
        frame();
        frame();
        auto* dialog = fillDialog();
        const float buttonWidth = ImGui::CalcTextSize("Apply").x +
                                  ImGui::GetStyle().FramePadding.x * 2.0F;
        click(dialog->DC.CursorStartPos.x + buttonWidth * 0.5F,
              dialog->DC.CursorPosPrevLine.y + ImGui::GetFrameHeight() * 0.5F);
    };
    selectMenuItem(4, 0, "Fill...");
    setFillValueToMaximum();
    fillDialogApply();
    check(!dialogOpen(), "Valid Fill filter did not close its dialog.");
    const auto afterFill = grid.GetSnapshot();
    check(afterFill->GetVertices()[0].elevation == valueElevations[0] &&
          afterFill->GetVertices()[1].elevation == 16346.0F &&
          afterFill->GetVertices()[2].elevation == 32767.0F &&
          afterFill->GetVertices()[4].elevation == valueElevations[4],
          "Fill filter dialog did not blend using selection weights.");
    shortcut(ImGuiKey_Z);
    check(grid.GetSnapshot()->GetVertices()[1].elevation == valueElevations[1] &&
          grid.GetSnapshot()->GetVertices()[2].elevation == valueElevations[2],
          "Undo did not restore terrain after Fill filter.");
    shortcut(ImGuiKey_Y);
    check(grid.GetSnapshot()->GetVertices()[1].elevation == 16346.0F &&
          grid.GetSnapshot()->GetVertices()[2].elevation == 32767.0F,
          "Redo did not reapply the Fill filter.");

    const auto noiseDialog = [&] {
        auto* dialog = ImGui::FindWindowByName("Absolute Magnitude Noise");
        check(dialog != nullptr && dialog->Active, "Absolute Magnitude Noise dialog did not open.");
        return dialog;
    };
    const auto setNoiseAmplitude = [&](bool maximum) {
        auto* dialog = noiseDialog();
        click(dialog->DC.CursorStartPos.x + (maximum ? dialog->ItemWidthDefault - 1.0F : 1.0F),
              dialog->DC.CursorStartPos.y + ImGui::GetFrameHeight() * 0.5F);
    };
    const auto noiseDialogButton = [&](bool apply) {
        frame();
        frame();
        auto* dialog = noiseDialog();
        const float width = ImGui::CalcTextSize("Apply").x +
                            ImGui::GetStyle().FramePadding.x * 2.0F;
        const float x = apply ? width * 0.5F :
            width + ImGui::GetStyle().ItemSpacing.x +
                ImGui::CalcTextSize("Cancel").x * 0.5F + ImGui::GetStyle().FramePadding.x;
        click(dialog->DC.CursorStartPos.x + x,
              dialog->DC.CursorPosPrevLine.y + ImGui::GetFrameHeight() * 0.5F);
    };
    const auto beforeNoiseDialog = grid.GetSnapshot();
    selectMenuItem(4, 2, "Absolute Magnitude Noise...");
    setNoiseAmplitude(true);
    noiseDialogButton(false);
    check(!dialogOpen() && grid.GetSnapshot() == beforeNoiseDialog,
          "Cancelling noise changed terrain or left the dialog open.");
    selectMenuItem(4, 2, "Absolute Magnitude Noise...");
    setNoiseAmplitude(false);
    noiseDialogButton(true);
    check(!dialogOpen() && grid.GetSnapshot() == beforeNoiseDialog,
          "Zero-amplitude noise changed terrain.");
    std::vector<float> noiseTerrain(grid.GetSnapshot()->GetVertices().size(), -1000.0F);
    std::vector<float> noiseWeights(noiseTerrain.size());
    for (std::size_t i = 0; i < noiseWeights.size(); ++i) {
        noiseWeights[i] = i % 3 == 0 ? 0.0F : i % 3 == 1 ? 0.25F : 1.0F;
    }
    for (const bool selected : {false, true}) {
        grid.SetElevations(noiseTerrain);
        grid.SetSelectionWeights(noiseWeights, selected);
        renderer.UploadGrid(*grid.GetSnapshot());
        const auto before = grid.GetSnapshot();
        selectMenuItem(4, 2, "Absolute Magnitude Noise...");
        check(grid.GetSnapshot() == before, "Opening noise applied random variation before Apply.");
        setNoiseAmplitude(true);
        noiseDialogButton(true);
        check(!dialogOpen(), "Noise Apply did not close the dialog.");
        const auto after = grid.GetSnapshot();
        bool positive = false;
        bool negative = false;
        for (std::size_t i = 0; i < noiseTerrain.size(); ++i) {
            const float delta = after->GetVertices()[i].elevation - noiseTerrain[i];
            const double weight = selected ? noiseWeights[i] : 1.0;
            check(std::abs(delta) <= 152.4 * weight + 0.0001,
                  "Noise dialog ignored its amplitude, feet conversion, or selection feathering.");
            positive |= delta > 0.0F;
            negative |= delta < 0.0F;
            check(after->GetVertices()[i].selectionWeight == before->GetVertices()[i].selectionWeight,
                  "Noise changed selection weights.");
        }
        check(positive && negative, "Noise did not apply signed variation.");
        shortcut(ImGuiKey_Z);
        for (std::size_t i = 0; i < noiseTerrain.size(); ++i) {
            check(grid.GetSnapshot()->GetVertices()[i].elevation == noiseTerrain[i],
                  "Undo did not restore terrain before noise.");
        }
        shortcut(ImGuiKey_Y);
        for (std::size_t i = 0; i < noiseTerrain.size(); ++i) {
            check(grid.GetSnapshot()->GetVertices()[i].elevation == after->GetVertices()[i].elevation,
                  "Redo regenerated noise instead of restoring the exact result.");
        }
        check(grid.GetSnapshot()->HasSelection() == selected, "Noise changed selection state.");
        renderer.Draw(256, 256);
        check(glGetError() == GL_NO_ERROR, "Rendering noise produced an OpenGL error.");
    }

    const auto selectErosionItem = [&](int row, const char* label) {
        selectMenuItem(4, 1, "Erosion");
        frame();
        auto& popups = ImGui::GetCurrentContext()->OpenPopupStack;
        check(popups.Size >= 2 && popups.back().Window != nullptr,
              "Filter Erosion did not open a submenu.");
        auto* menu = popups.back().Window;
        ImGui::GetIO().AddMousePosEvent(menu->DC.CursorStartPos.x + 30.0F,
            menu->DC.CursorStartPos.y + row * ImGui::GetTextLineHeightWithSpacing() +
            ImGui::GetTextLineHeight() * 0.5F);
        frame();
        check(ImGui::GetCurrentContext()->HoveredId == menu->GetID(label),
              "Erosion submenu did not contain the expected filter.");
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame();
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
        frame();
    };
    const auto fillBasins = [&] { selectErosionItem(0, "Fill basins..."); };
    std::vector<float> basinTerrain(grid.GetSnapshot()->GetVertices().size(), -20.0F);
    const auto& basinEdges = grid.GetSnapshot()->GetHalfEdges();
    for (const auto& edge : basinEdges) {
        if (edge.originVertex == 0) {
            basinTerrain[static_cast<std::size_t>(
                basinEdges[static_cast<std::size_t>(edge.nextEdge)].originVertex)] = 100.0F;
        }
    }
    basinTerrain[0] = 1.0F;
    std::vector<float> basinSelection(basinTerrain.size(), 0.0F);
    for (const bool selected : {false, true}) {
        basinSelection[0] = selected ? 0.5F : 0.0F;
        grid.SetSelectionWeights(basinSelection, selected);
        grid.SetElevations(basinTerrain);
        renderer.UploadGrid(*grid.GetSnapshot());
        fillBasins();
        check(!dialogOpen(), "Fill basins should run immediately without a settings dialog.");
        const auto filled = grid.GetSnapshot();
        const float expected = selected ? 1.0F + ((100.0F + 1.0e-4F) - 1.0F) * 0.5F
                                        : 100.0F + 1.0e-4F;
        check(filled->GetVertices()[0].elevation == expected &&
              filled->GetVertices()[1].elevation == basinTerrain[1],
              "Fill basins menu did not fill the basin using the current selection.");
        shortcut(ImGuiKey_Z);
        for (std::size_t i = 0; i < basinTerrain.size(); ++i) {
            check(grid.GetSnapshot()->GetVertices()[i].elevation == basinTerrain[i],
                  "Undo did not restore the terrain before Fill basins.");
        }
        shortcut(ImGuiKey_Y);
        check(grid.GetSnapshot()->GetVertices()[0].elevation == expected &&
              grid.GetSnapshot()->HasSelection() == selected &&
              grid.GetSnapshot()->GetVertices()[0].selectionWeight == basinSelection[0],
              "Redo did not restore filled basins or changed the selection.");
        renderer.Draw(256, 256);
        check(glGetError() == GL_NO_ERROR, "Rendering filled basins produced an OpenGL error.");
    }
    std::fill(basinTerrain.begin(), basinTerrain.end(), 32767.0F);
    basinTerrain[0] = 1.0F;
    grid.SetElevations(basinTerrain);
    renderer.UploadGrid(*grid.GetSnapshot());
    fillBasins();
    const auto* basinError = ImGui::FindWindowByName("Fill Basins Error");
    check(dialogOpen() && basinError != nullptr && basinError->Active,
          "Fill basins did not display an error for unrepresentable drainage.");
    for (std::size_t i = 0; i < basinTerrain.size(); ++i) {
        check(grid.GetSnapshot()->GetVertices()[i].elevation == basinTerrain[i],
              "Failed Fill basins partially modified terrain.");
    }
    key(ImGuiKey_Escape);
    check(!dialogOpen(), "Fill basins error could not be dismissed.");

    const auto inciseDialog = [&] {
        auto* dialog = ImGui::FindWindowByName("Incise Flow");
        check(dialog != nullptr && dialog->Active, "Incise Flow parameter dialog did not open.");
        return dialog;
    };
    const auto editInciseParameter = [&](int row, const char* label, const char* text) {
        auto* dialog = inciseDialog();
        click(dialog->DC.CursorStartPos.x + 30.0F,
              dialog->DC.CursorStartPos.y + row * rowHeight + ImGui::GetFrameHeight() * 0.5F);
        check(ImGui::GetCurrentContext()->ActiveId == dialog->GetID(label),
              "Incise Flow parameter is not an editable numeric input.");
        shortcut(ImGuiKey_A);
        ImGui::GetIO().AddInputCharactersUTF8(text);
        frame();
        key(ImGuiKey_Enter);
    };
    const auto inciseDialogButton = [&](bool apply) {
        frame();
        frame();
        auto* dialog = inciseDialog();
        const float applyWidth = ImGui::CalcTextSize("Apply").x +
                                 ImGui::GetStyle().FramePadding.x * 2.0F;
        const float x = apply ? applyWidth * 0.5F :
            applyWidth + ImGui::GetStyle().ItemSpacing.x +
                ImGui::CalcTextSize("Cancel").x * 0.5F + ImGui::GetStyle().FramePadding.x;
        click(dialog->DC.CursorStartPos.x + x,
              dialog->DC.CursorPosPrevLine.y + ImGui::GetFrameHeight() * 0.5F);
    };
    std::vector<float> incisionTerrain(basinTerrain.size(), -20.0F);
    for (std::size_t i = 0; i < incisionTerrain.size(); ++i) {
        if (i % 7 != 0) incisionTerrain[i] = 100.0F + static_cast<float>((i * 193) % 4000);
    }
    grid.SetElevations(incisionTerrain);
    renderer.UploadGrid(*grid.GetSnapshot());
    const auto beforeIncisionDialog = grid.GetSnapshot();
    selectErosionItem(1, "Incise flow...");
    editInciseParameter(0, "Incision rate (m/pass)", "20");
    inciseDialogButton(false);
    check(!dialogOpen() && grid.GetSnapshot() == beforeIncisionDialog,
          "Cancelling Incise Flow changed terrain or left the dialog open.");
    selectErosionItem(1, "Incise flow...");
    editInciseParameter(1, "Reference area (runoff)", "0");
    inciseDialogButton(true);
    check(dialogOpen() && grid.GetSnapshot() == beforeIncisionDialog,
          "Invalid Incise Flow parameters changed terrain or closed the dialog.");
    key(ImGuiKey_Escape);
    check(!dialogOpen(), "Escape did not cancel the incision dialog.");

    grid.SetPlanetRadius(3000.0);
    const InciseFlowSettings incisionSettings{8.0, 4.0, 0.6, 1.2, 2.0};
    InciseFlowFilter incisionFilter;
    incisionFilter.SetSettings(incisionSettings);
    std::vector<float> incisionWeights(incisionTerrain.size(), 0.0F);
    for (std::size_t i = 0; i < incisionWeights.size(); ++i) {
        incisionWeights[i] = i % 5 == 0 ? 0.0F : i % 3 == 0 ? 0.5F : 1.0F;
    }
    for (const bool selected : {false, true}) {
        grid.SetSelectionWeights(incisionWeights, selected);
        grid.SetElevations(incisionTerrain);
        renderer.UploadGrid(*grid.GetSnapshot());
        const auto before = grid.GetSnapshot();
        const auto expected = incisionFilter.Apply(*before, incisionTerrain);
        selectErosionItem(1, "Incise flow...");
        check(grid.GetSnapshot() == before, "Opening Incise Flow ran the filter before Apply.");
        if (!selected) {
            editInciseParameter(0, "Incision rate (m/pass)", "8");
            editInciseParameter(1, "Reference area (runoff)", "4");
            editInciseParameter(2, "Flow exponent (m)", "0.6");
            editInciseParameter(3, "Slope exponent (n)", "1.2");
            editInciseParameter(4, "Precipitation (per vertex)", "2");
        }
        inciseDialogButton(true);
        check(!dialogOpen(), "Valid Incise Flow did not close the dialog.");
        const auto checkIncision = [&](const std::vector<float>& values) {
            const auto snapshot = grid.GetSnapshot();
            for (std::size_t i = 0; i < values.size(); ++i) {
                check(snapshot->GetVertices()[i].elevation == values[i],
                      "Incise Flow dialog, undo or redo produced incorrect elevations.");
                check(snapshot->GetVertices()[i].selectionWeight == before->GetVertices()[i].selectionWeight,
                      "Incise Flow changed selection weights.");
            }
            check(snapshot->HasSelection() == selected, "Incise Flow changed selection state.");
        };
        checkIncision(expected);
        shortcut(ImGuiKey_Z);
        checkIncision(incisionTerrain);
        shortcut(ImGuiKey_Y);
        checkIncision(expected);
        renderer.Draw(256, 256);
        check(glGetError() == GL_NO_ERROR, "Rendering incised flow produced an OpenGL error.");
    }

        const auto precipitonDialog = [&] {
          auto* dialog = ImGui::FindWindowByName("Precipiton Diffusion");
          check(dialog != nullptr && dialog->Active,
              "Precipiton diffusion parameter dialog did not open.");
          return dialog;
        };
        const auto editPrecipitonCoefficient = [&](const char* text) {
          auto* dialog = precipitonDialog();
          click(dialog->DC.CursorStartPos.x + 30.0F,
              dialog->DC.CursorStartPos.y + ImGui::GetFrameHeight() * 0.5F);
          check(ImGui::GetCurrentContext()->ActiveId ==
                dialog->GetID("Diffusion coefficient (km/pass)"),
              "Precipiton coefficient is not an editable numeric input.");
          shortcut(ImGuiKey_A);
          ImGui::GetIO().AddInputCharactersUTF8(text);
          frame();
          key(ImGuiKey_Enter);
        };
        const auto precipitonDialogButton = [&](bool apply) {
          frame();
          frame();
          auto* dialog = precipitonDialog();
          const float applyWidth = ImGui::CalcTextSize("Apply").x +
                           ImGui::GetStyle().FramePadding.x * 2.0F;
          const float x = apply ? applyWidth * 0.5F :
            applyWidth + ImGui::GetStyle().ItemSpacing.x +
                ImGui::CalcTextSize("Cancel").x * 0.5F + ImGui::GetStyle().FramePadding.x;
          click(dialog->DC.CursorStartPos.x + x,
              dialog->DC.CursorPosPrevLine.y + ImGui::GetFrameHeight() * 0.5F);
        };
        grid.SetSelectionWeights(incisionWeights, false);
        grid.SetElevations(incisionTerrain);
        renderer.UploadGrid(*grid.GetSnapshot());
        const auto beforePrecipitonDialog = grid.GetSnapshot();
        selectErosionItem(2, "Precipiton diffusion...");
        editPrecipitonCoefficient("8");
        precipitonDialogButton(false);
        check(!dialogOpen() && grid.GetSnapshot() == beforePrecipitonDialog,
            "Cancelling Precipiton diffusion changed terrain or left the dialog open.");
        selectErosionItem(2, "Precipiton diffusion...");
        editPrecipitonCoefficient("-1");
        precipitonDialogButton(true);
        check(dialogOpen() && grid.GetSnapshot() == beforePrecipitonDialog,
            "Invalid Precipiton diffusion parameters changed terrain or closed the dialog.");
        key(ImGuiKey_Escape);
        check(!dialogOpen(), "Escape did not cancel the Precipiton diffusion dialog.");

        grid.SetPlanetRadius(3000.0);
        PrecipitonFilter precipitonFilter;
        precipitonFilter.SetSettings({0.75});
        for (const bool selected : {false, true}) {
          grid.SetSelectionWeights(incisionWeights, selected);
          grid.SetElevations(incisionTerrain);
          renderer.UploadGrid(*grid.GetSnapshot());
          const auto before = grid.GetSnapshot();
          const auto expected = precipitonFilter.Apply(*before, incisionTerrain);
          selectErosionItem(2, "Precipiton diffusion...");
          check(grid.GetSnapshot() == before,
              "Opening Precipiton diffusion ran the filter before Apply.");
          editPrecipitonCoefficient("0.75");
          precipitonDialogButton(true);
          check(!dialogOpen(), "Valid Precipiton diffusion did not close the dialog.");
          const auto checkPrecipiton = [&](const std::vector<float>& values) {
            const auto snapshot = grid.GetSnapshot();
            for (std::size_t i = 0; i < values.size(); ++i) {
                check(snapshot->GetVertices()[i].elevation == values[i],
                    "Precipiton diffusion dialog, undo or redo produced incorrect elevations.");
                check(snapshot->GetVertices()[i].selectionWeight ==
                      before->GetVertices()[i].selectionWeight,
                    "Precipiton diffusion changed selection weights.");
            }
            check(snapshot->HasSelection() == selected,
                "Precipiton diffusion changed selection state.");
          };
          checkPrecipiton(expected);
          shortcut(ImGuiKey_Z);
          checkPrecipiton(incisionTerrain);
          shortcut(ImGuiKey_Y);
          checkPrecipiton(expected);
          renderer.Draw(256, 256);
          check(glGetError() == GL_NO_ERROR,
              "Rendering precipiton diffusion produced an OpenGL error.");
        }
    grid.SetPlanetRadius(0.001);
    const auto beforeOverflow = grid.GetSnapshot();
    selectErosionItem(1, "Incise flow...");
    editInciseParameter(0, "Incision rate (m/pass)", "1e308");
    inciseDialogButton(true);
    check(dialogOpen() && grid.GetSnapshot() == beforeOverflow,
          "Failed incision did not keep its dialog open and leave terrain unchanged.");
    key(ImGuiKey_Escape);
    check(!dialogOpen(), "Could not dismiss incision after numeric overflow.");
    grid.SetPlanetRadius(6371.0);

    std::vector<float> glacialTerrain(grid.GetSnapshot()->GetVertices().size(), 2600.0F);
    glacialTerrain[0] = -1.0F;
    std::vector<std::uint8_t> glacialMask(glacialTerrain.size(), 1);
    for (std::size_t i = 3; i < glacialMask.size(); i += 5) {
        glacialMask[i] = 0;
        glacialTerrain[i] = -30000.0F;
    }
    grid.SetSelectionWeights(std::vector<float>(glacialTerrain.size(), 1.0F), false);
    grid.SetElevations(glacialTerrain);
    grid.GetElevationLayer().SetValidity(glacialMask);
    renderer.UploadGrid(*grid.GetSnapshot());
    GlacialErosionFilter glacialFilter;
    const auto glacialBefore = grid.GetSnapshot();
    const auto glacialExpected = glacialFilter.Apply(*glacialBefore, glacialTerrain, glacialMask);
    check(glacialExpected != glacialTerrain,
          "Glacial preview fixture did not produce an erosion result.");
    const auto glacialHistoryBefore = ui.GetUndoStack().Size();
    const auto clickGlacialButton = [&](const char* label) {
        frame();
        auto* dialog = ImGui::FindWindowByName("Glacial Erosion");
        check(dialog && dialog->Active, "Glacial Erosion dialog is not active.");
        const auto id = dialog->GetID(label);
        const float y = dialog->DC.CursorPosPrevLine.y + ImGui::GetFrameHeight() * 0.5F;
        for (float x = dialog->InnerRect.Min.x; x < dialog->InnerRect.Max.x; x += 3.0F) {
            ImGui::GetIO().AddMousePosEvent(x, y);
            frame();
            if (ImGui::GetCurrentContext()->HoveredId == id) {
                click(x, y);
                return;
            }
        }
        throw std::runtime_error(std::string("Glacial dialog button was not interactive: ") + label);
    };
    selectErosionItem(4, "Glacial erosion...");
    check(grid.GetSnapshot() == glacialBefore,
          "Opening Glacial erosion changed terrain before Preview.");
    clickGlacialButton("Preview");
    check(grid.GetSnapshot()->GetVertices().size() == glacialExpected.size() &&
          ui.GetUndoStack().Size() == glacialHistoryBefore,
          "Glacial Preview changed history or returned an invalid mesh.");
    for (std::size_t i = 0; i < glacialExpected.size(); ++i) {
        check(grid.GetSnapshot()->GetVertices()[i].elevation == glacialExpected[i],
              "Glacial Preview did not display the CPU filter result.");
    }
    replaceDialogText("Glacial Erosion", "Equator ELA (m)", "2000");
    for (std::size_t i = 0; i < glacialTerrain.size(); ++i) {
        check(grid.GetSnapshot()->GetVertices()[i].elevation == glacialTerrain[i],
              "Changing Glacial parameters did not remove the stale preview.");
    }
    clickGlacialButton("Cancel");
    check(!dialogOpen() && ui.GetUndoStack().Size() == glacialHistoryBefore,
          "Cancelling Glacial preview left the dialog open or changed history.");
    for (std::size_t i = 0; i < glacialTerrain.size(); ++i) {
        check(grid.GetSnapshot()->GetVertices()[i].elevation == glacialTerrain[i],
              "Cancelling Glacial preview did not restore the original terrain.");
    }

    selectErosionItem(4, "Glacial erosion...");
    clickGlacialButton("Preview");
    clickGlacialButton("Apply");
    check(!dialogOpen() && ui.GetUndoStack().Size() == glacialHistoryBefore + 1,
          "Applying Glacial preview did not create one undoable edit.");
    for (std::size_t i = 0; i < glacialExpected.size(); ++i) {
        check(grid.GetSnapshot()->GetVertices()[i].elevation == glacialExpected[i],
              "Applying Glacial preview changed its displayed result.");
    }
    shortcut(ImGuiKey_Z);
    for (std::size_t i = 0; i < glacialTerrain.size(); ++i) {
        check(grid.GetSnapshot()->GetVertices()[i].elevation == glacialTerrain[i],
              "Undo did not restore the terrain before Glacial preview.");
    }
    shortcut(ImGuiKey_Y);
    for (std::size_t i = 0; i < glacialExpected.size(); ++i) {
        check(grid.GetSnapshot()->GetVertices()[i].elevation == glacialExpected[i],
              "Redo did not restore the exact Glacial preview result.");
    }
    grid.GetElevationLayer().SetValidity(std::vector<std::uint8_t>(glacialMask.size(), 1));

        std::vector<float> meshSelection(grid.GetSnapshot()->GetVertices().size(), 1.0F);
        std::vector<float> uniformTerrain(meshSelection.size(), 250.0F);
        std::vector<std::uint8_t> meshValidity(meshSelection.size(), 1);
        for (std::size_t i = 0; i < meshValidity.size(); ++i) {
            if (grid.GetSnapshot()->GetVertices()[i].position.x < 0.0F) {
                meshValidity[i] = 0;
                uniformTerrain[i] = -3000.0F;
            }
        }
        grid.SetSelectionWeights(meshSelection, true);
        grid.SetElevations(uniformTerrain);
        grid.GetElevationLayer().SetValidity(meshValidity);
        renderer.UploadGrid(*grid.GetSnapshot());
        const auto layersBeforeRefinement = grid.GetLayerStates();
        const auto checkLayerData = [&](const auto& states) {
            const auto actual = grid.GetLayerStates();
            check(actual.size() == states.size(), "Adaptive mesh history changed the layer count.");
            for (std::size_t i = 0; i < actual.size(); ++i) {
                check(actual[i].name == states[i].name && actual[i].values == states[i].values &&
                      actual[i].validity == states[i].validity,
                      "Adaptive mesh history did not restore all layers exactly.");
            }
        };
        const auto beforeRefinement = grid.GetSnapshot()->GetVertices().size();
        selectMenuItem(5, 0, "Refine Selection");
        const auto afterRefinement = grid.GetSnapshot()->GetVertices().size();
        check(afterRefinement > beforeRefinement * 2,
            "Mesh menu did not refine the selected region.");
        const auto refinedValuesSpan = grid.GetElevationLayer().GetValues();
        const std::vector<float> refinedValues(refinedValuesSpan.begin(), refinedValuesSpan.end());
        const auto refinedMaskSpan = grid.GetElevationLayer().GetValidity();
        const std::vector<std::uint8_t> refinedMask(refinedMaskSpan.begin(), refinedMaskSpan.end());
        const auto layersAfterRefinement = grid.GetLayerStates();
        check(std::count(refinedMask.begin(), refinedMask.end(), 0) > 0,
              "Refinement lost no-data coverage.");
        for (std::size_t i = 0; i < refinedValues.size(); ++i) {
            if (refinedMask[i]) {
                check(std::abs(refinedValues[i] - 250.0F) < 0.01F,
                      "Refinement interpolated a no-data placeholder.");
            }
        }
        shortcut(ImGuiKey_Z);
        check(grid.GetSnapshot()->GetVertices().size() == beforeRefinement,
            "Undo did not restore the mesh before refinement.");
        check(std::equal(meshValidity.begin(), meshValidity.end(),
                         grid.GetElevationLayer().GetValidity().begin()) &&
              std::equal(uniformTerrain.begin(), uniformTerrain.end(),
                         grid.GetElevationLayer().GetValues().begin()),
              "Undo did not restore pre-refinement layer values and validity.");
        checkLayerData(layersBeforeRefinement);
        shortcut(ImGuiKey_Y);
            check(grid.GetSnapshot()->GetVertices().size() == afterRefinement,
            "Redo did not restore the refined mesh.");
        check(std::equal(refinedMask.begin(), refinedMask.end(),
                         grid.GetElevationLayer().GetValidity().begin()) &&
              std::equal(refinedValues.begin(), refinedValues.end(),
                         grid.GetElevationLayer().GetValues().begin()),
              "Redo did not restore refined layer values and validity.");
        checkLayerData(layersAfterRefinement);
        selectMenuItem(5, 1, "Coarsen Flat Selection");
                check(grid.GetSnapshot()->GetVertices().size() == beforeRefinement,
                    "Coarsening after refinement did not restore the prior sampling density.");
        shortcut(ImGuiKey_Z);
            check(grid.GetSnapshot()->GetVertices().size() == afterRefinement,
            "Undo did not restore the mesh before coarsening.");
        check(std::equal(refinedMask.begin(), refinedMask.end(),
                         grid.GetElevationLayer().GetValidity().begin()) &&
              std::equal(refinedValues.begin(), refinedValues.end(),
                         grid.GetElevationLayer().GetValues().begin()),
              "Undo did not restore values and validity before coarsening.");
        checkLayerData(layersAfterRefinement);
        grid.GetElevationLayer().SetValidity(std::vector<std::uint8_t>(afterRefinement, 1));

    const auto selectExport = [&](bool image = false) {
        selectMenuItem(0, 3, "Export");
        frame();
        const auto& popups = ImGui::GetCurrentContext()->OpenPopupStack;
        check(popups.Size >= 2 && popups.back().Window != nullptr,
              "File Export did not open a submenu.");
        auto* menu = popups.back().Window;
        const auto* label = image ? "Export Image..." : "Export data...";
        const float x = menu->DC.CursorStartPos.x + 20;
        const float y = menu->DC.CursorStartPos.y +
            (image ? ImGui::GetTextLineHeightWithSpacing() : 0) +
            ImGui::GetTextLineHeight() * 0.5F;
        ImGui::GetIO().AddMousePosEvent(x, y);
        frame();
        check(ImGui::GetCurrentContext()->HoveredId == menu->GetID(label),
              "Export submenu is missing the requested export action.");
        click(x, y);
        frame();
    };
    const auto beforePlanet = grid.GetSnapshot();
    selectMenuItem(0, 4, "Planet...");
    planetTab("Geometry");
    replaceDialogText("Planet", "Planet radius (km)", "0");
    clickDialogItem("Planet", "Apply");
    check(dialogOpen() && grid.GetSnapshot() == beforePlanet,
          "Invalid planet radius was accepted or changed terrain.");
    replaceDialogText("Planet", "Planet radius (km)", "3000");
    planetTab("Metadata");
    replaceDialogText("Planet", "Description", "Project description");
    replaceDialogText("Planet", "Author", "Project author");
    clickDialogItem("Planet", "Apply");
    check(grid.GetMetadata().author == "Project author" &&
          grid.GetMetadata().description == "Project description" &&
          grid.GetMetadata().savedAt.empty(),
          "Metadata dialog did not apply author/description or changed the save date.");
    check(grid.GetSnapshot()->GetOptions().planetRadius == 3000.0 &&
          grid.GetSnapshot()->GetTriangleIndices() == beforePlanet->GetTriangleIndices(),
          "Planet geometry did not apply radius without regenerating the grid.");
    for (std::size_t i = 0; i < beforePlanet->GetVertices().size(); ++i) {
        const auto& before = beforePlanet->GetVertices()[i];
        const auto& after = grid.GetSnapshot()->GetVertices()[i];
        check(before.position == after.position && before.elevation == after.elevation &&
              before.selectionWeight == after.selectionWeight,
              "Changing planet radius modified terrain or selection.");
    }
    shortcut(ImGuiKey_Z);
    check(grid.GetSnapshot()->GetOptions().planetRadius == 3000.0,
          "Undoing a mesh edit reverted the planet radius.");
    shortcut(ImGuiKey_Y);
    check(grid.GetSnapshot()->GetOptions().planetRadius == 3000.0,
          "Redoing a mesh edit reverted the planet radius.");
    grid.GetElevationLayer().SetValidity(
        std::vector<std::uint8_t>(grid.GetSnapshot()->GetVertices().size(), 1));
    selectMenuItem(0, 4, "Planet...");
    planetTab("Metadata");
    replaceDialogText("Planet", "Author", "Cancelled author");
    planetTab("Geometry");
    replaceDialogText("Planet", "Planet radius (km)", "2000");
    key(ImGuiKey_Escape);
    check(grid.GetMetadata().author == "Project author" &&
          grid.GetSnapshot()->GetOptions().planetRadius == 3000.0,
          "Cancelling metadata edits changed the project.");
    shortcut(ImGuiKey_S);
    check(ImGui::FindWindowByName("Project File")->Active,
          "Saving an untitled project did not request a filename.");
    replaceDialogText("Project File", "File name", "ui.oswald");
    clickDialogItem("Project File", "Save");
    check(!dialogOpen() && std::filesystem::exists(temporary.path / "ui.oswald"),
          "Save dialog failed to write the selected project.");
    const auto savedSnapshot = grid.GetSnapshot();
    auto saved = ProjectFile::Load(temporary.path / "ui.oswald");
    check(saved->GetMetadata().author == "Project author" &&
          saved->GetSnapshot()->GetOptions().planetRadius == 3000.0 &&
          !saved->GetMetadata().savedAt.empty(),
          "UI save failed to persist metadata and the save date.");
    grid.GetMetadata().author = "Updated author";
    shortcut(ImGuiKey_S);
    check(!dialogOpen() &&
          ProjectFile::Load(temporary.path / "ui.oswald")->GetMetadata().author == "Updated author",
          "Save did not reuse the existing project filename.");
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
    shortcut(ImGuiKey_S);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
    frame();
    clickDialogItem("Project File", "Save");
    check(ImGui::FindWindowByName("Overwrite File?") &&
          ImGui::FindWindowByName("Overwrite File?")->Active,
          "Save As did not ask before replacing an existing file.");
    key(ImGuiKey_Escape);
    check(ImGui::FindWindowByName("Project File")->Active,
          "Cancelling overwrite unexpectedly closed Save As.");
    replaceDialogText("Project File", "File name", "copy.oswald");
    clickDialogItem("Project File", "Save");
    check(std::filesystem::exists(temporary.path / "copy.oswald"), "Save As did not write a copy.");
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
    shortcut(ImGuiKey_S);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
    frame();
    clickDialogItem("Project File", "Save");
    clickDialogItem("Overwrite File?", "Replace");
    check(!dialogOpen() && ProjectFile::Load(temporary.path / "copy.oswald")->GetMetadata().author ==
          "Updated author", "Confirmed overwrite did not save and close both dialogs.");
    shortcut(ImGuiKey_O);
    replaceDialogText("Project File", "File name", "images/broken.png");
    clickDialogItem("Project File", "Open");
    check(dialogOpen() && grid.GetSnapshot() == savedSnapshot,
          "Opening an invalid project closed the dialog or changed the model.");
    replaceDialogText("Project File", "File name", "ui.oswald");
    clickDialogItem("Project File", "Open");
    check(!dialogOpen() && grid.GetMetadata().author == "Updated author" &&
          grid.GetSnapshot()->GetVertices().size() == savedSnapshot->GetVertices().size(),
          "Project Open did not restore the saved model and metadata.");
    const auto openedSnapshot = grid.GetSnapshot();
    shortcut(ImGuiKey_Z);
    check(grid.GetSnapshot() == openedSnapshot, "Project Open retained the previous undo history.");
    selectExport();
    replaceDialogText("Project File", "File name", "ui.png");
    replaceDialogText("Project File", "Width (pixels)", "64");
    clickDialogItem("Project File", "Export");
    check(!dialogOpen() && std::filesystem::exists(temporary.path / "ui.png") &&
          ElevationRaster::Load(temporary.path / "ui.png").GetWidth() == 2048,
          "Export dialog did not write a loadable image.");
    const auto tiff = temporary.path / "ui.TIFF";
    const auto tiffOutputs = ElevationRaster::ExportPaths(tiff);
    std::ofstream(tiffOutputs[1]) << "Existing world file";
    selectExport();
    replaceDialogText("Project File", "File name", "ui.TIFF");
    clickDialogItem("Project File", "Export");
    check(ImGui::FindWindowByName("Overwrite File?")->Active && !std::filesystem::exists(tiff),
          "TIFF export did not ask before replacing an existing sidecar alone.");
    key(ImGuiKey_Escape);
    check(ImGui::FindWindowByName("Project File")->Active && !std::filesystem::exists(tiff),
          "Cancelling TIFF overwrite wrote output or closed the export dialog.");
    clickDialogItem("Project File", "Export");
    clickDialogItem("Overwrite File?", "Replace");
    check(!dialogOpen() && ElevationRaster::Load(tiff).GetWidth() == 2048 &&
          std::filesystem::exists(tiffOutputs[1]) && std::filesystem::exists(tiffOutputs[2]),
          "Confirmed TIFF export did not write the image and both georeferencing sidecars.");
    selectExport();
    replaceDialogText("Project File", "File name", "no-extension");
    clickDialogItem("Project File", "Export");
    check(!dialogOpen() && std::filesystem::exists(temporary.path / "no-extension.tif") &&
          std::filesystem::exists(temporary.path / "no-extension.tif.aux.xml"),
          "TIFF filename editing did not retain the selected export format.");
    check(grid.GetSnapshot() == openedSnapshot, "TIFF export changed the project.");
    grid.SetElevations(std::vector<float>(grid.GetSnapshot()->GetVertices().size(), -1234.75F));
    const auto precisionSnapshot = grid.GetSnapshot();
    renderer.UploadGrid(*grid.GetSnapshot());
    for (int type = 0; type < 3; ++type) {
        selectExport();
        clickDialogItem("Project File", "TIFF samples");
        frame();
        ImGuiWindow* sampleCombo = nullptr;
        for (auto* window : ImGui::GetCurrentContext()->Windows) {
            if (window->Active && std::string_view(window->Name).starts_with("##Combo_")) {
                sampleCombo = window;
                break;
            }
        }
        check(sampleCombo != nullptr, "TIFF sample selection did not open a combo.");
        click(sampleCombo->DC.CursorStartPos.x + 10,
              sampleCombo->DC.CursorStartPos.y + type * ImGui::GetTextLineHeightWithSpacing() +
              ImGui::GetTextLineHeight() * 0.5F);
        const auto name = std::string("sample-type-") + std::to_string(type) + ".tif";
        replaceDialogText("Project File", "File name", name.c_str());
        clickDialogItem("Project File", "Export");
        check(!dialogOpen(), "Choosing TIFF sample precision did not allow export.");
        const auto values = ElevationRaster::Load(temporary.path / name)
                                .SampleElevations(*grid.GetSnapshot());
        const float expected = type == 0 ?
            -32767.0F + std::round((-1234.75F + 32767.0F) / 65534.0F * 255) / 255 * 65534.0F :
            type == 1 ? -1235.0F : -1234.75F;
        check(std::abs(values.front() - expected) < 0.001F,
              "TIFF precision combo did not export the chosen sample representation.");
    }
    check(grid.GetSnapshot() == precisionSnapshot, "TIFF precision export changed the project.");
    grid.SetSelectionWeights(std::vector<float>(grid.GetSnapshot()->GetVertices().size(), 0.25F), true);
    const auto imageSnapshot = grid.GetSnapshot();
    renderer.UploadGrid(*imageSnapshot);
    const auto& activeLayer = grid.GetActiveLayer();
    const auto maps = std::filesystem::path(OSWALD_RESOURCE_DIR) / "assets/colormaps";
    const auto map = ColorMap::Load(maps / activeLayer.GetColorMap());
    const auto selectionMap = ColorMap::Load(maps / activeLayer.GetSelectionColorMap());
    const auto exportedImage = temporary.path / "map-image.png";
    const auto expectedImage = temporary.path / "expected-image.png";
    const auto checkExportedImage = [&](bool selection) {
        ElevationRaster::ExportImage(expectedImage, grid, map, selection ? &selectionMap : nullptr, 64, 32);
        std::ifstream actual(exportedImage, std::ios::binary);
        std::ifstream expected(expectedImage, std::ios::binary);
        check(actual && expected &&
              std::string((std::istreambuf_iterator<char>(actual)), {}) ==
              std::string((std::istreambuf_iterator<char>(expected)), {}),
              "Image export dialog did not use active colourmaps and the selection option.");
    };
    selectExport(true);
    replaceDialogText("Project File", "File name", "map-image.png");
    clickDialogItem("Project File", "Export");
    check(!dialogOpen(), "Export Image did not write and close its dialog.");
    checkExportedImage(false);
    selectExport(true);
    clickDialogItem("Project File", "Include selection highlighting");
    replaceDialogText("Project File", "File name", "map-image.png");
    clickDialogItem("Project File", "Export");
    check(ImGui::FindWindowByName("Overwrite File?")->Active,
          "Image export did not confirm replacement of an existing image.");
    clickDialogItem("Overwrite File?", "Replace");
    check(!dialogOpen(), "Confirmed image export did not close its dialogs.");
    checkExportedImage(true);
    selectExport();
    replaceDialogText("Project File", "File name", "data-after-image.tif");
    clickDialogItem("Project File", "Export");
    check(!dialogOpen() && ElevationRaster::Load(temporary.path / "data-after-image.tif")
              .SampleElevations(*imageSnapshot).front() == -1234.75F,
          "Image export changed the data export precision or output mode.");
    check(grid.GetSnapshot() == imageSnapshot, "Image export changed the project or selection.");
    selectMenuItem(0, 0, "Open");
    check(ImGui::FindWindowByName("Project File")->Active,
          "File menu Open did not open the project browser.");
    key(ImGuiKey_Escape);
    check(grid.GetSnapshot() == imageSnapshot, "Cancelling Open changed the project.");

    // Scripted brush library: load, save, overwrite, export and import.
    const auto library = temporary.path / "brushes";
    std::filesystem::create_directories(library);
    BrushScriptFile libraryFile{"ridges", "Ridged relief",
                                "ridged(x, y, z, 3, 2, 0.5, 5)"};
    libraryFile.Save(library / "ridges.toml");
    BrushScriptFile importedFile{"imported", "From elsewhere", "simplex(x, y, z)\n* 0.5",
                                 ScriptedBrushSettings::Output::Elevation};
    importedFile.Save(temporary.path / "outside.toml");
    ui.SetBrushScriptDirectory(library);
    selectMenuItem(3, 8, "Custom");
    ImGui::SetWindowPos("###BrushParameters", ImVec2(40.0F, 40.0F));
    ImGui::SetWindowSize("###BrushParameters", ImVec2(560.0F, 720.0F));
    const auto replacePanelText = [&](const char* label, const char* text, int parameterIndex = -1) {
        panelClick(label, parameterIndex);
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
        key(ImGuiKey_A);
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
        ImGui::GetIO().AddInputCharactersUTF8(text);
        frame();
        if (std::string_view(label) != "##BrushScript") {
            key(ImGuiKey_Tab);
        }
    };
    panelClick("##ScriptLibrary");
    frame();
    frame();
    {
        const auto& popups = ImGui::GetCurrentContext()->OpenPopupStack;
        check(!popups.empty() && popups.back().Window != nullptr,
              "Script library list did not open.");
        auto* list = popups.back().Window;
        click(list->DC.CursorStartPos.x + 10.0F,
              list->DC.CursorStartPos.y + ImGui::GetTextLineHeight() * 0.5F);
    }
    // Choosing an item from the dropdown immediately loads it; saving a copy checks the script.
    replacePanelText("Name", "ridges copy");
    panelClick("Save to library");
    const auto copy = BrushScriptFile::Load(library / "ridges_copy.toml");
    check(copy.name == "ridges copy" && copy.description == "Ridged relief" &&
          copy.script == "ridged(x, y, z, 3, 2, 0.5, 5)" &&
          copy.output == ScriptedBrushSettings::Output::Normalized,
          "Loading from the library and saving under a new name lost the script.");
    replacePanelText("Description", "Changed");
    panelClick("Save to library");
    check(ImGui::FindWindowByName("Replace Brush Script?")->Active,
          "Saving over a library script did not ask for confirmation.");
    clickDialogItem("Replace Brush Script?", "Replace");
    check(BrushScriptFile::Load(library / "ridges_copy.toml").description == "Changed",
          "Confirmed library overwrite did not save.");

    panelClick("Export...");
    check(ImGui::FindWindowByName("Project File")->Active, "Export did not open a file browser.");
    replaceDialogText("Project File", "File name", "exported");
    clickDialogItem("Project File", "Export");
    check(!dialogOpen() && BrushScriptFile::Load(library / "exported.toml").name == "ridges copy",
          "Exporting a brush script did not write a .toml file.");

    panelClick("Import...");
    replaceDialogText("Project File", "File name", (temporary.path / "outside.toml").string().c_str());
    clickDialogItem("Project File", "Import");
    check(!dialogOpen(), "Importing a brush script did not close the browser.");
    panelClick("Save to library");
    const auto imported = BrushScriptFile::Load(library / "imported.toml");
    check(imported.description == "From elsewhere" && imported.script == "simplex(x, y, z)\n* 0.5" &&
          imported.output == ScriptedBrushSettings::Output::Elevation,
          "Imported brush script did not replace the editor contents and output mode.");

    const auto parameterized = BrushScriptFile::Parse(
        "name='parameterized'\noutput='elevation'\nscript=\"frequency + octaves + offset\"\n"
        "[[parameter]]\nname='frequency'\ntype='float'\ncontrol='slider'\n"
        "min=0.1\nmax=100\nscale='log'\ndefault=4\n"
        "[[parameter]]\nname='octaves'\ntype='integer'\ncontrol='spin'\n"
        "min=0\nmax=30\ndefault=5\n"
        "[[parameter]]\nname='mode'\ntype='choice'\nchoices=['one','two']\ndefault='one'\n"
        "[[parameter]]\nname='offset'\ntype='float'\ncontrol='text'\n"
        "min=-10\nmax=10\ndefault=0.25\n");
    const auto importScript = [&](const BrushScriptFile& file) {
        file.Save(temporary.path / "outside.toml");
        panelClick("Import...");
        replaceDialogText("Project File", "File name", (temporary.path / "outside.toml").string().c_str());
        clickDialogItem("Project File", "Import");
        check(!dialogOpen(), "Importing a parameterized script did not close the browser.");
    };
    importScript(parameterized);
    panelClick("Script output");
    frame();
    {
        const auto* list = ImGui::FindWindowByName("##Combo_00");
        check(list && list->Active, "Script output choice did not open.");
        click(list->DC.CursorStartPos.x + 10.0F,
              list->DC.CursorStartPos.y + ImGui::GetTextLineHeight() * 0.5F);
    }
    check(UIManagerTestAccess::scriptedBrush(ui).GetSettings().output ==
              ScriptedBrushSettings::Output::Normalized, "Script output did not select normalized.");
    CameraController scriptCamera;
    RouteScroll(&ui, scriptCamera, 0.0, 1.0, true, false, false, false);
    frame();
    check(UIManagerTestAccess::scriptedBrush(ui).GetSettings().output ==
              ScriptedBrushSettings::Output::Elevation, "Script output did not respond to Shift+wheel.");
    const auto sliderPoint = panelClick("###ScriptParameter", 0);
    auto* panel = ImGui::FindWindowByName("###BrushParameters");
    const float midpoint = panel->DC.CursorStartPos.x + panel->ItemWidthDefault * 0.5F;
    click(midpoint, sliderPoint.y);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
    click(midpoint, sliderPoint.y);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
    frame();
    const int parameterIndex = 0;
    const auto sliderId = ImHashStr("###ScriptParameter", 0,
        ImHashData(&parameterIndex, sizeof(parameterIndex), panel->IDStack.back()));
    const auto* sliderInput = ImGui::GetInputTextState(sliderId);
    check(sliderInput != nullptr, "Parameterized slider did not allow numeric input.");
    const auto midpointValue = std::stod(sliderInput->TextA.Data);
    check(midpointValue > 2.8 && midpointValue < 3.6,
          "Logarithmic slider midpoint was not the geometric mean of its bounds.");
    key(ImGuiKey_Escape);
    panelClick("###ScriptParameter", 1);
    panelClick("###ScriptParameter", 2);
    {
        const auto& popups = ImGui::GetCurrentContext()->OpenPopupStack;
        check(!popups.empty() && popups.back().Window != nullptr,
              "Choice parameter did not open a dropdown.");
        const auto* list = popups.back().Window;
        click(list->DC.CursorStartPos.x + 10.0F,
              list->DC.CursorStartPos.y + ImGui::GetTextLineHeightWithSpacing() +
                  ImGui::GetTextLineHeight() * 0.5F);
    }
    replacePanelText("###ScriptParameter", "8", 3);
    const char* editedScript = "mode == 'two' ? offset + octaves : frequency";
    replacePanelText("##BrushScript", editedScript);
    panelClick("Compile");
    replacePanelText("##BrushScript", "unknownParameter");
    panelClick("Compile");
    panelClick("Revert");
    panelClick("Save to library");
    auto savedParameters = BrushScriptFile::Load(library / "parameterized.toml");
    check(savedParameters.parameters == parameterized.parameters &&
          savedParameters.script == editedScript,
          "Editing/compiling/reverting the script lost definitions or changed file defaults.");

    auto replacement = BrushScriptFile::Parse(
        "name='parameterized'\nscript='replacement'\n"
        "[[parameter]]\nname='replacement'\ntype='integer'\ncontrol='slider'\n"
        "min=-2147483648\nmax=2147483647\ndefault=9\n"
        "[[parameter]]\nname='amount'\ntype='float'\ncontrol='spin'\nmin=0\nmax=1\ndefault=0.5\n");
    replacement.Save(library / "parameterized.toml");
    panelClick("Load");
    panelClick("###ScriptParameter", 0);
    panelClick("###ScriptParameter", 1);
    replacePanelText("Name", "reloaded");
    panelClick("Save to library");
    const auto reloaded = BrushScriptFile::Load(library / "reloaded.toml");
    check(reloaded.parameters == replacement.parameters && reloaded.script == replacement.script,
          "Reload did not replace custom controls using externally edited definitions.");

    auto failed = parameterized;
    failed.name = "failed";
    failed.script = "unknownParameter";
    importScript(failed);
    panelClick("Revert");
    panelClick("Save to library");
    const auto reverted = BrushScriptFile::Load(library / "failed.toml");
    check(reverted.parameters == reloaded.parameters && reverted.script == reloaded.script,
          "Reverting a failed load did not restore the active script and parameter definitions.");

    importScript(BrushScriptFile{"legacy", "", "1"});
    panelClick("Save to library");
    check(BrushScriptFile::Load(library / "legacy.toml").parameters.empty(),
          "Loading a legacy script did not remove the previous custom controls.");

    auto menuBrush = BrushScriptFile::Parse(
        "name='File brush'\napplication='elevation'\nscript='amount'\n"
        "[[parameter]]\nname='amount'\ntype='float'\ncontrol='slider'\nmin=0\nmax=100\ndefault=20");
    menuBrush.Save(library / "menu.toml");
    BrushScriptFile{"Broken expression", "", "unknownFunction(1)"}.Save(library / "bad_expression.toml");
    BrushScriptFile{"Custom", "", "999"}.Save(library / "reserved.toml");
    std::ofstream(library / "invalid.toml") << "name = ";
    selectMenuItem(3, 0, "Refresh brushes");
    selectMenuItem(3, 0, "File brush");
    check(ImGui::FindWindowByName("###BrushParameters")->Active,
          "A TOML-defined tool did not open its parameter panel.");
    panelClick("###ScriptParameter", 0);
    selectMenuItem(3, 0, "Custom");
    panelClick("Export...");
    replaceDialogText("Project File", "File name", (library / "custom_preserved.toml").string().c_str());
    clickDialogItem("Project File", "Export");
    const auto preserved = BrushScriptFile::Load(library / "custom_preserved.toml");
    check(preserved.name == "legacy" && preserved.script == "1" && preserved.parameters.empty(),
          "Refreshing the menu or using a preset replaced the Custom editor.");

    menuBrush.name = "Renamed file brush";
    menuBrush.Save(library / "menu.toml");
    selectMenuItem(3, 0, "Refresh brushes");
    selectMenuItem(3, 0, "Renamed file brush");
    const auto toolsMenuHas = [&](const char* label) {
        auto* bar = ImGui::FindWindowByName("##MainMenuBar");
        float x = bar->DC.CursorStartPos.x + ImGui::GetStyle().ItemSpacing.x * 0.5F;
        for (const auto* name : {"File", "Edit", "Select"}) {
            x += ImGui::CalcTextSize(name).x + ImGui::GetStyle().ItemSpacing.x * 2.0F;
        }
        click(x + ImGui::CalcTextSize("Brushes").x * 0.5F, bar->Pos.y + bar->Size.y * 0.5F);
        frame();
        auto* popup = ImGui::GetCurrentContext()->OpenPopupStack.back().Window;
        bool found = false;
        for (float y = popup->InnerRect.Min.y + 1; y < popup->InnerRect.Max.y; y += 2) {
            ImGui::GetIO().AddMousePosEvent(popup->DC.CursorStartPos.x + 20, y);
            frame();
            if (ImGui::GetCurrentContext()->HoveredId == popup->GetID(label)) {
                found = true;
                break;
            }
        }
        ImGui::GetIO().AddMousePosEvent(1200, 750);
        ImGui::ClosePopupsOverWindow(nullptr, false);
        frame();
        return found;
    };
    check(!toolsMenuHas("File brush") && !toolsMenuHas("Broken expression") &&
          toolsMenuHas("Brush errors"),
          "Brushes retained a removed name, exposed a broken script, or hid library errors.");

    std::vector<float> original(grid.GetSnapshot()->GetVertices().size(), 100.0F);
    std::vector<float> feather(original.size());
    for (std::size_t i = 0; i < feather.size(); ++i) {
        feather[i] = static_cast<float>(i % 5) / 4.0F;
    }
    grid.SetElevations(original);
    grid.SetSelectionWeights(feather);
    renderer.UploadGrid(*grid.GetSnapshot());
    std::vector<std::vector<float>> otherLayers;
    for (const auto& layer : grid.GetLayers()) {
        if (layer.get() != &grid.GetElevationLayer()) {
            const auto values = layer->GetValues();
            otherLayers.emplace_back(values.begin(), values.end());
        }
    }
    // The library brush must use current controls, not its file defaults.
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
    panelClick("###ScriptParameter", 0);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
    key(ImGuiKey_A);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
    ImGui::GetIO().AddInputCharactersUTF8("80");
    key(ImGuiKey_Enter);
    panelClick("Fill selection");
    const auto filled = grid.GetSnapshot();
    for (std::size_t i = 0; i < original.size(); ++i) {
        check(filled->GetVertices()[i].elevation == 100.0F - 20.0F * feather[i] &&
              filled->GetVertices()[i].selectionWeight == feather[i],
              "Library fill did not use current parameters or preserve selection feathering.");
    }
    std::size_t otherIndex = 0;
    for (const auto& layer : grid.GetLayers()) {
        if (layer.get() != &grid.GetElevationLayer()) {
            check(std::ranges::equal(layer->GetValues(), otherLayers[otherIndex++]),
                  "Selection fill modified an inactive layer.");
        }
    }
    shortcut(ImGuiKey_Z);
    for (std::size_t i = 0; i < original.size(); ++i) {
        check(grid.GetSnapshot()->GetVertices()[i].elevation == original[i],
              "Selection fill was not undone in one action.");
    }
    shortcut(ImGuiKey_Y);
    for (std::size_t i = 0; i < original.size(); ++i) {
        check(grid.GetSnapshot()->GetVertices()[i].elevation == filled->GetVertices()[i].elevation,
              "Redo did not restore the selection fill.");
    }

    selectMenuItem(3, 0, "Custom");
    auto customFill = BrushScriptFile::Parse(
        "name='Custom fill'\napplication='delta'\ncontinuous=true\nscript='rate * elapsed'");
    importScript(customFill);
    grid.SetSelectionWeights(feather, false);
    grid.SetElevations(original);
    renderer.UploadGrid(*grid.GetSnapshot());
    panelClick("Fill selection");
    for (const auto& vertex : grid.GetSnapshot()->GetVertices()) {
        check(vertex.elevation == 4196.0F,
              "Custom fill without selection did not apply one second over the whole layer.");
    }
    shortcut(ImGuiKey_Z);
    for (const auto& vertex : grid.GetSnapshot()->GetVertices()) {
        check(vertex.elevation == 100.0F, "Custom fill undo did not restore the layer.");
    }
    customFill.script = "sqrt(-1)";
    importScript(customFill);
    panelClick("Fill selection");
    for (const auto& vertex : grid.GetSnapshot()->GetVertices()) {
        check(vertex.elevation == 100.0F, "Failed Custom fill changed the layer.");
    }
    const auto optimisationSource = grid.GetSnapshot();
    std::vector<float> optimisationValues;
    std::vector<std::uint8_t> optimisationMask;
    for (const auto& vertex : optimisationSource->GetVertices()) {
        const bool valid = vertex.position.x > 0.0F;
        optimisationMask.push_back(valid ? 1 : 0);
        optimisationValues.push_back(valid ? 2000.0F + 700.0F * std::sin(12.0F * vertex.position.z)
                                           : -30000.0F);
    }
    grid.SetElevations(optimisationValues);
    grid.GetElevationLayer().SetValidity(optimisationMask);
    grid.SetSelectionWeights(std::vector<float>(optimisationValues.size(), 0.0F), false);
    renderer.UploadGrid(*grid.GetSnapshot());
    const auto beforeOptimisation = grid.GetLayerStates();
    const auto historyBeforeOptimisation = ui.GetUndoStack().UndoCount();
    selectMenuItem(5, 2, "Optimise...");
    clickDialogItem("Optimise Grid", "Optimise");
    const auto optimisationDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(25);
    while (ui.GetUndoStack().UndoCount() == historyBeforeOptimisation &&
           std::chrono::steady_clock::now() < optimisationDeadline) {
        frame();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    check(ui.GetUndoStack().UndoCount() == historyBeforeOptimisation + 1,
          "Masked optimisation did not complete as an undoable edit.");
    const auto afterOptimisation = grid.GetLayerStates();
    shortcut(ImGuiKey_Z);
    const auto undoneOptimisation = grid.GetLayerStates();
    check(undoneOptimisation.size() == beforeOptimisation.size(),
          "Optimisation undo changed the layer count.");
    for (std::size_t i = 0; i < undoneOptimisation.size(); ++i) {
        check(undoneOptimisation[i].values == beforeOptimisation[i].values &&
              undoneOptimisation[i].validity == beforeOptimisation[i].validity,
              "Optimisation undo did not restore values and validity.");
    }
    shortcut(ImGuiKey_Y);
    const auto redoneOptimisation = grid.GetLayerStates();
    check(redoneOptimisation.size() == afterOptimisation.size(),
          "Optimisation redo changed the layer count.");
    for (std::size_t i = 0; i < redoneOptimisation.size(); ++i) {
        check(redoneOptimisation[i].values == afterOptimisation[i].values &&
              redoneOptimisation[i].validity == afterOptimisation[i].validity,
              "Optimisation redo did not restore values and validity.");
    }
    const auto optimisedCount = grid.GetSnapshot()->GetVertices().size();
    grid.SetElevations(std::vector<float>(optimisedCount, 100.0F));
    grid.GetElevationLayer().SetValidity(std::vector<std::uint8_t>(optimisedCount, 1));
    verifyDensityChange();
}

void testNoDataEditing() {
    const GlfwSession glfw;
    const auto window = createTestWindow();
    const ImGuiSession imgui;
    GlobeRenderer renderer(std::filesystem::path(OSWALD_RESOURCE_DIR) / "shaders");
    SphericalGrid grid({1000, 0.0, 42});
    renderer.UploadGrid(*grid.GetSnapshot());
    UIManager ui(grid.GetSnapshot()->GetOptions(),
                 std::filesystem::path(OSWALD_RESOURCE_DIR) / "assets/colormaps");
    auto& layer = grid.AddElevationLayer("Empty", "default.map", "grayscale.map");
    const auto count = layer.GetValueCount();
    std::vector<float> placeholders(count, 500.0F);
    placeholders[2] = 0.0F;
    grid.SetElevations(placeholders);
    std::vector<float> selection(count, 0.0F);
    selection[1] = 0.25F;
    selection[2] = 1.0F;
    grid.SetSelectionWeights(selection);
    UIManagerTestAccess::syncLayers(ui, grid, renderer);
    auto& script = UIManagerTestAccess::scriptedBrush(ui);
    script.GetSettings().application = BrushApplication::Elevation;
    script.SetScript("0");
    UIManagerTestAccess::fillSelection(ui, grid, renderer);
    check(!layer.HasData(0) && layer.HasData(1) && layer.HasData(2) &&
          layer.GetValues()[0] == 500.0F && layer.GetValues()[1] == 0.0F &&
          layer.GetValues()[2] == 0.0F,
          "Zero selection fill did not create exactly the selected data points.");
    auto& history = UIManagerTestAccess::history(ui);
    check(history.Undo() && !layer.HasAnyData() && layer.GetValues()[1] == 500.0F,
          "Undo did not restore no-data placeholders after selection fill.");
    check(history.Redo() && layer.HasData(1) && layer.GetValues()[1] == 0.0F,
          "Redo did not restore zero-valued data.");
    check(history.Undo(), "Selection fill undo failed.");
    script.SetScript("sqrt(-1)");
    const auto beforeFailedFill = history.UndoCount();
    UIManagerTestAccess::fillSelection(ui, grid, renderer);
    check(!layer.HasAnyData() && history.UndoCount() == beforeFailedFill &&
          layer.GetValues()[1] == 500.0F && layer.GetValues()[2] == 0.0F,
          "A failed brush fill changed data, validity, or history.");
    script.SetScript("0");

    FillFilter filter;
    filter.SetSettings({FillOperation::Replace, 100.0F});
    UIManagerTestAccess::applyFilter(ui, filter, grid, renderer);
    check(!layer.HasData(0) && layer.HasData(1) && layer.HasData(2) &&
          layer.GetValues()[1] == 25.0F && layer.GetValues()[2] == 100.0F &&
          layer.GetValues()[0] == 500.0F,
          "Fill filter did not write selected no-data points from a zero baseline.");
    check(history.Undo() && !layer.HasAnyData() && layer.GetValues()[1] == 500.0F,
          "Undo did not restore the fill filter mask.");
    check(history.Redo() && layer.HasData(1) && layer.GetValues()[1] == 25.0F,
          "Redo did not restore the fill filter mask.");
    check(history.Undo(), "Fill filter undo failed.");
    AbsoluteMagnitudeNoiseFilter noise;
    noise.SetAmplitudeFeet(0.0F);
    const auto historySize = history.UndoCount();
    UIManagerTestAccess::applyFilter(ui, noise, grid, renderer);
    check(!layer.HasAnyData() && history.UndoCount() == historySize,
          "Zero-amplitude noise created data.");

    const auto target = grid.GetSnapshot()->FindNearest({0.0, -1.0, 0.0});
    std::fill(selection.begin(), selection.end(), 0.0F);
    selection[target] = 1.0F;
    grid.SetSelectionWeights(selection);
    UIManagerTestAccess::brush(ui).radius = 3000.0;
    UIManagerTestAccess::brush(ui).falloffPercent = 0.0;
    UIManagerTestAccess::setBrushActive(ui, true);
    UIManagerTestAccess::syncLayers(ui, grid, renderer);
    auto& io = ImGui::GetIO();
    const auto frame = [&] {
        ImGui::NewFrame();
        UIManagerTestAccess::processBrush(ui, grid, renderer);
        ImGui::Render();
    };
    io.AddMousePosEvent(io.DisplaySize.x * 0.5F, io.DisplaySize.y * 0.5F);
    frame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    frame();
    check(!layer.HasAnyData() && layer.GetValues()[target] == 500.0F,
          "Stroke preview mutated the stored layer.");
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    frame();
    check(layer.HasData(target) && layer.GetValues()[target] == 0.0F,
          "A zero-valued brush stroke did not create data.");
    grid.SetActiveLayer("Elevation");
    const auto baseBeforeUndo = grid.GetSnapshot()->GetVertices()[target].elevation;
    check(history.Undo() && !layer.HasData(target) && layer.GetValues()[target] == 500.0F,
          "Undo did not restore brush validity and placeholder.");
    check(grid.GetActiveLayer().GetName() == "Elevation" &&
          grid.GetSnapshot()->GetVertices()[target].elevation == baseBeforeUndo,
          "Undo changed the newly active layer instead of the edited layer.");
    check(history.Redo() && layer.HasData(target) && layer.GetValues()[target] == 0.0F,
          "Redo did not restore brush validity and elevation.");
    check(history.Undo(), "Brush undo before stamp failed.");
    grid.SetActiveLayer("Empty");
    const TemporaryDirectory temporary;
    UIManagerTestAccess::setBrushActive(ui, false);
    UIManagerTestAccess::setStamp(ui, StampRaster::Load(
        temporary.path / "images" / "white raster##1.PPM"));
    auto& stamp = UIManagerTestAccess::stamp(ui);
    stamp.kilometresPerPixel = 3000.0;
    stamp.rangeBetween = 0.0F;
    stamp.rangeAnd = 0.0F;
    UIManagerTestAccess::syncLayers(ui, grid, renderer);
    const auto stampFrame = [&] {
        ImGui::NewFrame();
        UIManagerTestAccess::processStamp(ui, grid, renderer);
        ImGui::Render();
    };
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    stampFrame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    stampFrame();
    check(layer.HasData(target) && layer.GetValues()[target] == 0.0F,
          "A zero-valued stamp did not create data.");
    check(history.Undo() && !layer.HasData(target) && layer.GetValues()[target] == 500.0F,
          "Undo did not restore stamp validity and placeholder.");
    check(history.Redo() && layer.HasData(target) && layer.GetValues()[target] == 0.0F,
          "Redo did not restore stamp validity and elevation.");
    grid.RenameLayer("Empty", "Renamed");
    const auto states = grid.GetLayerStates();
    grid.MergeDown();
    grid.RestoreLayerStates(states, "Renamed");
    renderer.UploadGrid(*grid.GetSnapshot());
    UIManagerTestAccess::syncLayers(ui, grid, renderer);
    check(history.Undo() && !grid.GetElevationLayer().HasData(target) &&
          grid.GetElevationLayer().GetValues()[target] == 500.0F,
          "Undo did not find the renamed layer after a layer-stack restore.");
    check(history.Redo() && grid.GetElevationLayer().HasData(target) &&
          grid.GetElevationLayer().GetValues()[target] == 0.0F,
          "Redo did not find the renamed layer after a layer-stack restore.");
}

} // namespace

int main(int argc, char** argv) {
    const bool memoryOnly = argc == 2 && std::string_view(argv[1]) == "--memory-status-bar";
    const bool densityOnly = argc == 2 && std::string_view(argv[1]) == "--planet-density";
    const bool stampOnly = argc == 2 && std::string_view(argv[1]) == "--raster-stamp";
    const bool brushScrollOnly = argc == 2 && std::string_view(argv[1]) == "--brush-scroll";
    const bool editBufferDragOnly = argc == 2 && std::string_view(argv[1]) == "--edit-buffer-drag";
    const bool affineOnly = argc == 2 && std::string_view(argv[1]) == "--affine-transforms";
    const bool noDataOnly = argc == 2 && std::string_view(argv[1]) == "--no-data-editing";
    const bool layerExportOnly = argc == 2 && std::string_view(argv[1]) == "--layer-export";
    const bool layerBordersOnly = argc == 2 && std::string_view(argv[1]) == "--layer-borders";
    const bool layerNamesOnly = argc == 2 && std::string_view(argv[1]) == "--layer-names";
    const bool layerControlsOnly = argc == 2 && std::string_view(argv[1]) == "--layer-controls";
    const char* suite = memoryOnly ? "Memory status bar" :
                        densityOnly ? "Planet density" : stampOnly ? "Raster stamp" :
                        brushScrollOnly ? "Brush scroll" :
                        editBufferDragOnly ? "Edit-buffer drag" :
                        affineOnly ? "Affine transform" :
                        noDataOnly ? "No-data editing" :
                        layerExportOnly ? "Layer export" :
                        layerBordersOnly ? "Layer borders" :
                        layerNamesOnly ? "Layer names" :
                        layerControlsOnly ? "Layer controls" : "Raster file dialog";
    try {
        if (layerControlsOnly) {
            testLayerDisplayControls();
        } else if (layerNamesOnly) {
            testLayerNames();
        } else if (layerBordersOnly) {
            testLayerCardBorders();
        } else if (noDataOnly) {
            testNoDataEditing();
        } else if (memoryOnly) {
            testMemoryStatusBar();
            testMemoryStatusBarWithDriver();
        } else {
            testDialog(densityOnly, stampOnly, brushScrollOnly, editBufferDragOnly, affineOnly,
                       layerExportOnly);
        }
        std::cout << suite << " tests passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << suite << " test failed: " << error.what() << '\n';
        return 1;
    }
}
