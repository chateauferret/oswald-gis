#include "GlobeRenderer.hpp"
#include "LatencyProfile.hpp"

#include <GLFW/glfw3.h>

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
#include <string_view>
#include <thread>
#include <vector>

namespace {
using Clock = std::chrono::steady_clock;

struct Options {
    std::size_t vertices = 100000;
    std::size_t warmup = 20;
    std::size_t frames = 120;
    std::size_t repetitions = 3;
};

std::size_t parseNumber(std::string_view text) {
    std::size_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size())
        throw std::invalid_argument("Invalid number: " + std::string(text));
    return value;
}

Options parseOptions(int argc, char** argv) {
    Options result;
    for (int i = 1; i < argc; ++i) {
        const std::string_view option(argv[i]);
        if (i + 1 >= argc) throw std::invalid_argument("Missing value for " + std::string(option));
        const auto value = parseNumber(argv[++i]);
        if (option == "--vertices") result.vertices = value;
        else if (option == "--warmup") result.warmup = value;
        else if (option == "--frames") result.frames = value;
        else if (option == "--repetitions") result.repetitions = value;
        else throw std::invalid_argument("Unknown option: " + std::string(option));
    }
    if (result.vertices < GridOptions::minimumSupportedPointCount ||
        result.vertices > GridOptions::maximumPointCount ||
        result.warmup < 1 || result.warmup > 10000 ||
        result.frames < 10 || result.frames > 1000 ||
        result.repetitions < 1 || result.repetitions > 100)
        throw std::invalid_argument("Profile arguments out of range.");
    return result;
}

struct GlfwSession {
    GlfwSession() {
        glfwSetErrorCallback([](int code, const char* message) {
            std::cerr << "GLFW " << code << ": " << message << '\n';
        });
        if (!glfwInit()) throw std::runtime_error("GLFW initialization failed.");
    }
    ~GlfwSession() { glfwTerminate(); }
};

struct Target {
    GLuint framebuffer = 0, color = 0, depth = 0;
    Target(int width, int height) {
        glCreateFramebuffers(1, &framebuffer);
        glCreateTextures(GL_TEXTURE_2D, 1, &color);
        glTextureStorage2D(color, 1, GL_RGBA8, width, height);
        glCreateRenderbuffers(1, &depth);
        glNamedRenderbufferStorage(depth, GL_DEPTH_COMPONENT24, width, height);
        glNamedFramebufferTexture(framebuffer, GL_COLOR_ATTACHMENT0, color, 0);
        glNamedFramebufferRenderbuffer(framebuffer, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth);
        if (glCheckNamedFramebufferStatus(framebuffer, GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
            throw std::runtime_error("Profiling framebuffer is incomplete.");
    }
    ~Target() {
        glDeleteFramebuffers(1, &framebuffer);
        glDeleteTextures(1, &color);
        glDeleteRenderbuffers(1, &depth);
    }
};

struct Case {
    int width, height;
    bool equirectangular, graticule, wireframe;
};

class Queries final : public LatencyProfileSink {
public:
    explicit Queries(std::size_t frames) : ids_(frames * perFrame), seen_(frames) {
        glGenQueries(static_cast<GLsizei>(ids_.size()), ids_.data());
        if (std::any_of(ids_.begin(), ids_.end(), [](GLuint id) { return id == 0; }))
            throw std::runtime_error("Cannot allocate GPU timer queries.");
    }
    ~Queries() override { glDeleteQueries(static_cast<GLsizei>(ids_.size()), ids_.data()); }
    void Add(LatencyStage, double) override {}
    void BeginGpu(LatencyGpuStage stage) override {
        if (stage == LatencyGpuStage::Composite)
            throw std::runtime_error("Unexpected composition in renderer-only profile.");
        const auto index = static_cast<std::size_t>(stage) - 1;
        if (seen_[frame_][index]) throw std::runtime_error("Duplicate GPU stage.");
        seen_[frame_][index] = true;
        glQueryCounter(ids_[frame_ * perFrame + 2 + 2 * index], GL_TIMESTAMP);
    }
    void EndGpu(LatencyGpuStage stage) override {
        const auto index = static_cast<std::size_t>(stage) - 1;
        glQueryCounter(ids_[frame_ * perFrame + 3 + 2 * index], GL_TIMESTAMP);
    }
    void Begin(std::size_t frame) {
        frame_ = frame;
        glQueryCounter(ids_[frame * perFrame], GL_TIMESTAMP);
    }
    void End() { glQueryCounter(ids_[frame_ * perFrame + 1], GL_TIMESTAMP); }

    void WaitForFrame(std::size_t frame) const {
        GLint ready = 0;
        const auto deadline = Clock::now() + std::chrono::seconds(30);
        while (!ready && Clock::now() < deadline) {
            glGetQueryObjectiv(ids_[frame * perFrame + 1], GL_QUERY_RESULT_AVAILABLE, &ready);
            if (glGetError() != GL_NO_ERROR)
                throw std::runtime_error("GPU query availability check failed.");
            if (!ready) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (!ready) throw std::runtime_error("Timed out waiting for GPU query progress.");
    }

    std::array<std::vector<double>, 3> Read(bool wireframe) const {
        std::array<std::vector<double>, 3> samples;
        glFlush();
        for (std::size_t frame = 0; frame < seen_.size(); ++frame) {
            if (!seen_[frame][0] || seen_[frame][1] != wireframe)
                throw std::runtime_error("Expected GPU draw stages were not recorded.");
            WaitForFrame(frame);
            for (std::size_t stage = 0; stage < 3; ++stage) {
                if (stage == 2 && !wireframe) continue;
                const auto base = frame * perFrame + stage * 2;
                GLuint64 start = 0, end = 0;
                glGetQueryObjectui64v(ids_[base], GL_QUERY_RESULT, &start);
                glGetQueryObjectui64v(ids_[base + 1], GL_QUERY_RESULT, &end);
                if (end < start) throw std::runtime_error("GPU timestamps are out of order.");
                samples[stage].push_back(static_cast<double>(end - start) / 1000000.0);
            }
        }
        return samples;
    }
private:
    static constexpr std::size_t perFrame = 6;
    std::vector<GLuint> ids_;
    std::vector<std::array<bool, 2>> seen_;
    std::size_t frame_ = 0;
};

struct SinkReset {
    ~SinkReset() { latencyProfileSink = nullptr; }
};

void clear() {
    glClearColor(0.06F, 0.08F, 0.12F, 1.0F);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

std::vector<unsigned char> image(GlobeRenderer& renderer, const Case& test, bool wireframe) {
    renderer.SetWireframeEnabled(wireframe);
    clear();
    renderer.Draw(test.width, test.height);
    std::vector<unsigned char> pixels(static_cast<std::size_t>(test.width) * test.height * 4);
    glReadPixels(0, 0, test.width, test.height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    if (glGetError() != GL_NO_ERROR) throw std::runtime_error("Framebuffer readback failed.");
    return pixels;
}

void printMetric(std::string_view name, std::vector<double> values) {
    std::cout << name << ',' << values.size() << ',';
    if (values.empty()) {
        std::cout << "unavailable,unavailable\n";
        return;
    }
    std::sort(values.begin(), values.end());
    const auto percentile = [&](double p) {
        return values[static_cast<std::size_t>(std::ceil(p * values.size())) - 1];
    };
    std::cout << std::fixed << std::setprecision(4) << percentile(0.5) << ','
              << percentile(0.95) << '\n';
}

void runCase(GlobeRenderer& renderer, const Options& options, const Case& test,
             std::size_t repetition) {
    const Target target(test.width, test.height);
    glBindFramebuffer(GL_FRAMEBUFFER, target.framebuffer);
    renderer.SetEquirectangular(test.equirectangular);
    renderer.SetGraticuleEnabled(test.graticule);
    const auto withoutWire = image(renderer, test, false);
    const auto withWire = image(renderer, test, true);
    const auto pixel = [&](std::size_t offset) {
        return !std::equal(withoutWire.begin() + offset, withoutWire.begin() + offset + 3,
                           withoutWire.begin());
    };
    bool globeVisible = false;
    for (std::size_t i = 4; i < withoutWire.size(); i += 4) {
        if (pixel(i)) { globeVisible = true; break; }
    }
    if (!globeVisible || withoutWire == withWire)
        throw std::runtime_error("Globe or wireframe produced no visible framebuffer change.");
    renderer.SetWireframeEnabled(test.wireframe);
    for (std::size_t i = 0; i < options.warmup; ++i) {
        clear();
        renderer.Draw(test.width, test.height);
    }
    Queries queries(options.frames);
    const SinkReset reset;
    std::vector<double> cpuSubmit;
    cpuSubmit.reserve(options.frames);
    for (std::size_t i = 0; i < options.frames; ++i) {
        clear();
        const auto start = Clock::now();
        queries.Begin(i);
        latencyProfileSink = &queries;
        renderer.Draw(test.width, test.height);
        latencyProfileSink = nullptr;
        queries.End();
        cpuSubmit.push_back(std::chrono::duration<double, std::milli>(Clock::now() - start).count());
        glFlush();
        if (i >= 3) queries.WaitForFrame(i - 3);
    }
    const auto gpu = queries.Read(test.wireframe);
    std::cout << "case,vertices," << options.vertices << ",width," << test.width
              << ",height," << test.height << ",projection,"
              << (test.equirectangular ? "equirectangular" : "globe")
              << ",graticule," << test.graticule << ",wireframe," << test.wireframe
              << ",repetition," << repetition << ",warmup," << options.warmup
              << ",frames," << options.frames << '\n';
    std::cout << "metric,count,median_ms,p95_ms\n";
    printMetric("cpu_submit", cpuSubmit);
    printMetric("gpu_renderer", gpu[0]);
    printMetric("gpu_globe", gpu[1]);
    printMetric("gpu_wireframe", gpu[2]);
    std::cout << std::flush;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}
} // namespace

int main(int argc, char** argv) {
    try {
        const auto options = parseOptions(argc, argv);
        const GlfwSession glfw;
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        const std::unique_ptr<GLFWwindow, decltype(&glfwDestroyWindow)> window(
            glfwCreateWindow(64, 64, "Globe render profile", nullptr, nullptr), glfwDestroyWindow);
        if (!window) throw std::runtime_error("Cannot create OpenGL context.");
        glfwMakeContextCurrent(window.get());
        if (!gladLoadGL(glfwGetProcAddress) || !GLAD_GL_VERSION_4_5)
            throw std::runtime_error("Profile requires OpenGL 4.5.");
        GridOptions gridOptions;
        gridOptions.pointCount = options.vertices;
        gridOptions.relaxationIterations = 5;
        SphericalGrid grid(gridOptions);
        const auto snapshot = grid.GetSnapshot();
        const std::filesystem::path resources(OSWALD_RESOURCE_DIR);
        GlobeRenderer renderer(resources / "shaders");
        renderer.UploadGrid(*snapshot);
        renderer.SetColorMap(ColorMap::Load(resources / "assets/colormaps/default.map"));
        std::cout << "renderer," << glGetString(GL_RENDERER) << "\nopengl,"
                  << glGetString(GL_VERSION) << "\nmesh_vertices," << snapshot->GetVertices().size()
                  << "\nmesh_triangles," << snapshot->GetTriangleIndices().size() / 3 << '\n';
        std::vector<Case> cases;
        for (const auto& [width, height] : std::array{std::pair{320, 200}, std::pair{1280, 800}})
            for (const bool projection : {false, true})
                for (const bool graticule : {false, true})
                    for (const bool wireframe : {false, true})
                        cases.push_back({width, height, projection, graticule, wireframe});
        for (std::size_t repetition = 1; repetition <= options.repetitions; ++repetition) {
            if (repetition > 1) std::reverse(cases.begin(), cases.end());
            for (const auto& test : cases) runCase(renderer, options, test, repetition);
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Globe render profile failed: " << error.what() << '\n';
        return 1;
    }
}
