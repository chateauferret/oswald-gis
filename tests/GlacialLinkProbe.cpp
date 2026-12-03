#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

struct Range {
    std::size_t open;
    std::size_t close;
};

Range bodyRange(const std::string& source, std::size_t signatureEnd) {
    const auto open = source.find('{', signatureEnd);
    if (open == std::string::npos) throw std::runtime_error("Function body not found.");
    int depth = 0;
    for (std::size_t i = open; i < source.size(); ++i) {
        if (source[i] == '{') ++depth;
        if (source[i] == '}' && --depth < 0) {
            throw std::runtime_error("Malformed shader braces.");
        }
        if (source[i] == '}' && depth == 0) return {open, i};
    }
    throw std::runtime_error("Unclosed shader function body.");
}

std::string readSource(const std::filesystem::path& path) {
    std::ifstream input(path);
    if (!input) throw std::runtime_error("Cannot open " + path.string());
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

void compileAndLink(const std::string& source, std::string_view label) {
    std::cerr << "[link-probe] " << label << ": compile start\n";
    const GLuint shader = glCreateShader(GL_COMPUTE_SHADER);
    const char* text = source.c_str();
    const GLint length = static_cast<GLint>(source.size());
    glShaderSource(shader, 1, &text, &length);
    glCompileShader(shader);
    GLint compiled = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (compiled != GL_TRUE) {
        GLint length = 0;
        glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &length);
        std::string log(static_cast<std::size_t>(length), '\0');
        glGetShaderInfoLog(shader, length, nullptr, log.data());
        glDeleteShader(shader);
        throw std::runtime_error(std::string(label) + " compile failed: " + log);
    }

    const GLuint program = glCreateProgram();
    glAttachShader(program, shader);
    glDeleteShader(shader);
    std::cerr << "[link-probe] " << label << ": link start\n";
    const auto started = std::chrono::steady_clock::now();
    glLinkProgram(program);
    const auto elapsed = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - started).count();
    GLint linked = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (linked != GL_TRUE) {
        GLint length = 0;
        glGetProgramiv(program, GL_INFO_LOG_LENGTH, &length);
        std::string log(static_cast<std::size_t>(length), '\0');
        glGetProgramInfoLog(program, length, nullptr, log.data());
        glDeleteProgram(program);
        throw std::runtime_error(std::string(label) + " link failed: " + log);
    }
    glDeleteProgram(program);
    std::cerr << "[link-probe] " << label << ": link complete in "
              << elapsed << " s\n";
}

std::string mainWithBody(const std::string& source, const Range& main,
                         std::string_view replacement) {
    std::string variant = source;
    variant.replace(main.open, main.close - main.open + 1,
                    "{" + std::string(replacement) + "}");
    return variant;
}

std::string replaceBlockBody(std::string source, std::string_view marker,
                             std::string_view replacement) {
    const auto markerPosition = source.find(marker);
    if (markerPosition == std::string::npos) {
        throw std::runtime_error("Could not find block marker: " + std::string(marker));
    }
    const auto block = bodyRange(source, markerPosition + marker.size());
    source.replace(block.open, block.close - block.open + 1,
                   "{" + std::string(replacement) + "}");
    return source;
}

std::string passOnly(const std::string& source, const Range& main,
                     std::string_view passName, std::string_view condition) {
    const auto mainBody = std::string_view(source).substr(
        main.open + 1, main.close - main.open - 1);
    const auto firstCondition = mainBody.find("if (uPass == 0)");
    if (firstCondition == std::string_view::npos) {
        throw std::runtime_error("Could not find glacial pass dispatch.");
    }
    const std::string prefix(mainBody.substr(0, firstCondition));
    const auto conditionStart = mainBody.find(condition, firstCondition);
    if (conditionStart == std::string_view::npos) {
        throw std::runtime_error("Could not find requested pass condition.");
    }
    const auto relativeOpen = mainBody.find('{', conditionStart);
    if (relativeOpen == std::string_view::npos) {
        throw std::runtime_error("Could not find requested pass body.");
    }
    int depth = 0;
    std::size_t relativeClose = std::string_view::npos;
    for (std::size_t i = relativeOpen; i < mainBody.size(); ++i) {
        if (mainBody[i] == '{') ++depth;
        else if (mainBody[i] == '}' && --depth == 0) {
            relativeClose = i;
            break;
        }
    }
    if (relativeClose == std::string_view::npos) {
        throw std::runtime_error("Unclosed requested pass body.");
    }
    const std::string body = prefix + std::string(mainBody.substr(
        relativeOpen + 1, relativeClose - relativeOpen - 1));
    return mainWithBody(source, main, body + "\n// isolated " + std::string(passName) + "\n");
}

int run() {
    glfwSetErrorCallback([](int, const char* message) {
        std::cerr << "GLFW: " << message << '\n';
    });
    if (!glfwInit()) throw std::runtime_error("glfwInit failed.");
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    std::unique_ptr<GLFWwindow, decltype(&glfwDestroyWindow)> window(
        glfwCreateWindow(16, 16, "Glacial link probe", nullptr, nullptr), glfwDestroyWindow);
    if (!window) {
        glfwTerminate();
        throw std::runtime_error("Could not create an OpenGL 4.5 window.");
    }
    glfwMakeContextCurrent(window.get());
    if (!gladLoadGL(glfwGetProcAddress)) {
        glfwTerminate();
        throw std::runtime_error("GLAD initialization failed.");
    }

    try {
        const std::string source = readSource(OSWALD_GLACIAL_SHADER);
        const auto mainSignature = source.find("void main()");
        if (mainSignature == std::string::npos) throw std::runtime_error("main() not found.");
        const Range main = bodyRange(source, mainSignature);

        compileAndLink(mainWithBody(source, main, "\n"), "stub-main");
        compileAndLink(passOnly(source, main, "pass-0", "if (uPass == 0)"), "pass-0");
        compileAndLink(passOnly(source, main, "pass-1", "else if (uPass == 1)"), "pass-1");
        const auto pass2 = passOnly(source, main, "pass-2", "else if (uPass == 2)");
        compileAndLink(replaceBlockBody(pass2, "if (depth > 0.0)", ""),
                   "pass-2-no-spread");
        compileAndLink(passOnly(source, main, "pass-3", "else if (uPass == 3)"), "pass-3");
        compileAndLink(passOnly(source, main, "pass-4", "else {"), "pass-4");
    } catch (...) {
        glfwTerminate();
        throw;
    }
    glfwTerminate();
    return 0;
}

} // namespace

int main() {
    try {
        return run();
    } catch (const std::exception& error) {
        std::cerr << "Glacial link probe failed: " << error.what() << '\n';
        return 1;
    }
}
