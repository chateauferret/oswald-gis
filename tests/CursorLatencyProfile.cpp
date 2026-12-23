#include "CameraController.hpp"
#include "ApplicationConfig.hpp"
#include "GlobeRenderer.hpp"
#include "GraphicsStartup.hpp"
#include "MemoryStatusBar.hpp"
#include "UIManager.hpp"
#include "LatencyProfile.hpp"

#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <string_view>
#include <thread>
#include <vector>

class CursorLatencyProfileAccess {
public:
    static void SetTooltipEnabled(UIManager& ui, bool enabled) {
        ui.hoverReadoutEnabled_ = enabled;
    }
    static void Configure(UIManager& ui, std::string_view scenario,
                          ComputeBackendPreference backend, bool wireframe, double radiusKm,
                          const std::string& brushName,
                          const std::vector<std::pair<std::string, std::string>>& brushParams) {
        ui.computeBackendPreference_ = backend;
        ui.viewportWireframe_ = wireframe;
        ui.brushTools_.GetSettings().radius = radiusKm;
        ui.selectionSettings_.radius = radiusKm;
        if (!brushName.empty()) {
            if (!ui.brushTools_.SelectTool(brushName)) {
                throw std::runtime_error("Brush was not loaded: " + brushName);
            }
            auto* brush = dynamic_cast<ScriptedBrushTool*>(&ui.brushTools_.GetSelectedTool());
            if (brush == nullptr) {
                throw std::runtime_error("Expected a scripted brush: " + brushName);
            }
            const auto parameters = brush->GetParameters();
            for (const auto& [name, text] : brushParams) {
                const auto found = std::find_if(parameters.begin(), parameters.end(),
                    [&](const ScriptParameter& parameter) { return parameter.name == name; });
                if (found == parameters.end()) {
                    throw std::invalid_argument("Unknown brush parameter: " + name);
                }
                ScriptParameterValue value = text;
                if (found->type != ScriptParameter::Type::Choice) {
                    std::size_t used = 0;
                    value = std::stod(text, &used);
                    if (used != text.size()) {
                        throw std::invalid_argument("Invalid brush parameter value: " + text);
                    }
                }
                brush->SetParameterValue(
                    static_cast<std::size_t>(found - parameters.begin()), value);
            }
            ui.brushTools_.SetActive(true);
        } else if (scenario == "brush-hover" || scenario == "paint") {
            if (!ui.brushTools_.SelectTool("Raise/Lower Brush")) {
                throw std::runtime_error("Raise/Lower Brush was not loaded.");
            }
            const auto* brush = dynamic_cast<const ScriptedBrushTool*>(
                &ui.brushTools_.GetSelectedTool());
            if (brush == nullptr || !brush->IsContinuous()) {
                throw std::runtime_error("Expected a continuous scripted brush.");
            }
            ui.brushTools_.GetSettings().raiseLowerRate = 128.0;
            ui.brushTools_.SetActive(true);
        } else if (scenario == "selection" || scenario == "selection-hover") {
            ui.SetSelectionMode(UIManager::SelectionMode::Radius);
        }
        if (!ui.brushLibraryErrors_.empty()) {
            throw std::runtime_error("Brush library: " + ui.brushLibraryErrors_.front());
        }
    }

    static void Check(const UIManager& ui, std::string_view scenario, bool down) {
        if (!ui.brushError_.empty()) {
            throw std::runtime_error("Brush failed: " + ui.brushError_);
        }
        if (down && scenario == "paint" && !ui.stroke_) {
            throw std::runtime_error("Paint stroke did not start or was interrupted.");
        }
        if (down && scenario == "selection" && !ui.selectionStroke_) {
            throw std::runtime_error("Selection stroke did not start or was interrupted.");
        }
    }

    static bool HasChanges(const UIManager& ui, std::string_view scenario) {
        if (scenario == "paint" && ui.stroke_) {
            return ui.stroke_->original != ui.stroke_->working;
        }
        if (scenario == "selection" && ui.selectionStroke_) {
            return std::any_of(ui.selectionStroke_->working.begin(),
                               ui.selectionStroke_->working.end(),
                               [](float weight) { return weight > 0.0F; });
        }
        return scenario == "hover" || scenario == "brush-hover" || scenario == "selection-hover";
    }

    static std::vector<float> WorkingValues(const UIManager& ui, std::string_view scenario) {
        if (scenario == "paint" && ui.stroke_) return ui.stroke_->working;
        if (scenario == "selection" && ui.selectionStroke_) return ui.selectionStroke_->working;
        throw std::runtime_error("Cannot sample an inactive profiling stroke.");
    }
};

namespace {

using Clock = std::chrono::steady_clock;

struct Options {
    std::size_t vertices = 100'000;
    std::size_t warmup = 30;
    std::size_t frames = 120;
    std::string scenario = "hover";
    ComputeBackendPreference backend = ComputeBackendPreference::Cpu;
    bool wireframe = false;
    bool visible = false;
    bool suite = false;
    bool vertexOnly = true;
    bool compareShaders = false;
    bool hoverSuite = false;
    bool hoverCostSuite = false;
    bool tooltip = true;
    bool stationary = false;
    bool mapProjection = false;
    bool pacingSuite = false;
    bool strokeSuite = false;
    bool profileSync = false;
    double radiusKm = 500.0;
    bool radiusSpecified = false;
    // Optional scripted brush for single paint runs, e.g. to measure noise brush cost.
    std::string brush;
    bool backendSpecified = false;
    std::vector<std::pair<std::string, std::string>> brushParams;
    std::size_t repetitions = 1;
    int swapInterval = 1;
    std::size_t repetition = 1;
};

std::size_t parseSize(std::string_view text) {
    std::size_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) {
        throw std::invalid_argument("Invalid numeric argument: " + std::string(text));
    }
    return value;
}

Options parseOptions(int argc, char** argv) {
    Options result;
    bool scenarioSpecified = false;
    bool backendSpecified = false;
    bool shaderSpecified = false;
    bool intervalSpecified = false;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--suite") {
            result.suite = true;
            continue;
        }
        if (arg == "--compare-globe-shaders") {
            result.compareShaders = true;
            continue;
        }
        if (arg == "--hover-suite") {
            result.hoverSuite = true;
            continue;
        }
        if (arg == "--hover-cost-suite") {
            result.hoverCostSuite = true;
            continue;
        }
        if (arg == "--pacing-suite") {
            result.pacingSuite = true;
            continue;
        }
        if (arg == "--stroke-suite") {
            result.strokeSuite = true;
            continue;
        }
        if (arg == "--profile-sync") {
            result.profileSync = true;
            continue;
        }
        if (arg == "--map-projection") {
            result.mapProjection = true;
            continue;
        }
        if (arg == "--visible") {
            result.visible = true;
            continue;
        }
        if (arg == "--wireframe") {
            result.wireframe = true;
            continue;
        }
        if (i + 1 >= argc) {
            throw std::invalid_argument("Missing value for " + std::string(arg));
        }
        const std::string_view value(argv[++i]);
        if (arg == "--vertices") result.vertices = parseSize(value);
        else if (arg == "--warmup") result.warmup = parseSize(value);
        else if (arg == "--frames") result.frames = parseSize(value);
        else if (arg == "--repetitions") result.repetitions = parseSize(value);
        else if (arg == "--globe-shader") {
            shaderSpecified = true;
            if (value == "geometry") result.vertexOnly = false;
            else if (value == "vertex-only") result.vertexOnly = true;
            else throw std::invalid_argument("Globe shader must be geometry or vertex-only.");
        }
        else if (arg == "--radius-km") {
            result.radiusKm = static_cast<double>(parseSize(value));
            result.radiusSpecified = true;
        }
        else if (arg == "--brush") result.brush = value;
        else if (arg == "--brush-param") {
            const auto equals = value.find('=');
            if (equals == std::string_view::npos || equals == 0) {
                throw std::invalid_argument("Brush parameter must be NAME=VALUE.");
            }
            result.brushParams.emplace_back(std::string(value.substr(0, equals)),
                                            std::string(value.substr(equals + 1)));
        }
        else if (arg == "--swap-interval") {
            intervalSpecified = true;
            const auto interval = parseSize(value);
            if (interval > 1) throw std::invalid_argument("Swap interval must be 0 or 1.");
            result.swapInterval = static_cast<int>(interval);
        }
        else if (arg == "--scenario") {
            result.scenario = value;
            scenarioSpecified = true;
        }
        else if (arg == "--backend") {
            backendSpecified = true;
            if (value == "cpu") result.backend = ComputeBackendPreference::Cpu;
            else if (value == "gpu") result.backend = ComputeBackendPreference::Gpu;
            else throw std::invalid_argument("Backend must be cpu or gpu.");
        } else {
            throw std::invalid_argument("Unknown argument: " + std::string(arg));
        }
    }
    result.backendSpecified = backendSpecified;
    if (result.vertices < GridOptions::minimumSupportedPointCount ||
        result.vertices > GridOptions::maximumPointCount ||
        result.warmup < 4 || result.warmup > 10'000 ||
        result.frames < 10 || result.frames > 10'000 ||
        result.repetitions == 0 || result.repetitions > 100 ||
        (result.hoverCostSuite && (result.hoverSuite || result.pacingSuite || result.strokeSuite ||
                                  result.suite || result.compareShaders || scenarioSpecified ||
                                  backendSpecified || result.wireframe || shaderSpecified ||
                                  result.radiusSpecified || !result.brush.empty())) ||
        (result.suite && (scenarioSpecified || backendSpecified || result.wireframe)) ||
        (result.hoverSuite && (result.suite || result.compareShaders || scenarioSpecified ||
                              backendSpecified || result.wireframe || shaderSpecified)) ||
        (result.mapProjection && !result.hoverSuite) ||
        (result.strokeSuite && (result.hoverSuite || result.pacingSuite || result.suite ||
                                result.compareShaders || scenarioSpecified || backendSpecified ||
                                result.wireframe || shaderSpecified)) ||
        (result.profileSync && !result.strokeSuite) ||
        (result.radiusSpecified && ((!result.strokeSuite && result.brush.empty()) ||
                                    result.radiusKm < 1.0 ||
                                    result.radiusKm > kMaximumBrushRadiusKm)) ||
        (!result.brushParams.empty() && result.brush.empty()) ||
        (!result.brush.empty() && (result.scenario != "paint" || result.suite ||
                                   result.hoverSuite || result.pacingSuite ||
                                   result.strokeSuite || result.compareShaders)) ||
        (result.pacingSuite && (result.hoverSuite || result.suite || result.compareShaders ||
                                scenarioSpecified || backendSpecified || result.wireframe ||
                                shaderSpecified || intervalSpecified || result.mapProjection)) ||
        (result.compareShaders && (result.suite || shaderSpecified || result.scenario != "hover" ||
                                   result.wireframe || result.backend != ComputeBackendPreference::Cpu)) ||
        (result.scenario != "hover" && result.scenario != "brush-hover" &&
         result.scenario != "paint" && result.scenario != "selection" &&
         result.scenario != "selection-hover")) {
        throw std::invalid_argument("Invalid profile scenario, vertices, warmup, or frame count.");
    }
    return result;
}

double milliseconds(Clock::time_point start, Clock::time_point end) {
    return std::chrono::duration<double, std::milli>(end - start).count();
}

struct Samples {
    std::vector<double> frame, events, newFrame, ui, inputToUi, globeSubmit, imguiSubmit, swap;
    std::vector<double> gpuGlobe, gpuImgui;
    std::array<std::vector<double>, static_cast<std::size_t>(LatencyStage::Count)> cpuStages;
    std::array<std::vector<double>, static_cast<std::size_t>(LatencyStage::Count)> calls;
    std::array<std::vector<double>, static_cast<std::size_t>(LatencyGpuStage::Count)> gpuStages;
    std::vector<double> frameStart, frameEnd, preSwap;
    std::array<std::vector<double>, static_cast<std::size_t>(LatencyCounter::Count)> counts;
};

struct SinkReset {
    ~SinkReset() { latencyProfileSink = nullptr; }
};

class GpuQueries final : public LatencyProfileSink {
public:
    GpuQueries() {
        glGenQueries(static_cast<GLsizei>(queries_.size()), queries_.data());
        if (std::any_of(queries_.begin(), queries_.end(), [](GLuint id) { return id == 0; })) {
            throw std::runtime_error("Could not allocate GPU timer queries.");
        }
    }
    ~GpuQueries() {
        glDeleteQueries(static_cast<GLsizei>(queries_.size()), queries_.data());
    }

    void Collect(Samples& samples) {
        for (auto& slot : slots_) {
            if (!slot.pending) continue;
            GLint globeReady = 0;
            GLint imguiReady = 0;
            const auto base = slot.index * queriesPerSlot;
            glGetQueryObjectiv(queries_[base], GL_QUERY_RESULT_AVAILABLE, &globeReady);
            glGetQueryObjectiv(queries_[base + 1], GL_QUERY_RESULT_AVAILABLE, &imguiReady);
            if (!globeReady || !imguiReady) continue;
            bool stagesReady = true;
            for (std::size_t i = 0; i < slot.stages.size(); ++i) {
                if (!slot.stages[i]) continue;
                GLint ready = 0;
                glGetQueryObjectiv(queries_[base + 2 + i * 2 + 1],
                                   GL_QUERY_RESULT_AVAILABLE, &ready);
                if (!ready) stagesReady = false;
            }
            if (!stagesReady) continue;
            GLuint64 globe = 0;
            GLuint64 imgui = 0;
            glGetQueryObjectui64v(queries_[base], GL_QUERY_RESULT, &globe);
            glGetQueryObjectui64v(queries_[base + 1], GL_QUERY_RESULT, &imgui);
            samples.gpuGlobe.push_back(static_cast<double>(globe) / 1'000'000.0);
            samples.gpuImgui.push_back(static_cast<double>(imgui) / 1'000'000.0);
            for (std::size_t i = 0; i < slot.stages.size(); ++i) {
                if (!slot.stages[i]) continue;
                GLuint64 start = 0, end = 0;
                glGetQueryObjectui64v(queries_[base + 2 + i * 2], GL_QUERY_RESULT, &start);
                glGetQueryObjectui64v(queries_[base + 2 + i * 2 + 1], GL_QUERY_RESULT, &end);
                if (end < start) throw std::runtime_error("GPU timestamps are out of order.");
                samples.gpuStages[i].push_back(static_cast<double>(end - start) / 1'000'000.0);
            }
            slot.pending = false;
        }
    }

    std::size_t Acquire() {
        for (std::size_t i = 0; i < slots_.size(); ++i) {
            if (!slots_[i].pending) {
                slots_[i].index = i;
                slots_[i].pending = true;
                slots_[i].stages.fill(false);
                return i;
            }
        }
        return slots_.size();
    }
    bool Valid(std::size_t slot) const { return slot < slots_.size(); }
    GLuint Globe(std::size_t slot) const { return queries_[slot * queriesPerSlot]; }
    GLuint Imgui(std::size_t slot) const { return queries_[slot * queriesPerSlot + 1]; }
    void SetSlot(std::size_t slot) { activeSlot_ = slot; }
    void Add(LatencyStage stage, double duration) override {
        const auto i = static_cast<std::size_t>(stage);
        frameCpu_[i] += duration;
        cpuSeen_[i] = true;
        ++frameCalls_[i];
    }
    void BeginGpu(LatencyGpuStage stage) override {
        if (!Valid(activeSlot_)) return;
        const auto i = static_cast<std::size_t>(stage);
        if (slots_[activeSlot_].stages[i]) throw std::logic_error("Duplicate GPU timing stage.");
        slots_[activeSlot_].stages[i] = true;
        glQueryCounter(queries_[activeSlot_ * queriesPerSlot + 2 + i * 2], GL_TIMESTAMP);
    }
    void EndGpu(LatencyGpuStage stage) override {
        if (!Valid(activeSlot_)) return;
        const auto i = static_cast<std::size_t>(stage);
        glQueryCounter(queries_[activeSlot_ * queriesPerSlot + 2 + i * 2 + 1], GL_TIMESTAMP);
    }
    void Synchronize(LatencyStage stage) override {
        if (!synchronize_) return;
        const auto start = Clock::now();
        glFinish();
        Add(stage, std::chrono::duration<double, std::milli>(Clock::now() - start).count());
    }
    void AddCount(LatencyCounter counter, std::size_t value) override {
        const auto i = static_cast<std::size_t>(counter);
        frameCounts_[i] += static_cast<double>(value);
        countSeen_[i] = true;
    }
    void SetSynchronize(bool enabled) { synchronize_ = enabled; }
    void FinishFrame(Samples& samples) {
        for (std::size_t i = 0; i < frameCpu_.size(); ++i) {
            if (cpuSeen_[i]) samples.cpuStages[i].push_back(frameCpu_[i]);
            if (i >= static_cast<std::size_t>(LatencyStage::HoverPick))
                samples.calls[i].push_back(static_cast<double>(frameCalls_[i]));
        }
        for (std::size_t i = 0; i < frameCounts_.size(); ++i)
            if (countSeen_[i]) samples.counts[i].push_back(frameCounts_[i]);
        frameCpu_.fill(0.0);
        cpuSeen_.fill(false);
        frameCalls_.fill(0);
        frameCounts_.fill(0.0);
        countSeen_.fill(false);
    }
    bool Pending() const {
        return std::any_of(slots_.begin(), slots_.end(),
                           [](const Slot& slot) { return slot.pending; });
    }

private:
    static constexpr std::size_t gpuStageCount = static_cast<std::size_t>(LatencyGpuStage::Count);
    static constexpr std::size_t queriesPerSlot = 2 + gpuStageCount * 2;
    struct Slot {
        std::size_t index = 0;
        bool pending = false;
        std::array<bool, gpuStageCount> stages{};
    };
    std::array<Slot, 128> slots_{};
    std::array<GLuint, 128 * queriesPerSlot> queries_{};
    std::array<double, static_cast<std::size_t>(LatencyStage::Count)> frameCpu_{};
    std::array<std::size_t, static_cast<std::size_t>(LatencyStage::Count)> frameCalls_{};
    std::array<bool, static_cast<std::size_t>(LatencyStage::Count)> cpuSeen_{};
    std::array<double, static_cast<std::size_t>(LatencyCounter::Count)> frameCounts_{};
    std::array<bool, static_cast<std::size_t>(LatencyCounter::Count)> countSeen_{};
    bool synchronize_ = false;
    std::size_t activeSlot_ = slots_.size();
};

void printMetric(std::string_view name, std::vector<double> values) {
    if (values.empty()) {
        std::cout << name << ",0,unavailable,unavailable\n";
        return;
    }
    std::sort(values.begin(), values.end());
    const auto percentile = [&](double p) {
        const auto rank = static_cast<std::size_t>(std::ceil(p * values.size()));
        return values[rank - 1];
    };
    std::cout << name << ',' << values.size() << ',' << percentile(0.5) << ','
              << percentile(0.95) << '\n';
}

void reportGlfwError(int, const char* message) {
    std::cerr << "GLFW: " << message << '\n';
}

struct GlfwSession {
    GlfwSession() {
        glfwSetErrorCallback(reportGlfwError);
        if (!glfwInit()) throw std::runtime_error("GLFW initialization failed.");
    }
    ~GlfwSession() { glfwTerminate(); }
};

struct ImGuiSession {
    explicit ImGuiSession(GLFWwindow* window) {
        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        ImGui::GetIO().IniFilename = nullptr;
        ImGui::StyleColorsDark();
        // No GLFW callbacks: real cursor enter/leave or clicks over a visible profiling
        // window must not override the injected input.
        if (!ImGui_ImplGlfw_InitForOpenGL(window, false)) {
            ImGui::DestroyContext();
            throw std::runtime_error("ImGui GLFW initialization failed.");
        }
        if (!ImGui_ImplOpenGL3_Init("#version 450 core")) {
            ImGui_ImplGlfw_Shutdown();
            ImGui::DestroyContext();
            throw std::runtime_error("ImGui OpenGL initialization failed.");
        }
    }
    ~ImGuiSession() {
        ImGui_ImplOpenGL3_Shutdown();
        ImGui_ImplGlfw_Shutdown();
        ImGui::DestroyContext();
    }
};

void run(const Options& options, SphericalGrid& grid) {
    const GlfwSession glfw;
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_VISIBLE, options.visible ? GLFW_TRUE : GLFW_FALSE);
    glfwWindowHint(GLFW_FOCUS_ON_SHOW, GLFW_FALSE);
    const std::unique_ptr<GLFWwindow, decltype(&glfwDestroyWindow)> window(
        glfwCreateWindow(1280, 800, "Oswald cursor latency profile", nullptr, nullptr),
        glfwDestroyWindow);
    if (!window) throw std::runtime_error("Cannot create profiling window.");
    glfwMakeContextCurrent(window.get());
    glfwSwapInterval(options.swapInterval);
    if (!gladLoadGL(glfwGetProcAddress) || !GLAD_GL_VERSION_4_5) {
        throw std::runtime_error("Profile requires OpenGL 4.5.");
    }
    const ImGuiSession imgui(window.get());
    const auto resources = std::filesystem::path(OSWALD_RESOURCE_DIR);
    GlobeRenderer renderer(resources / "shaders",
        options.vertexOnly ? GlobeRenderer::GlobeShader::Optimized
                           : GlobeRenderer::GlobeShader::GeometryReference);
    renderer.UploadGrid(*grid.GetSnapshot());
    renderer.SetColorMap(ColorMap::Load(resources / "assets/colormaps/default.map"));
    renderer.SetSelectionColorMap(ColorMap::Load(resources / "assets/colormaps/grayscale.map"));
    CameraController camera;
    if (options.mapProjection) camera.SetProjection(ViewProjection::Equirectangular);
    UIManager ui(grid.GetSnapshot()->GetOptions(), resources / "assets/colormaps");
    ui.SetCameraController(&camera);
    ui.SetBrushScriptDirectory(OSWALD_BRUSH_SCRIPT_DIR);
    CursorLatencyProfileAccess::Configure(ui, options.scenario, options.backend, options.wireframe,
                                          options.radiusKm, options.brush, options.brushParams);
    CursorLatencyProfileAccess::SetTooltipEnabled(ui, options.tooltip);
    MemoryStatusBar statusBar;
    Samples samples;
    GpuQueries queries;
    queries.SetSynchronize(options.profileSync);
    const SinkReset resetSink;
    const bool stroke = options.scenario == "paint" || options.scenario == "selection";
    const std::size_t total = options.warmup + options.frames;
    std::vector<float> measuredStart;
    double previousTime = glfwGetTime();
    Clock::time_point pacingOrigin{};
    for (std::size_t i = 0; i < total; ++i) {
        const bool measured = i >= options.warmup;
        if (stroke && i == options.warmup) {
            measuredStart = CursorLatencyProfileAccess::WorkingValues(ui, options.scenario);
        }
        // Acquire before the UI so GPU compute timestamps issued by strokes land in this slot.
        if (measured) queries.Collect(samples);
        const auto slot = measured ? queries.Acquire() : 128;
        const auto start = Clock::now();
        if (options.pacingSuite && i == options.warmup) pacingOrigin = start;
        const double currentTime = glfwGetTime();
        camera.Update(static_cast<float>(std::max(0.0, currentTime - previousTime)));
        previousTime = currentTime;
        glfwPollEvents();
        if (options.pacingSuite &&
            (glfwWindowShouldClose(window.get()) || glfwGetWindowAttrib(window.get(), GLFW_ICONIFIED)))
            throw std::runtime_error("Pacing profile window was closed or minimized.");
        const auto afterEvents = Clock::now();
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        const float fraction = static_cast<float>(i) / static_cast<float>(total - 1);
        const float distance = std::min(180.0F, 2.0F * static_cast<float>(total - 1));
        const auto inputTime = Clock::now();
        const float mouseX = 720.0F + (options.stationary ? 0.0F : distance * fraction);
        ImGui::GetIO().AddMousePosEvent(mouseX, 450.0F);
        if (stroke && i == 2) ImGui::GetIO().AddMouseButtonEvent(0, true);
        ImGui::NewFrame();
        const auto afterNewFrame = Clock::now();
        queries.SetSlot(slot);
        if (measured) latencyProfileSink = &queries;
        if (ui.Render(grid, renderer, camera.GetModelMatrix(), camera.GetZoom())) {
            throw std::runtime_error("Profiling UI requested exit.");
        }
        const auto afterUi = Clock::now();
        // Noise brush panels are large enough to cover the profiled cursor path.
        if (!options.brush.empty() && i == 0) {
            ImGui::SetWindowPos("###BrushParameters", ImVec2(0.0F, 0.0F));
            ImGui::SetWindowSize("###BrushParameters", ImVec2(420.0F, 700.0F));
        }
        if (i >= 3) {
            if ((options.hoverSuite || options.pacingSuite || options.hoverCostSuite) &&
                (std::abs(ImGui::GetIO().MousePos.x - std::floor(mouseX)) > 0.01F ||
                 std::abs(ImGui::GetIO().MousePos.y - 450.0F) > 0.01F ||
                 camera.GetProjection() != (options.mapProjection
                     ? ViewProjection::Equirectangular : ViewProjection::Orthographic))) {
                throw std::runtime_error("Profiling cursor or projection changed unexpectedly.");
            }
            const auto* hover = ImGui::FindWindowByName("Hover Readout");
            const bool tooltipActive = hover && hover->Active;
            if (ImGui::GetIO().WantCaptureMouse || tooltipActive != options.tooltip) {
                const auto* hovered = ImGui::GetCurrentContext()->HoveredWindow;
                throw std::runtime_error(
                    "Profile cursor at " + std::to_string(ImGui::GetIO().MousePos.x) + "," +
                    std::to_string(ImGui::GetIO().MousePos.y) +
                    " was captured or did not hover the globe; hovered window: " +
                    (hovered ? hovered->Name : "(none)"));
            }
            CursorLatencyProfileAccess::Check(ui, options.scenario, stroke);
        }
        int width = 0;
        int height = 0;
        glfwGetFramebufferSize(window.get(), &width, &height);
        if (width <= 0 || height <= 0) throw std::runtime_error("Empty framebuffer.");
        glClearColor(0.06F, 0.08F, 0.12F, 1.0F);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        if (queries.Valid(slot)) glBeginQuery(GL_TIME_ELAPSED, queries.Globe(slot));
        renderer.Draw(width, height, camera.GetModelMatrix(), camera.GetZoom());
        if (queries.Valid(slot)) glEndQuery(GL_TIME_ELAPSED);
        const auto afterGlobe = Clock::now();
        statusBar.Render(ui.GetUndoStack(), &renderer);
        latencyProfileSink = nullptr;
        queries.SetSlot(128);
        ImGui::Render();
        if (queries.Valid(slot)) glBeginQuery(GL_TIME_ELAPSED, queries.Imgui(slot));
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        if (queries.Valid(slot)) glEndQuery(GL_TIME_ELAPSED);
        const auto afterImgui = Clock::now();
        glfwSwapBuffers(window.get());
        const auto end = Clock::now();
        if (measured) {
            if (options.pacingSuite) {
                if (samples.frameStart.empty()) samples.frameStart.push_back(0.0);
                else samples.frameStart.push_back(milliseconds(
                    pacingOrigin, start));
                samples.frameEnd.push_back(milliseconds(pacingOrigin, end));
                samples.preSwap.push_back(milliseconds(start, afterImgui));
            }
            samples.frame.push_back(milliseconds(start, end));
            samples.events.push_back(milliseconds(start, afterEvents));
            samples.newFrame.push_back(milliseconds(afterEvents, afterNewFrame));
            samples.ui.push_back(milliseconds(afterNewFrame, afterUi));
            samples.inputToUi.push_back(milliseconds(inputTime, afterUi));
            samples.globeSubmit.push_back(milliseconds(afterUi, afterGlobe));
            samples.imguiSubmit.push_back(milliseconds(afterGlobe, afterImgui));
            samples.swap.push_back(milliseconds(afterImgui, end));
            queries.FinishFrame(samples);
        }
    }
    if (!CursorLatencyProfileAccess::HasChanges(ui, options.scenario)) {
        throw std::runtime_error("The measured stroke did not change terrain or selection.");
    }
    if (stroke && measuredStart == CursorLatencyProfileAccess::WorkingValues(ui, options.scenario)) {
        throw std::runtime_error("The stroke did not change terrain or selection during measurement.");
    }
    glFlush();
    const auto deadline = Clock::now() + std::chrono::seconds(10);
    while (queries.Pending() && Clock::now() < deadline) {
        queries.Collect(samples);
        if (queries.Pending()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if (queries.Pending()) throw std::runtime_error("GPU profiling queries did not complete.");
    if (samples.gpuGlobe.size() != options.frames || samples.gpuImgui.size() != options.frames) {
        throw std::runtime_error("GPU profiling did not capture every measured frame.");
    }
    std::cout << "metadata,scenario," << options.scenario << ",vertices," << options.vertices
              << ",backend," << (options.backend == ComputeBackendPreference::Cpu ? "cpu" : "gpu")
              << ",wireframe," << options.wireframe << ",visible," << options.visible
              << ",warmup," << options.warmup << ",frames," << options.frames
              << ",swap_interval," << options.swapInterval
              << ",repetition," << options.repetition << '\n';
    std::cout << "globe_shader," << (options.vertexOnly ? "vertex-only" : "geometry") << '\n';
    const bool strokeDetail = options.strokeSuite || !options.brush.empty();
    if (!options.brush.empty()) {
        std::cout << "brush_config," << options.brush;
        for (const auto& [name, value] : options.brushParams) std::cout << ',' << name << '=' << value;
        std::cout << '\n';
    }
    if (strokeDetail)
        std::cout << "stroke_config," << static_cast<long>(options.radiusKm) << ',' << options.profileSync << '\n';
    if (options.hoverSuite)
        std::cout << "hover_config," << (options.mapProjection ? "map" : "globe")
                  << ',' << (options.stationary ? "stationary" : "moving") << '\n';
    if (options.hoverCostSuite)
        std::cout << "hover_cost_config,tooltip," << options.tooltip << ",relaxation_iterations,0\n";
    int width = 0;
    int height = 0;
    glfwGetFramebufferSize(window.get(), &width, &height);
    std::cout << "framebuffer," << width << ',' << height << '\n';
    const int platform = glfwGetPlatform();
    std::cout << "glfw_platform,"
              << (platform == GLFW_PLATFORM_WAYLAND ? "wayland" :
                  platform == GLFW_PLATFORM_X11 ? "x11" : "other") << '\n';
    std::cout << "renderer," << glGetString(GL_RENDERER) << '\n';
    std::cout << "opengl," << glGetString(GL_VERSION) << '\n';
    auto* monitor = glfwGetPrimaryMonitor();
    const auto* mode = monitor ? glfwGetVideoMode(monitor) : nullptr;
    if (mode) std::cout << "primary_refresh_hz," << mode->refreshRate << '\n';
    else std::cout << "primary_refresh_hz,unavailable\n";
    std::cout << "metric,count,median_ms,p95_ms\n" << std::fixed << std::setprecision(4);
    printMetric("frame", samples.frame);
    printMetric("events_camera", samples.events);
    printMetric("imgui_new_frame", samples.newFrame);
    printMetric("ui", samples.ui);
    printMetric("injected_input_to_ui", samples.inputToUi);
    printMetric("globe_submit", samples.globeSubmit);
    printMetric("imgui_status_submit", samples.imguiSubmit);
    printMetric("swap", samples.swap);
    printMetric("gpu_globe", samples.gpuGlobe);
    printMetric("gpu_imgui", samples.gpuImgui);
    constexpr std::array cpuNames{"brush_apply", "brush_upload", "selection_apply",
        "selection_vertices", "selection_upload"};
    constexpr std::array gpuNames{"gpu_composite", "gpu_globe_draw", "gpu_wireframe"};
    for (std::size_t i = 0; i < cpuNames.size(); ++i) printMetric(cpuNames[i], samples.cpuStages[i]);
    for (std::size_t i = 0; i < gpuNames.size(); ++i) printMetric(gpuNames[i], samples.gpuStages[i]);
    if (options.hoverCostSuite) {
        constexpr std::array stages{
            std::pair{"hover_pick", LatencyStage::HoverPick},
            std::pair{"hover_nearest", LatencyStage::HoverNearest},
            std::pair{"hover_composite", LatencyStage::HoverComposite},
            std::pair{"hover_format", LatencyStage::HoverFormat},
            std::pair{"terrain_buffer_queries", LatencyStage::TerrainBufferQueries}};
        for (const auto& [name, stage] : stages) {
            const auto& values = samples.cpuStages[static_cast<std::size_t>(stage)];
            const bool expected = options.tooltip || stage == LatencyStage::TerrainBufferQueries;
            if (values.size() != (expected ? options.frames : 0)) {
                throw std::runtime_error(std::string("Unexpected sample count for ") + name);
            }
            printMetric(name, values);
        }
    }
    if (options.pacingSuite) {
        std::cout << "pacing_frame,index,start_ms,end_ms,frame_ms,pre_swap_ms,swap_ms,input_to_ui_ms,ui_ms,globe_submit_ms,imgui_submit_ms\n"
                  << std::setprecision(6);
        for (std::size_t i = 0; i < samples.frame.size(); ++i) {
            std::cout << "pacing_frame," << i << ',' << samples.frameStart[i] << ','
                      << samples.frameEnd[i] << ',' << samples.frame[i] << ','
                      << samples.preSwap[i] << ',' << samples.swap[i] << ','
                      << samples.inputToUi[i] << ',' << samples.ui[i] << ','
                      << samples.globeSubmit[i] << ',' << samples.imguiSubmit[i] << '\n';
        }
    }
    if (options.hoverSuite) {
        constexpr std::array names{"hover_pick", "brush_pick", "selection_pick",
                                   "hover_nearest", "ring_outer", "ring_inner", "hover_format"};
        const auto start = static_cast<std::size_t>(LatencyStage::HoverPick);
        std::cout << "hover_timing,count,median_ms,p95_ms\n";
        for (std::size_t i = 0; i < names.size(); ++i) {
            std::cout << "hover_timing,";
            printMetric(names[i], samples.cpuStages[start + i]);
        }
        std::cout << "hover_calls,count,median_calls,p95_calls\n";
        for (std::size_t i = 0; i < names.size(); ++i) {
            std::cout << "hover_calls,";
            printMetric(names[i], samples.calls[start + i]);
        }
    }
    if (strokeDetail) {
        constexpr std::array cpuNames{"selection_validate", "selection_buffer_upload",
            "wire_weight_build", "wire_weight_upload", "sync_prior"};
        const auto start = static_cast<std::size_t>(LatencyStage::SelectionValidate);
        std::cout << "stroke_timing,count,median_ms,p95_ms\n";
        for (std::size_t i = 0; i < cpuNames.size(); ++i) {
            std::cout << "stroke_timing,";
            printMetric(cpuNames[i], samples.cpuStages[start + i]);
        }
        constexpr std::array countNames{"brush_changed", "selection_changed"};
        std::cout << "stroke_count,count,median,p95\n";
        for (std::size_t i = 0; i < countNames.size(); ++i) {
            std::cout << "stroke_count,";
            printMetric(countNames[i], samples.counts[i]);
        }
    }
    std::cout << std::flush;
}

} // namespace

int main(int argc, char** argv) {
    try {
        InitializeApplicationResourcesDirectory(std::filesystem::path(OSWALD_RESOURCE_DIR) / "assets");
        const auto probe = PrepareGraphicsStartup(argc, argv);
        if (probe >= 0) return probe;
        const auto options = parseOptions(argc, argv);
        GridOptions gridOptions;
        gridOptions.pointCount = options.vertices;
        gridOptions.relaxationIterations = options.hoverCostSuite ? 0 : 5;
        SphericalGrid grid(gridOptions);
        grid.AddElevationLayer("Profile", "default.map", "grayscale.map");
        for (std::size_t repetition = 1; repetition <= options.repetitions; ++repetition) {
          if (options.hoverCostSuite) {
            for (const bool tooltip : (repetition % 2 == 1
                    ? std::array{true, false} : std::array{false, true})) {
                auto current = options;
                current.tooltip = tooltip;
                current.repetition = repetition;
                run(current, grid);
            }
          } else if (options.strokeSuite) {
            struct Case { std::string_view scenario; double radius; };
            const std::array cases{
                Case{"paint", 100.0}, Case{"selection", 100.0},
                Case{"paint", 250.0}, Case{"selection", 250.0},
                Case{"paint", 500.0}, Case{"selection", 500.0}};
            for (std::size_t i = 0; i < cases.size(); ++i) {
                const auto& test = cases[repetition % 2 == 1 ? i : cases.size() - 1 - i];
                if (options.radiusSpecified && test.radius != 500.0) continue;
                auto current = options;
                current.scenario = test.scenario;
                current.backend = ComputeBackendPreference::Cpu;
                current.radiusKm = options.radiusSpecified ? options.radiusKm : test.radius;
                current.repetition = repetition;
                run(current, grid);
            }
          } else if (options.pacingSuite) {
            struct Case { std::string_view scenario; int interval; };
            const std::array cases{Case{"hover", 1}, Case{"hover", 0},
                                   Case{"brush-hover", 1}, Case{"brush-hover", 0}};
            for (std::size_t i = 0; i < cases.size(); ++i) {
                const auto& test = cases[repetition % 2 == 1 ? i : cases.size() - 1 - i];
                auto current = options;
                current.scenario = test.scenario;
                current.swapInterval = test.interval;
                current.repetition = repetition;
                run(current, grid);
            }
          } else if (options.hoverSuite) {
            struct Case { std::string_view scenario; bool stationary; };
            const std::array cases{
                Case{"hover", false}, Case{"brush-hover", false},
                Case{"selection-hover", false}, Case{"hover", true},
                Case{"brush-hover", true}, Case{"selection-hover", true}};
            for (std::size_t i = 0; i < cases.size(); ++i) {
                const auto& test = cases[repetition % 2 == 1 ? i : cases.size() - 1 - i];
                auto current = options;
                current.scenario = test.scenario;
                current.stationary = test.stationary;
                current.repetition = repetition;
                run(current, grid);
            }
          } else if (options.compareShaders) {
            for (const bool vertexOnly : (repetition % 2 == 1
                    ? std::array{false, true} : std::array{true, false})) {
                auto current = options;
                current.repetition = repetition;
                current.vertexOnly = vertexOnly;
                run(current, grid);
            }
          } else if (!options.suite) {
            auto current = options;
            current.repetition = repetition;
            run(current, grid);
          } else {
            struct Case {
                std::string_view scenario;
                ComputeBackendPreference backend;
                bool wireframe;
            };
            constexpr std::array cases{
                Case{"hover", ComputeBackendPreference::Cpu, false},
                Case{"hover", ComputeBackendPreference::Cpu, true},
                Case{"brush-hover", ComputeBackendPreference::Cpu, false},
                Case{"brush-hover", ComputeBackendPreference::Cpu, true},
                Case{"paint", ComputeBackendPreference::Cpu, false},
                Case{"selection", ComputeBackendPreference::Cpu, false}};
            const auto snapshot = grid.GetSnapshot();
            const auto values = grid.GetElevationLayer().GetValues();
            const std::vector<float> originalValues(values.begin(), values.end());
            for (const auto& test : cases) {
                auto current = options;
                current.scenario = test.scenario;
                current.backend = test.backend;
                current.wireframe = test.wireframe;
                current.repetition = repetition;
                run(current, grid);
                const auto currentValues = grid.GetElevationLayer().GetValues();
                if (grid.GetSnapshot() != snapshot ||
                    !std::equal(originalValues.begin(), originalValues.end(),
                                currentValues.begin(), currentValues.end())) {
                    throw std::runtime_error("A profiling case changed the shared grid.");
                }
              }
            }
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Cursor latency profile failed: " << error.what() << '\n';
        return 1;
    }
}
