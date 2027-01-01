#include "GlobeRenderer.hpp"
#include "LatencyProfile.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void checkGl(const char* operation) {
    const GLenum error = glGetError();
    if (error != GL_NO_ERROR) {
        throw std::runtime_error(std::string(operation) + ": OpenGL error " + std::to_string(error));
    }
}

struct Shader {
    GLuint id;
    ~Shader() { glDeleteShader(id); }
    Shader(const Shader&) = delete;
    Shader& operator=(const Shader&) = delete;
    explicit Shader(GLenum type) : id(glCreateShader(type)) {}
};

void compileShader(const Shader& shader, const std::filesystem::path& path) {
    std::ifstream input(path);
    if (!input) {
        throw std::runtime_error("Cannot open shader: " + path.string());
    }
    const std::string source{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    if (input.bad()) {
        throw std::runtime_error("Failed to read shader: " + path.string());
    }
    const char* text = source.c_str();
    glShaderSource(shader.id, 1, &text, nullptr);
    glCompileShader(shader.id);
    GLint compiled = GL_FALSE;
    glGetShaderiv(shader.id, GL_COMPILE_STATUS, &compiled);
    if (compiled != GL_TRUE) {
        GLint length = 0;
        glGetShaderiv(shader.id, GL_INFO_LOG_LENGTH, &length);
        std::string log(static_cast<std::size_t>(std::max(length, 1)), '\0');
        glGetShaderInfoLog(shader.id, length, nullptr, log.data());
        throw std::runtime_error("Shader compilation failed: " + path.string() + "\n" + log);
    }
}

GLint uniform(GLuint program, const char* name) {
    const GLint location = glGetUniformLocation(program, name);
    if (location < 0) {
        throw std::runtime_error(std::string("Missing shader uniform: ") + name);
    }
    return location;
}

GLint optionalUniform(GLuint program, const char* name) {
    return glGetUniformLocation(program, name);
}

template <class T>
GLsizeiptr bufferSize(std::span<const T> data) {
    if (data.size() > static_cast<std::size_t>(std::numeric_limits<GLsizeiptr>::max()) / sizeof(T)) {
        throw std::invalid_argument("GPU buffer size exceeds OpenGL's addressable range.");
    }
    return static_cast<GLsizeiptr>(data.size_bytes());
}

GLuint linkProgram(const std::filesystem::path& vertexPath,
                   const std::filesystem::path& fragmentPath = {},
                   const std::filesystem::path& geometryPath = {}) {
    Shader vertex(fragmentPath.empty() ? GL_COMPUTE_SHADER : GL_VERTEX_SHADER);
    Shader fragment(GL_FRAGMENT_SHADER);
    Shader geometry(GL_GEOMETRY_SHADER);
    compileShader(vertex, vertexPath);
    if (!fragmentPath.empty()) {
        compileShader(fragment, fragmentPath);
    }
    if (!geometryPath.empty()) {
        compileShader(geometry, geometryPath);
    }
    const GLuint program = glCreateProgram();
    glAttachShader(program, vertex.id);
    if (!fragmentPath.empty()) {
        glAttachShader(program, fragment.id);
    }
    if (!geometryPath.empty()) {
        glAttachShader(program, geometry.id);
    }
    glLinkProgram(program);
    GLint linked = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (linked != GL_TRUE) {
        GLint length = 0;
        glGetProgramiv(program, GL_INFO_LOG_LENGTH, &length);
        std::string log(static_cast<std::size_t>(std::max(length, 1)), '\0');
        glGetProgramInfoLog(program, length, nullptr, log.data());
        glDeleteProgram(program);
        throw std::runtime_error("Shader linking failed:\n" + log);
    }
    glDetachShader(program, vertex.id);
    if (!fragmentPath.empty()) {
        glDetachShader(program, fragment.id);
    }
    if (!geometryPath.empty()) {
        glDetachShader(program, geometry.id);
    }
    return program;
}

bool validColor(const glm::vec3& color) {
    return std::isfinite(color.r) && std::isfinite(color.g) && std::isfinite(color.b) &&
           glm::all(glm::greaterThanEqual(color, glm::vec3(0.0F))) &&
           glm::all(glm::lessThanEqual(color, glm::vec3(1.0F)));
}

} // namespace

GlobeRenderer::Resources::~Resources() {
    for (const auto& [layer, buffer] : layerElevationBuffers) {
        (void)layer;
        glDeleteBuffers(1, &buffer);
    }
    for (const auto& [layer, buffer] : layerValidityBuffers) {
        (void)layer;
        glDeleteBuffers(1, &buffer);
    }
    for (const auto& [layer, buffers] : layerCompositeBuffers) {
        (void)layer;
        glDeleteBuffers(1, &buffers.elevation);
        glDeleteBuffers(1, &buffers.validity);
        glDeleteBuffers(1, &buffers.coverage);
    }
    for (const auto& [map, texture] : layerColorTextures) {
        (void)map;
        glDeleteTextures(1, &texture);
    }
    for (const auto& [map, texture] : layerSelectionColorTextures) {
        (void)map;
        glDeleteTextures(1, &texture);
    }
    glDeleteVertexArrays(1, &wireVao);
    glDeleteBuffers(1, &wirePositionBuffer);
    glDeleteBuffers(1, &wireWeightBuffer);
    if (wireProgram != 0) {
        glDeleteProgram(wireProgram);
    }
    glDeleteVertexArrays(1, &vao);
    glDeleteBuffers(1, &positionBuffer);
    glDeleteBuffers(1, &elevationBuffer);
    glDeleteBuffers(1, &compositeElevationBuffer);
    glDeleteBuffers(1, &compositeValidityBuffer);
    glDeleteBuffers(1, &compositeLayerBuffer);
    glDeleteBuffers(1, &normalBuffer);
    glDeleteBuffers(1, &neighborOffsetBuffer);
    glDeleteBuffers(1, &neighborBuffer);
    if (normalProgram != 0) glDeleteProgram(normalProgram);
    if (compositeProgram != 0) {
        glDeleteProgram(compositeProgram);
    }
    glDeleteBuffers(1, &selectionBuffer);
    glDeleteBuffers(1, &densityBuffer);
    glDeleteBuffers(1, &indexBuffer);
    glDeleteTextures(1, &colorTexture);
    glDeleteTextures(1, &selectionColorTexture);
    glDeleteTextures(1, &densityColorTexture);
    if (globeProgram != 0) glDeleteProgram(globeProgram);
    if (mapProgram != 0) glDeleteProgram(mapProgram);
}

GlobeRenderer::GlobeRenderer(const std::filesystem::path& shaderDirectory,
                             GlobeShader globeShader) {
    if (!GLAD_GL_VERSION_4_5) {
        throw std::runtime_error("Globe rendering requires OpenGL 4.5.");
    }
    resources_.mapProgram = linkProgram(shaderDirectory / "globe.vert",
                                        shaderDirectory / "globe.frag",
                                        shaderDirectory / "globe.geom");
    resources_.globeProgram = globeShader == GlobeShader::GeometryReference
        ? linkProgram(shaderDirectory / "globe.vert", shaderDirectory / "globe.frag",
                      shaderDirectory / "globe.geom")
        : linkProgram(shaderDirectory / "globe_vertex_only.vert", shaderDirectory / "globe.frag");
    const auto initUniforms = [](GLuint program) {
        GlobeUniforms locations{
            uniform(program, "uModelViewProjection"),
            uniform(program, "uViewDirectionObject"),
            uniform(program, "uGraticuleSpacing"),
            uniform(program, "uGraticuleMinorSpacing"),
            uniform(program, "uGraticuleMinorEnabled"),
            uniform(program, "uGraticuleMinorColor"),
            uniform(program, "uGraticuleMajorWeight"),
            uniform(program, "uGraticuleMinorWeight"),
            uniform(program, "uGraticuleMajorStyle"),
            uniform(program, "uGraticuleMinorStyle"),
            uniform(program, "uGraticuleObliquity"),
            uniform(program, "uGraticuleTropicsEnabled"),
            uniform(program, "uGraticuleTropicsColor"),
            uniform(program, "uGraticuleTropicsWeight"),
            uniform(program, "uGraticuleTropicsStyle"),
            uniform(program, "uGraticulePolarEnabled"),
            uniform(program, "uGraticulePolarColor"),
            uniform(program, "uGraticulePolarWeight"),
            uniform(program, "uGraticulePolarStyle"),
            uniform(program, "uGraticuleColor"),
            uniform(program, "uHighlightedGraticuleColor"),
            uniform(program, "uSelectionActive"),
            uniform(program, "uGraticuleEnabled"),
            uniform(program, "uEquirectangular"),
            uniform(program, "uDensityEnabled"),
            uniform(program, "uDensityOpacity"),
            uniform(program, "uColorInterpolate"),
            uniform(program, "uSelectionColorInterpolate"),
            uniform(program, "uDensityColorInterpolate"),
            uniform(program, "uNearestVertexColors"),
            optionalUniform(program, "uViewportSize"),
            uniform(program, "uLayerOpacity"),
            uniform(program, "uLayerStack"),
            uniform(program, "uHillShadingEnabled"),
            uniform(program, "uSunHorizontalObject"),
            uniform(program, "uSunElevation"),
            uniform(program, "uSunAzimuth"),
            uniform(program, "uHillShadingIntensity")};
        glProgramUniform1i(program, uniform(program, "uColorLut"), 1);
        glProgramUniform1i(program, uniform(program, "uSelectionColorLut"), 2);
        glProgramUniform1i(program, uniform(program, "uDensityColorLut"), 3);
        return locations;
    };
    globeUniforms_ = initUniforms(resources_.globeProgram);
    mapUniforms_ = initUniforms(resources_.mapProgram);

    resources_.compositeProgram = linkProgram(shaderDirectory / "elevation.comp");
    resources_.normalProgram = linkProgram(shaderDirectory / "terrain_normals.comp");
    compositeCountLocation_ = uniform(resources_.compositeProgram, "uVertexCount");
    compositeModeLocation_ = uniform(resources_.compositeProgram, "uBlendMode");
    compositeFirstLocation_ = uniform(resources_.compositeProgram, "uFirstLayer");
    compositeVisibleLocation_ = uniform(resources_.compositeProgram, "uVisible");
    glCreateVertexArrays(1, &resources_.vao);
    glCreateBuffers(1, &resources_.positionBuffer);
    glCreateBuffers(1, &resources_.elevationBuffer);
    glCreateBuffers(1, &resources_.compositeElevationBuffer);
    glCreateBuffers(1, &resources_.compositeValidityBuffer);
    glCreateBuffers(1, &resources_.compositeLayerBuffer);
    glCreateBuffers(1, &resources_.selectionBuffer);
    glCreateBuffers(1, &resources_.indexBuffer);
    glCreateTextures(GL_TEXTURE_1D, 1, &resources_.colorTexture);
    glCreateTextures(GL_TEXTURE_1D, 1, &resources_.selectionColorTexture);
    glCreateBuffers(1, &resources_.densityBuffer);
    glCreateBuffers(1, &resources_.normalBuffer);
    glCreateBuffers(1, &resources_.neighborOffsetBuffer);
    glCreateBuffers(1, &resources_.neighborBuffer);
    glCreateTextures(GL_TEXTURE_1D, 1, &resources_.densityColorTexture);
    glEnableVertexArrayAttrib(resources_.vao, 0);
    glVertexArrayAttribFormat(resources_.vao, 0, 3, GL_FLOAT, GL_FALSE,
                             0);
    glVertexArrayAttribBinding(resources_.vao, 0, 0);
    glEnableVertexArrayAttrib(resources_.vao, 1);
    glVertexArrayAttribFormat(resources_.vao, 1, 1, GL_FLOAT, GL_FALSE,
                             0);
    glVertexArrayAttribBinding(resources_.vao, 1, 1);
    glEnableVertexArrayAttrib(resources_.vao, 2);
    glVertexArrayAttribFormat(resources_.vao, 2, 1, GL_FLOAT, GL_FALSE, 0);
    glVertexArrayAttribBinding(resources_.vao, 2, 2);
    glEnableVertexArrayAttrib(resources_.vao, 3);
    glVertexArrayAttribFormat(resources_.vao, 3, 1, GL_FLOAT, GL_FALSE, 0);
    glVertexArrayAttribBinding(resources_.vao, 3, 3);
    glVertexArrayAttribFormat(resources_.vao, 4, 1, GL_FLOAT, GL_FALSE, 0);
    glVertexArrayAttribBinding(resources_.vao, 4, 4);
    glVertexArrayAttribFormat(resources_.vao, 5, 1, GL_FLOAT, GL_FALSE, 0);
    glVertexArrayAttribBinding(resources_.vao, 5, 5);
    glVertexArrayAttribFormat(resources_.vao, 6, 1, GL_FLOAT, GL_FALSE, 0);
    glVertexArrayAttribBinding(resources_.vao, 6, 6);
    glEnableVertexArrayAttrib(resources_.vao, 7);
    glVertexArrayAttribFormat(resources_.vao, 7, 3, GL_FLOAT, GL_FALSE, 0);
    glVertexArrayAttribBinding(resources_.vao, 7, 7);
    glVertexAttrib1f(4, 1.0F);
    glVertexArrayVertexBuffer(resources_.vao, 0, resources_.positionBuffer, 0, sizeof(glm::vec3));
    glVertexArrayVertexBuffer(resources_.vao, 1, resources_.elevationBuffer, 0, sizeof(float));
    glVertexArrayVertexBuffer(resources_.vao, 2, resources_.selectionBuffer, 0, sizeof(float));
    glVertexArrayVertexBuffer(resources_.vao, 3, resources_.densityBuffer, 0, sizeof(float));
    glVertexArrayVertexBuffer(resources_.vao, 4, resources_.compositeValidityBuffer, 0, sizeof(float));
    glVertexArrayVertexBuffer(resources_.vao, 5, resources_.compositeLayerBuffer, 0, sizeof(float));
    glVertexArrayVertexBuffer(resources_.vao, 6, resources_.compositeElevationBuffer, 0, sizeof(float));
    glVertexArrayVertexBuffer(resources_.vao, 7, resources_.normalBuffer, 0, sizeof(glm::vec4));
    glVertexArrayElementBuffer(resources_.vao, resources_.indexBuffer);

    resources_.wireProgram = linkProgram(shaderDirectory / "wire.vert", shaderDirectory / "wire.frag",
                                         shaderDirectory / "wire.geom");
    wireMatrixLocation_ = uniform(resources_.wireProgram, "uModelViewProjection");
    wireDepthBiasLocation_ = uniform(resources_.wireProgram, "uDepthBias");
    wireEquirectangularLocation_ = uniform(resources_.wireProgram, "uEquirectangular");
    wireSelectionActiveLocation_ = uniform(resources_.wireProgram, "uSelectionActive");
    wireUnselectedColorLocation_ = uniform(resources_.wireProgram, "uUnselectedColor");
    wireSelectedColorLocation_ = uniform(resources_.wireProgram, "uSelectedColor");
    glCreateVertexArrays(1, &resources_.wireVao);
    glCreateBuffers(1, &resources_.wirePositionBuffer);
    glCreateBuffers(1, &resources_.wireWeightBuffer);
    glEnableVertexArrayAttrib(resources_.wireVao, 0);
    glVertexArrayAttribFormat(resources_.wireVao, 0, 3, GL_FLOAT, GL_FALSE, 0);
    glVertexArrayAttribBinding(resources_.wireVao, 0, 0);
    glEnableVertexArrayAttrib(resources_.wireVao, 1);
    glVertexArrayAttribFormat(resources_.wireVao, 1, 1, GL_FLOAT, GL_FALSE, 0);
    glVertexArrayAttribBinding(resources_.wireVao, 1, 1);
    glVertexArrayVertexBuffer(resources_.wireVao, 0, resources_.wirePositionBuffer, 0, sizeof(glm::vec3));
    glVertexArrayVertexBuffer(resources_.wireVao, 1, resources_.wireWeightBuffer, 0, sizeof(float));
    checkGl("Creating globe resources");
}

void GlobeRenderer::UploadGrid(const SphericalGridSnapshot& snapshot) {
    graticuleObliquityDegrees_ = static_cast<float>(snapshot.GetOptions().obliquityDegrees);
    UploadMesh(snapshot.GetVertices(), snapshot.GetTriangleIndices(), snapshot.HasSelection());
    const auto density = snapshot.GetDensityValues();
    glNamedBufferData(resources_.densityBuffer,
                      bufferSize(std::span<const float>(density)), density.data(), GL_DYNAMIC_DRAW);
    checkGl("Uploading grid density values");
}

std::uint64_t GlobeRenderer::GetTerrainBufferBytes() const {
    const LatencyProfileScope timing(LatencyStage::TerrainBufferQueries);
    std::uint64_t total = 0;
    const auto addBuffer = [&](GLuint buffer) {
        GLint64 bytes = 0;
        glGetNamedBufferParameteri64v(buffer, GL_BUFFER_SIZE, &bytes);
        total += static_cast<std::uint64_t>(bytes);
    };
    for (const auto buffer : {resources_.positionBuffer, resources_.elevationBuffer,
                              resources_.compositeElevationBuffer, resources_.compositeValidityBuffer,
                              resources_.compositeLayerBuffer,
                              resources_.selectionBuffer,
                              resources_.densityBuffer, resources_.normalBuffer,
                              resources_.neighborOffsetBuffer, resources_.neighborBuffer,
                              resources_.indexBuffer, resources_.wirePositionBuffer,
                              resources_.wireWeightBuffer}) {
        addBuffer(buffer);
    }
    for (const auto& entry : resources_.layerElevationBuffers) {
        addBuffer(entry.second);
    }
    for (const auto& entry : resources_.layerValidityBuffers) {
        addBuffer(entry.second);
    }
    for (const auto& [layer, buffers] : resources_.layerCompositeBuffers) {
        (void)layer;
        addBuffer(buffers.elevation);
        addBuffer(buffers.validity);
        addBuffer(buffers.coverage);
    }
    return total;
}

void GlobeRenderer::UploadMesh(std::span<const GridVertex> vertices,
                               std::span<const std::uint32_t> indices, bool selectionActive) {
    if (vertices.empty() || indices.empty() || indices.size() % 3 != 0 ||
        indices.size() > static_cast<std::size_t>(std::numeric_limits<GLsizei>::max())) {
        throw std::invalid_argument("Mesh must contain vertices and complete indexed triangles.");
    }
    for (const auto& vertex : vertices) {
        if (!std::isfinite(vertex.position.x) || !std::isfinite(vertex.position.y) ||
            !std::isfinite(vertex.position.z) || glm::dot(vertex.position, vertex.position) == 0.0F ||
            !std::isfinite(vertex.elevation)) {
            throw std::invalid_argument("Mesh positions must be finite and nonzero; elevations must be finite.");
        }
    }
    if (std::any_of(indices.begin(), indices.end(), [&](auto index) { return index >= vertices.size(); })) {
        throw std::invalid_argument("Mesh contains an out-of-range index.");
    }
    const auto indexBytes = bufferSize(indices);
    std::vector<glm::vec3> positions;
    std::vector<float> elevations;
    std::vector<float> selectionWeights;
    positions.reserve(vertices.size());
    elevations.reserve(vertices.size());
    selectionWeights.reserve(vertices.size());
    for (const auto& vertex : vertices) {
        positions.push_back(vertex.position);
        elevations.push_back(vertex.elevation);
        if (!std::isfinite(vertex.selectionWeight) ||
            vertex.selectionWeight < 0.0F || vertex.selectionWeight > 1.0F) {
            throw std::invalid_argument("Selection weights must be finite and in the range [0, 1].");
        }
        selectionWeights.push_back(vertex.selectionWeight);
    }
    if (vertices.size() > std::numeric_limits<std::uint32_t>::max() ||
        indices.size() > std::numeric_limits<std::uint32_t>::max() / 2) {
        throw std::invalid_argument("Mesh exceeds terrain-normal indexing limits.");
    }
    std::vector<std::uint32_t> offsets(vertices.size() + 1, 0);
    for (std::size_t face = 0; face < indices.size(); face += 3) {
        for (std::size_t corner = 0; corner < 3; ++corner) {
            const auto a = indices[face + corner];
            const auto b = indices[face + (corner + 1) % 3];
            if (a == b) continue;
            ++offsets[static_cast<std::size_t>(a) + 1];
            ++offsets[static_cast<std::size_t>(b) + 1];
        }
    }
    for (std::size_t i = 1; i < offsets.size(); ++i) offsets[i] += offsets[i - 1];
    std::vector<std::uint32_t> neighbors(offsets.back());
    auto cursor = offsets;
    for (std::size_t face = 0; face < indices.size(); face += 3) {
        for (std::size_t corner = 0; corner < 3; ++corner) {
            const auto a = indices[face + corner];
            const auto b = indices[face + (corner + 1) % 3];
            if (a == b) continue;
            neighbors[cursor[a]++] = b;
            neighbors[cursor[b]++] = a;
        }
    }
    // Deduplicate each site's short neighbor list in place.
    std::uint32_t compact = 0;
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        const auto begin = neighbors.begin() + offsets[i];
        const auto end = neighbors.begin() + offsets[i + 1];
        std::sort(begin, end);
        const auto uniqueEnd = std::unique(begin, end);
        cursor[i] = compact;
        for (auto it = begin; it != uniqueEnd; ++it) neighbors[compact++] = *it;
    }
    cursor[vertices.size()] = compact;
    offsets.swap(cursor);
    neighbors.resize(compact);
    if (neighbors.empty()) neighbors.push_back(0);
    const auto positionBytes = bufferSize(std::span<const glm::vec3>(positions));
    const auto elevationBytes = bufferSize(std::span<const float>(elevations));
    for (const auto& [layer, buffer] : resources_.layerElevationBuffers) {
        (void)layer;
        glDeleteBuffers(1, &buffer);
    }
    resources_.layerElevationBuffers.clear();
    for (const auto& [layer, buffer] : resources_.layerValidityBuffers) {
        (void)layer;
        glDeleteBuffers(1, &buffer);
    }
    resources_.layerValidityBuffers.clear();
    for (const auto& [layer, buffers] : resources_.layerCompositeBuffers) {
        (void)layer;
        glDeleteBuffers(1, &buffers.elevation);
        glDeleteBuffers(1, &buffers.validity);
        glDeleteBuffers(1, &buffers.coverage);
    }
    resources_.layerCompositeBuffers.clear();
    resources_.layerValidityRevisions.clear();
    // The stack's buffers were just freed; callers re-establish it with SetLayerStack.
    ClearLayerStack();
    glNamedBufferData(resources_.positionBuffer, positionBytes, positions.data(), GL_STATIC_DRAW);
    glNamedBufferData(resources_.normalBuffer,
                      static_cast<GLsizeiptr>(vertices.size() * sizeof(glm::vec4)), nullptr, GL_DYNAMIC_DRAW);
    glNamedBufferData(resources_.neighborOffsetBuffer, bufferSize(std::span<const std::uint32_t>(offsets)),
                      offsets.data(), GL_STATIC_DRAW);
    glNamedBufferData(resources_.neighborBuffer, bufferSize(std::span<const std::uint32_t>(neighbors)),
                      neighbors.data(), GL_STATIC_DRAW);
    normalsDirty_ = true;
    glNamedBufferData(resources_.elevationBuffer, elevationBytes, elevations.data(), GL_DYNAMIC_DRAW);
    glNamedBufferData(resources_.compositeElevationBuffer, elevationBytes, nullptr, GL_DYNAMIC_DRAW);
    glNamedBufferData(resources_.compositeValidityBuffer, elevationBytes, nullptr, GL_DYNAMIC_DRAW);
    glNamedBufferData(resources_.compositeLayerBuffer, elevationBytes, nullptr, GL_DYNAMIC_DRAW);
    compositeDirty_ = true;
    composedLayers_.clear();
    const auto selectionBytes = bufferSize(std::span<const float>(selectionWeights));
    glNamedBufferData(resources_.selectionBuffer, selectionBytes, selectionWeights.data(), GL_DYNAMIC_DRAW);
    glNamedBufferData(resources_.indexBuffer, indexBytes, indices.data(), GL_STATIC_DRAW);
    checkGl("Uploading globe mesh");
    indexCount_ = static_cast<GLsizei>(indices.size());
    vertexCount_ = vertices.size();
    selectionActive_ = selectionActive;
    BuildVoronoi(vertices, indices);
    selectionWeights_ = std::move(selectionWeights);
    wireWeightsDirty_ = true;

    const auto triangleArea = [](glm::dvec3 a, glm::dvec3 b, glm::dvec3 c) {
        a = glm::normalize(a); b = glm::normalize(b); c = glm::normalize(c);
        const double numerator = std::abs(glm::dot(a, glm::cross(b, c)));
        const double denominator = 1.0 + glm::dot(a, b) + glm::dot(b, c) + glm::dot(c, a);
        return 2.0 * std::atan2(numerator, denominator);
    };
    std::vector<double> areas(vertices.size(), 0.0);
    for (std::size_t face = 0; face + 2 < indices.size(); face += 3) {
        const std::array<std::uint32_t, 3> corner{indices[face], indices[face + 1], indices[face + 2]};
        std::array<glm::dvec3, 3> p{};
        for (std::size_t i = 0; i < 3; ++i) {
            p[i] = glm::normalize(glm::dvec3(vertices[corner[i]].position));
        }
        glm::dvec3 normal = glm::cross(p[1] - p[0], p[2] - p[0]);
        if (glm::dot(normal, p[0] + p[1] + p[2]) < 0.0) normal = -normal;
        if (glm::length(normal) == 0.0) continue;
        const glm::dvec3 circumcenter = glm::normalize(normal);
        for (std::size_t i = 0; i < 3; ++i) {
            const glm::dvec3& a = p[i];
            const glm::dvec3 m1 = glm::normalize(a + p[(i + 1) % 3]);
            const glm::dvec3 m2 = glm::normalize(a + p[(i + 2) % 3]);
            const double sign = glm::dot(glm::cross(m1 - a, m2 - a), a) >= 0.0 ? 1.0 : -1.0;
            if (sign > 0.0) {
                areas[corner[i]] += triangleArea(a, m1, circumcenter);
                areas[corner[i]] += triangleArea(a, circumcenter, m2);
            } else {
                areas[corner[i]] += triangleArea(a, circumcenter, m1);
                areas[corner[i]] += triangleArea(a, m2, circumcenter);
            }
        }
    }
    double minimum = std::numeric_limits<double>::infinity();
    double maximum = 0.0;
    for (double area : areas) {
        if (std::isfinite(area) && area > 0.0) {
            minimum = std::min(minimum, area);
            maximum = std::max(maximum, area);
        }
    }
    std::vector<float> density(vertices.size(), 0.0F);
    if (std::isfinite(minimum) && maximum > minimum) {
        for (std::size_t i = 0; i < areas.size(); ++i) {
            const double relative = (areas[i] - minimum) / (maximum - minimum);
            density[i] = static_cast<float>(std::clamp((1.0 - relative) * 65536.0, 0.0, 65536.0));
        }
    }
    glNamedBufferData(resources_.densityBuffer, bufferSize(std::span<const float>(density)),
                      density.data(), GL_DYNAMIC_DRAW);
    checkGl("Uploading globe density");
}

void GlobeRenderer::BuildVoronoi(std::span<const GridVertex> vertices,
                                 std::span<const std::uint32_t> indices) {
    // Each Delaunay face yields a Voronoi vertex at its circumcentre; each Delaunay edge
    // yields a Voronoi edge joining the circumcentres of the two faces that share it.
    const std::size_t faceCount = indices.size() / 3;
    std::vector<glm::vec3> centers(faceCount);
    for (std::size_t face = 0; face < faceCount; ++face) {
        const glm::dvec3 a(vertices[indices[3 * face]].position);
        const glm::dvec3 b(vertices[indices[3 * face + 1]].position);
        const glm::dvec3 c(vertices[indices[3 * face + 2]].position);
        glm::dvec3 normal = glm::cross(b - a, c - a);
        if (glm::dot(normal, a + b + c) < 0.0) {
            normal = -normal;
        }
        const double length = glm::length(normal);
        centers[face] = length > 0.0 ? glm::vec3(normal / length)
                                     : glm::vec3(glm::normalize(a + b + c));
    }

    struct EdgeRecord {
        std::uint64_t key;
        std::uint32_t face;
        std::uint32_t low;
        std::uint32_t high;
    };
    std::vector<EdgeRecord> edges;
    edges.reserve(indices.size());
    for (std::size_t face = 0; face < faceCount; ++face) {
        for (std::size_t corner = 0; corner < 3; ++corner) {
            const auto u = indices[3 * face + corner];
            const auto v = indices[3 * face + (corner + 1) % 3];
            const auto low = std::min(u, v);
            const auto high = std::max(u, v);
            edges.push_back({(static_cast<std::uint64_t>(low) << 32) | high,
                             static_cast<std::uint32_t>(face), low, high});
        }
    }
    std::sort(edges.begin(), edges.end(),
              [](const EdgeRecord& l, const EdgeRecord& r) { return l.key < r.key; });

    std::vector<glm::vec3> positions;
    positions.reserve(edges.size());
    wireSites_.clear();
    wireSites_.reserve(edges.size() / 2);
    for (std::size_t i = 0; i + 1 < edges.size(); ++i) {
        if (edges[i].key != edges[i + 1].key) {
            continue;
        }
        positions.push_back(centers[edges[i].face]);
        positions.push_back(centers[edges[i + 1].face]);
        wireSites_.push_back({edges[i].low, edges[i].high});
        ++i;
    }
    glNamedBufferData(resources_.wirePositionBuffer,
                      bufferSize(std::span<const glm::vec3>(positions)), positions.data(),
                      GL_STATIC_DRAW);
    wireVertexCount_ = static_cast<GLsizei>(positions.size());
    checkGl("Uploading Voronoi wireframe");
}

void GlobeRenderer::UploadWireWeights() {
    std::vector<float> weights;
    {
        const LatencyProfileScope timing(LatencyStage::WireWeightBuild);
        weights.reserve(wireSites_.size() * 2);
        for (const auto& sites : wireSites_) {
            const float weight = 0.5F * (selectionWeights_[sites[0]] +
                                         selectionWeights_[sites[1]]);
            weights.push_back(weight);
            weights.push_back(weight);
        }
    }
    const LatencyProfileScope timing(LatencyStage::WireWeightUpload);
    glNamedBufferData(resources_.wireWeightBuffer,
                      bufferSize(std::span<const float>(weights)), weights.data(),
                      GL_DYNAMIC_DRAW);
    checkGl("Uploading Voronoi selection weights");
    wireWeightsDirty_ = false;
}

void GlobeRenderer::UpdateSelection(std::span<const GridVertex> vertices, bool active) {
    if (vertices.size() != vertexCount_ || vertices.empty()) {
        throw std::invalid_argument("Selection update must match the uploaded vertex count.");
    }
    std::vector<float> selectionWeights;
    {
        const LatencyProfileScope timing(LatencyStage::SelectionValidate);
        selectionWeights.reserve(vertices.size());
        for (const auto& vertex : vertices) {
            selectionWeights.push_back(vertex.selectionWeight);
        }
    }
    UpdateSelectionWeights(selectionWeights, active);
}

void GlobeRenderer::UpdateSelectionWeights(std::span<const float> weights, bool active,
                                           std::span<const std::size_t> changedIndices) {
    if (weights.size() != vertexCount_ || weights.empty()) {
        throw std::invalid_argument("Selection update must match the uploaded vertex count.");
    }
    std::vector<std::size_t> ordered(changedIndices.begin(), changedIndices.end());
    {
        const LatencyProfileScope timing(LatencyStage::SelectionValidate);
        const auto valid = [&](std::size_t i) {
            return i < weights.size() && std::isfinite(weights[i]) && weights[i] >= 0 && weights[i] <= 1;
        };
        if (ordered.empty()) {
            for (std::size_t i = 0; i < weights.size(); ++i) {
                if (!valid(i)) throw std::invalid_argument("Selection weights must be finite and in the range [0, 1].");
            }
        } else {
            std::sort(ordered.begin(), ordered.end());
            ordered.erase(std::unique(ordered.begin(), ordered.end()), ordered.end());
            for (const auto i : ordered) {
                if (!valid(i)) throw std::invalid_argument("Changed selection weight index or value is invalid.");
            }
            if (selectionWeights_.size() != weights.size()) {
                throw std::logic_error("Selection buffer has not been initialized.");
            }
        }
    }
    {
        const LatencyProfileScope timing(LatencyStage::SelectionBufferUpload);
        if (ordered.empty()) {
            glNamedBufferSubData(resources_.selectionBuffer, 0, bufferSize(weights), weights.data());
            selectionWeights_.assign(weights.begin(), weights.end());
        } else {
            for (std::size_t cursor = 0; cursor < ordered.size();) {
                const auto start = ordered[cursor];
                auto end = cursor + 1;
                while (end < ordered.size() && ordered[end] == ordered[end - 1] + 1) ++end;
                glNamedBufferSubData(resources_.selectionBuffer, static_cast<GLintptr>(start * sizeof(float)),
                                     bufferSize(weights.subspan(start, end - cursor)), weights.data() + start);
                for (auto j = cursor; j < end; ++j) selectionWeights_[ordered[j]] = weights[ordered[j]];
                cursor = end;
            }
        }
        checkGl("Updating globe selection");
    }
    wireWeightsDirty_ = true;
    selectionActive_ = active;
}

void GlobeRenderer::UpdateElevations(std::span<const GridVertex> vertices) {
    if (vertices.size() != vertexCount_ || vertices.empty()) {
        throw std::invalid_argument("Elevation update must match the uploaded vertex count.");
    }
    std::vector<float> elevations;
    elevations.reserve(vertices.size());
    for (const auto& vertex : vertices) {
        if (!std::isfinite(vertex.elevation)) {
            throw std::invalid_argument("Elevation update contains a non-finite value.");
        }
        elevations.push_back(vertex.elevation);
    }
    const auto bytes = bufferSize(std::span<const float>(elevations));
    glNamedBufferSubData(resources_.elevationBuffer, 0, bytes, elevations.data());
    normalsDirty_ = true;
    glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);
    checkGl("Updating layer elevations");
}

void GlobeRenderer::UpdateLayerElevations(const ElevationLayer& layer,
                                          std::span<const float> elevations,
                                          std::span<const std::size_t> changedIndices) {
    if (elevations.size() != vertexCount_ || elevations.size() != layer.GetValueCount()) {
        throw std::invalid_argument("Layer elevation update must match the uploaded vertex count.");
    }
    const auto found = resources_.layerElevationBuffers.find(&layer);
    GLuint targetBuffer = resources_.elevationBuffer;
    if (found != resources_.layerElevationBuffers.end()) targetBuffer = found->second;
    else if (layerStackEnabled_) throw std::logic_error("Layer elevation buffer has not been initialized.");

    if (changedIndices.empty()) {
        if (std::any_of(elevations.begin(), elevations.end(), [](float value) { return !std::isfinite(value); })) {
            throw std::invalid_argument("Layer elevation update contains a non-finite value.");
        }
        glNamedBufferSubData(targetBuffer, 0, bufferSize(elevations), elevations.data());
    } else {
        std::vector<std::size_t> ordered(changedIndices.begin(), changedIndices.end());
        std::sort(ordered.begin(), ordered.end());
        ordered.erase(std::unique(ordered.begin(), ordered.end()), ordered.end());
        if (std::any_of(ordered.begin(), ordered.end(), [&](std::size_t index) {
                return index >= elevations.size() || !std::isfinite(elevations[index]);
            })) {
            throw std::invalid_argument("Changed layer elevation index is invalid.");
        }
        const bool scattered = ordered.size() > 64 && ordered.size() * 8 > elevations.size();
        if (scattered) {
            glNamedBufferSubData(targetBuffer, 0, bufferSize(elevations), elevations.data());
        } else {
            for (std::size_t cursor = 0; cursor < ordered.size();) {
                const std::size_t start = ordered[cursor];
                std::size_t end = cursor + 1;
                while (end < ordered.size() && ordered[end] == ordered[end - 1] + 1) ++end;
                const std::size_t count = end - cursor;
                glNamedBufferSubData(targetBuffer,
                                     static_cast<GLintptr>(start * sizeof(float)),
                                     bufferSize(elevations.subspan(start, count)),
                                     elevations.data() + start);
                cursor = end;
            }
        }
    }
    compositeDirty_ = true;
    glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);
    checkGl("Updating layer elevations");
}

void GlobeRenderer::PreviewLayerValidity(const ElevationLayer& layer,
                                         std::span<const std::uint8_t> validity) {
    if (validity.size() != vertexCount_ ||
        std::any_of(validity.begin(), validity.end(), [](auto value) { return value > 1; })) {
        throw std::invalid_argument("Layer validity preview must contain one boolean per vertex.");
    }
    const auto found = resources_.layerValidityBuffers.find(&layer);
    if (found == resources_.layerValidityBuffers.end()) {
        if (layerStackEnabled_) throw std::logic_error("Layer validity buffer has not been initialized.");
        return;
    }
    std::vector<std::uint32_t> data(validity.begin(), validity.end());
    glNamedBufferData(found->second, bufferSize(std::span<const std::uint32_t>(data)),
                      data.data(), GL_DYNAMIC_DRAW);
    checkGl("Previewing layer validity");
    validityPreviewLayer_ = &layer;
    validityPreviewHasData_ = std::any_of(validity.begin(), validity.end(),
                                          [](auto value) { return value != 0; });
    compositeDirty_ = true;
}

void GlobeRenderer::ClearLayerValidityPreview() {
    if (!validityPreviewLayer_) return;
    const auto* layer = validityPreviewLayer_;
    PreviewLayerValidity(*layer, layer->GetValidity());
    validityPreviewLayer_ = nullptr;
}

void GlobeRenderer::SetColorMap(const ColorMap& map) {
    UploadColorMap(map, resources_.colorTexture);
    hasColorMap_ = true;
    colorMapInterpolated_ = map.IsInterpolated();
}

void GlobeRenderer::SetSelectionColorMap(const ColorMap& map) {
    UploadColorMap(map, resources_.selectionColorTexture);
    hasSelectionColorMap_ = true;
    selectionColorMapInterpolated_ = map.IsInterpolated();
}

void GlobeRenderer::SetDensityColorMap(const ColorMap& map) {
    UploadColorMap(map, resources_.densityColorTexture);
    hasDensityColorMap_ = true;
    densityColorMapInterpolated_ = map.IsInterpolated();
}

void GlobeRenderer::SetLayerStack(std::vector<GlobeRenderLayer> layers) {
    for (const auto& layer : layers) {
        if (layer.layer == nullptr ||
            layer.colorMap == nullptr || layer.selectionColorMap == nullptr ||
            layer.layer->GetValueCount() != vertexCount_) {
            throw std::invalid_argument("Layer elevation count must match the uploaded mesh.");
        }
    }
    for (auto buffer = resources_.layerElevationBuffers.begin();
         buffer != resources_.layerElevationBuffers.end();) {
        const bool present = std::any_of(layers.begin(), layers.end(), [&](const auto& layer) {
            return layer.layer == buffer->first;
        });
        if (present) {
            ++buffer;
        } else {
            if (validityPreviewLayer_ == buffer->first) validityPreviewLayer_ = nullptr;
            glDeleteBuffers(1, &buffer->second);
            const auto validity = resources_.layerValidityBuffers.find(buffer->first);
            if (validity != resources_.layerValidityBuffers.end()) {
                glDeleteBuffers(1, &validity->second);
                resources_.layerValidityBuffers.erase(validity);
            }
            resources_.layerValidityRevisions.erase(buffer->first);
            const auto composite = resources_.layerCompositeBuffers.find(buffer->first);
            if (composite != resources_.layerCompositeBuffers.end()) {
                glDeleteBuffers(1, &composite->second.elevation);
                glDeleteBuffers(1, &composite->second.validity);
                glDeleteBuffers(1, &composite->second.coverage);
                resources_.layerCompositeBuffers.erase(composite);
            }
            buffer = resources_.layerElevationBuffers.erase(buffer);
        }
    }
    for (const auto& layer : layers) {
        if (!resources_.layerElevationBuffers.contains(layer.layer)) {
            GLuint buffer = 0;
            glCreateBuffers(1, &buffer);
            if (buffer == 0) {
                throw std::runtime_error("Could not allocate a layer elevation buffer.");
            }
            const auto values = layer.layer->GetValues();
            glNamedBufferData(buffer, bufferSize(values), values.data(), GL_DYNAMIC_DRAW);
            resources_.layerElevationBuffers.emplace(layer.layer, buffer);
            GLuint validityBuffer = 0;
            glCreateBuffers(1, &validityBuffer);
            if (validityBuffer == 0) {
                throw std::runtime_error("Could not allocate a layer validity buffer.");
            }
            resources_.layerValidityBuffers.emplace(layer.layer, validityBuffer);
            Resources::LayerCompositeBuffers composite;
            glCreateBuffers(1, &composite.elevation);
            glCreateBuffers(1, &composite.validity);
            glCreateBuffers(1, &composite.coverage);
            if (composite.elevation == 0 || composite.validity == 0 || composite.coverage == 0) {
                glDeleteBuffers(1, &composite.elevation);
                glDeleteBuffers(1, &composite.validity);
                glDeleteBuffers(1, &composite.coverage);
                throw std::runtime_error("Could not allocate layer composite buffers.");
            }
            const auto bytes = bufferSize(layer.layer->GetValues());
            glNamedBufferData(composite.elevation, bytes, nullptr, GL_DYNAMIC_DRAW);
            glNamedBufferData(composite.validity, bytes, nullptr, GL_DYNAMIC_DRAW);
            glNamedBufferData(composite.coverage, bytes, nullptr, GL_DYNAMIC_DRAW);
            resources_.layerCompositeBuffers.emplace(layer.layer, composite);
            compositeDirty_ = true;
        }
        const auto revision = resources_.layerValidityRevisions.find(layer.layer);
        if (revision == resources_.layerValidityRevisions.end() ||
            revision->second != layer.layer->GetValidityRevision()) {
            const auto mask = layer.layer->GetValidity();
            std::vector<std::uint32_t> validity(mask.begin(), mask.end());
            glNamedBufferData(resources_.layerValidityBuffers.at(layer.layer),
                              bufferSize(std::span<const std::uint32_t>(validity)),
                              validity.data(), GL_DYNAMIC_DRAW);
            resources_.layerValidityRevisions[layer.layer] = layer.layer->GetValidityRevision();
            compositeDirty_ = true;
        }
    }
    checkGl("Setting globe layer stack");
    layerStack_ = std::move(layers);
    layerStackEnabled_ = true;
}

void GlobeRenderer::ClearLayerStack() {
    validityPreviewLayer_ = nullptr;
    layerStack_.clear();
    layerStackEnabled_ = false;
}

GLuint GlobeRenderer::GetLayerTexture(const ColorMap& map, bool selection) {
    auto& textures = selection ? resources_.layerSelectionColorTextures
                               : resources_.layerColorTextures;
    const auto found = textures.find(&map);
    if (found != textures.end()) {
        return found->second;
    }
    GLuint texture = 0;
    glCreateTextures(GL_TEXTURE_1D, 1, &texture);
    if (texture == 0) {
        throw std::runtime_error("Could not allocate a layer colour-map texture.");
    }
    try {
        UploadColorMap(map, texture);
        textures.emplace(&map, texture);
    } catch (...) {
        glDeleteTextures(1, &texture);
        throw;
    }
    return texture;
}

void GlobeRenderer::SetGraticuleColors(const glm::vec3& ordinary,
                                       const glm::vec3& highlighted) {
    if (!validColor(ordinary) || !validColor(highlighted)) {
        throw std::invalid_argument("Graticule colours must be finite RGB values in [0, 1].");
    }
    graticuleColor_ = ordinary;
    highlightedGraticuleColor_ = highlighted;
    graticuleSettings_.major.color = ordinary;
    graticuleSettings_.major.labelsEnabled = graticuleSettings_.major.labelsEnabled;
}

void GlobeRenderer::SetWireframeColors(const glm::vec3& unselected, const glm::vec3& selected) {
    if (!validColor(unselected) || !validColor(selected)) {
        throw std::invalid_argument("Wireframe colours must be finite RGB values in [0, 1].");
    }
    wireframeColor_ = unselected;
    wireframeSelectedColor_ = selected;
}

void GlobeRenderer::SetWireframeEnabled(bool enabled) {
    wireframeEnabled_ = enabled;
}

void GlobeRenderer::SetGraticuleEnabled(bool enabled) {
    graticuleEnabled_ = enabled;
}

void GlobeRenderer::SetDensityEnabled(bool enabled) {
    densityEnabled_ = enabled;
}

void GlobeRenderer::SetDensityOpacity(float opacity) {
    densityOpacity_ = std::isfinite(opacity) ? std::clamp(opacity, 0.0F, 1.0F) : 0.0F;
}

void GlobeRenderer::SetHillShadingEnabled(bool enabled) {
    hillShadingEnabled_ = enabled;
}

void GlobeRenderer::SetHillShadingParameters(float sunDirectionDegrees,
                                             float sunElevationDegrees, float intensity) {
    if (!std::isfinite(sunDirectionDegrees) || sunDirectionDegrees < -180.0F || sunDirectionDegrees > 180.0F ||
        !std::isfinite(sunElevationDegrees) || sunElevationDegrees < 0.0F || sunElevationDegrees > 90.0F ||
        !std::isfinite(intensity)) {
        throw std::invalid_argument("Hill-shading parameters are outside their valid ranges.");
    }
    hillSunDirectionDegrees_ = sunDirectionDegrees;
    hillSunElevationDegrees_ = sunElevationDegrees;
    hillShadingIntensity_ = std::clamp(intensity, 0.0F, 1.0F);
}

void GlobeRenderer::UploadColorMap(const ColorMap& map, GLuint texture) {
    const auto stops = map.PackRgbaStops();
    if (stops.size() < 2) {
        throw std::invalid_argument("Colour map must contain at least two stops.");
    }
    if (stops.size() > static_cast<std::size_t>(std::numeric_limits<GLint>::max())) {
        throw std::invalid_argument("Colour map exceeds shader indexing limits.");
    }
    static_assert(sizeof(glm::vec4) == 4 * sizeof(float));
    GLint maximumSize = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maximumSize);
    if (stops.size() > static_cast<std::size_t>(maximumSize)) {
        throw std::invalid_argument("Colour map exceeds this GPU's 1D texture size limit.");
    }
    glTextureParameteri(texture, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTextureParameteri(texture, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTextureParameteri(texture, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_1D, texture);
    glTexImage1D(GL_TEXTURE_1D, 0, GL_RGBA32F, static_cast<GLsizei>(stops.size()), 0,
                 GL_RGBA, GL_FLOAT, stops.data());
    glBindTexture(GL_TEXTURE_1D, 0);
    checkGl("Uploading colour map");
}

void GlobeRenderer::RefreshColorMap(const ColorMap& map, bool selection) {
    auto& textures = selection ? resources_.layerSelectionColorTextures
                               : resources_.layerColorTextures;
    const auto found = textures.find(&map);
    if (found != textures.end()) {
        UploadColorMap(map, found->second);
    }
    if (selection) {
        SetSelectionColorMap(map);
    } else {
        SetColorMap(map);
    }
}

void GlobeRenderer::UpdateTerrainNormals(bool layerStack) {
    if (!hillShadingEnabled_ || (!normalsDirty_ && normalsForLayerStack_ == layerStack)) return;
    glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT | GL_BUFFER_UPDATE_BARRIER_BIT);
    glUseProgram(resources_.normalProgram);
    glProgramUniform1ui(resources_.normalProgram, uniform(resources_.normalProgram, "uVertexCount"),
                        static_cast<GLuint>(vertexCount_));
    glProgramUniform1i(resources_.normalProgram, uniform(resources_.normalProgram, "uUseValidity"),
                       layerStack ? 1 : 0);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, resources_.positionBuffer);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, layerStack ? resources_.compositeElevationBuffer
                                                            : resources_.elevationBuffer);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, resources_.neighborOffsetBuffer);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, resources_.neighborBuffer);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 4, resources_.normalBuffer);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 5, resources_.compositeValidityBuffer);
    glDispatchCompute(static_cast<GLuint>((vertexCount_ + 255) / 256), 1, 1);
    glMemoryBarrier(GL_VERTEX_ATTRIB_ARRAY_BARRIER_BIT);
    for (GLuint i = 0; i <= 5; ++i) glBindBufferBase(GL_SHADER_STORAGE_BUFFER, i, 0);
    normalsDirty_ = false;
    normalsForLayerStack_ = layerStack;
}

void GlobeRenderer::Draw(int framebufferWidth, int framebufferHeight,
                         const glm::mat4& modelMatrix, float zoom) {
    if (framebufferWidth < 0 || framebufferHeight < 0) {
        throw std::invalid_argument("Framebuffer dimensions must be nonnegative.");
    }
    if (!std::isfinite(zoom) || zoom <= 0.0F) {
        throw std::invalid_argument("Globe zoom must be finite and positive.");
    }
    if (framebufferWidth == 0 || framebufferHeight == 0) {
        return;
    }
    if (!layerStackEnabled_ && !layerVisible_) {
        return;
    }
    if (indexCount_ == 0 || (!layerStackEnabled_ && !hasColorMap_)) {
        throw std::logic_error("Upload a mesh and colour map before drawing the globe.");
    }
    if (selectionActive_ && !layerStackEnabled_ && !hasSelectionColorMap_) {
        throw std::logic_error("Upload a selection colour map before drawing an active selection.");
    }
    UpdateLayerComposition();
    UpdateTerrainNormals(layerStackEnabled_);

    const float aspect = static_cast<float>(framebufferWidth) / framebufferHeight;
    const float horizontal = equirectangular_
        ? std::max(glm::pi<float>(), glm::pi<float>() * aspect / 2.0F) / zoom
        : 1.15F * std::max(aspect, 1.0F) / zoom;
    const float vertical = equirectangular_
        ? horizontal / aspect
        : 1.15F * std::max(1.0F / aspect, 1.0F) / zoom;
    const auto projection = equirectangular_
        ? glm::ortho(-horizontal, horizontal, -vertical, vertical, -1.0F, 1.0F)
        : glm::ortho(-horizontal, horizontal, -vertical, vertical, 0.1F, 10.0F);
    const auto view = equirectangular_
        ? glm::mat4(1.0F)
        : glm::lookAt(glm::vec3(0.0F, -3.0F, 0.0F),
                      glm::vec3(0.0F), glm::vec3(0.0F, 0.0F, 1.0F));
    const auto matrix = projection * view * modelMatrix;
    const auto viewDirection = glm::normalize(glm::vec3(glm::inverse(modelMatrix) *
                                                         glm::vec4(0.0F, -1.0F, 0.0F, 0.0F)));
    const auto viewRight = glm::normalize(glm::vec3(glm::inverse(modelMatrix) *
                                                    glm::vec4(1.0F, 0.0F, 0.0F, 0.0F)));
    const auto viewUp = glm::normalize(glm::vec3(glm::inverse(modelMatrix) *
                                                 glm::vec4(0.0F, 0.0F, 1.0F, 0.0F)));
    const float azimuth = glm::radians(hillSunDirectionDegrees_);
    const float elevation = glm::radians(hillSunElevationDegrees_);
    const auto sunHorizontalObject = glm::normalize(
        std::sin(azimuth) * viewRight + std::cos(azimuth) * viewUp);

    glViewport(0, 0, framebufferWidth, framebufferHeight);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    if (equirectangular_) {
        glDisable(GL_CULL_FACE);
    } else {
        glEnable(GL_CULL_FACE);
    }
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    const GLuint program = (equirectangular_ || nearestVertexColors_)
        ? resources_.mapProgram : resources_.globeProgram;
    const auto& locations = (equirectangular_ || nearestVertexColors_)
        ? mapUniforms_ : globeUniforms_;
    glUseProgram(program);
    glProgramUniformMatrix4fv(program, locations.matrix, 1, GL_FALSE, glm::value_ptr(matrix));
    glProgramUniform1i(program, locations.equirectangular, equirectangular_ ? 1 : 0);
    glProgramUniform1i(program, locations.nearestVertexColors,
                       nearestVertexColors_ ? 1 : 0);
    glProgramUniform2f(program, locations.viewportSize,
                       static_cast<float>(framebufferWidth),
                       static_cast<float>(framebufferHeight));
    glProgramUniform1i(program, locations.densityEnabled, densityEnabled_ ? 1 : 0);
    glProgramUniform1f(program, locations.densityOpacity, densityOpacity_);
    glProgramUniform1i(program, locations.hillShadingEnabled,
                       hillShadingEnabled_ ? 1 : 0);
    glProgramUniform3fv(program, locations.sunHorizontalObject, 1,
                        glm::value_ptr(sunHorizontalObject));
    glProgramUniform1f(program, locations.sunElevation, elevation);
    glProgramUniform1f(program, locations.sunAzimuth, azimuth);
    glProgramUniform1f(program, locations.hillShadingIntensity, hillShadingIntensity_);
    glProgramUniform3fv(program, locations.viewDirection, 1,
                        glm::value_ptr(viewDirection));
    {
        static constexpr std::array<float, 9> graticuleIntervals{
            15.0F, 5.0F, 2.5F, 1.0F,
            0.5F, 0.25F, 1.0F / 12.0F, 1.0F / 24.0F, 1.0F / 60.0F};
        const float visibleWidthDegrees = 180.0F / zoom;
        const float majorSpacingDegrees = ChooseMajorGraticuleSpacingDegrees(
            visibleWidthDegrees, graticuleSettings_.density);
        float minorSpacingDegrees = majorSpacingDegrees;
        for (std::size_t i = 0; i + 1 < graticuleIntervals.size(); ++i) {
            if (graticuleIntervals[i] == majorSpacingDegrees) {
                minorSpacingDegrees = graticuleIntervals[i + 1];
                break;
            }
        }
        glProgramUniform1f(program, locations.graticuleSpacing,
                           glm::radians(majorSpacingDegrees));
        glProgramUniform1f(program, locations.graticuleMinorSpacing,
                           glm::radians(minorSpacingDegrees));
        glProgramUniform1i(program, locations.graticuleMinorEnabled,
                           graticuleSettings_.minorEnabled ? 1 : 0);
        glProgramUniform3fv(program, locations.graticuleMinorColor, 1,
                            glm::value_ptr(graticuleSettings_.minor.color));
        glProgramUniform1i(program, locations.graticuleMajorWeight,
                           graticuleSettings_.major.weight);
        glProgramUniform1i(program, locations.graticuleMinorWeight,
                           graticuleSettings_.minor.weight);
        glProgramUniform1i(program, locations.graticuleMajorStyle,
                           static_cast<int>(graticuleSettings_.major.style));
        glProgramUniform1i(program, locations.graticuleMinorStyle,
                           static_cast<int>(graticuleSettings_.minor.style));
        glProgramUniform1f(program, locations.graticuleObliquity,
                           glm::radians(graticuleObliquityDegrees_));
        glProgramUniform1i(program, locations.graticuleTropicsEnabled,
                           graticuleSettings_.tropics.enabled ? 1 : 0);
        glProgramUniform3fv(program, locations.graticuleTropicsColor, 1,
                            glm::value_ptr(graticuleSettings_.tropics.color));
        glProgramUniform1i(program, locations.graticuleTropicsWeight,
                           graticuleSettings_.tropics.weight);
        glProgramUniform1i(program, locations.graticuleTropicsStyle,
                           static_cast<int>(graticuleSettings_.tropics.style));
        glProgramUniform1i(program, locations.graticulePolarEnabled,
                           graticuleSettings_.polarCircles.enabled ? 1 : 0);
        glProgramUniform3fv(program, locations.graticulePolarColor, 1,
                            glm::value_ptr(graticuleSettings_.polarCircles.color));
        glProgramUniform1i(program, locations.graticulePolarWeight,
                           graticuleSettings_.polarCircles.weight);
        glProgramUniform1i(program, locations.graticulePolarStyle,
                           static_cast<int>(graticuleSettings_.polarCircles.style));
    }
    glProgramUniform3fv(program, locations.graticuleColor, 1,
                        glm::value_ptr(graticuleColor_));
    glProgramUniform3fv(program, locations.highlightedGraticuleColor, 1,
                        glm::value_ptr(highlightedGraticuleColor_));
    glProgramUniform1i(program, locations.graticuleEnabled,
                       graticuleEnabled_ ? 1 : 0);
    glProgramUniform1i(program, locations.selectionActive,
                       selectionActive_ ? 1 : 0);
    glProgramUniform1i(program, locations.layerStack, layerStackEnabled_ ? 1 : 0);
    glProgramUniform1f(program, locations.layerOpacity, 1.0F);
    bool colorInterpolate = colorMapInterpolated_;
    bool selectionColorInterpolate = selectionColorMapInterpolated_;
    const GlobeRenderLayer* topVisible = nullptr;
    if (layerStackEnabled_) {
        for (const auto& entry : layerStack_) if (entry.layer->IsVisible()) topVisible = &entry;
        if (topVisible != nullptr) {
            colorInterpolate = topVisible->colorMap->IsInterpolated();
            selectionColorInterpolate = topVisible->selectionColorMap->IsInterpolated();
            glProgramUniform1f(program, locations.layerOpacity, topVisible->layer->GetOpacity());
            glBindTextureUnit(1, GetLayerTexture(*topVisible->colorMap, false));
            glBindTextureUnit(2, GetLayerTexture(*topVisible->selectionColorMap, true));
        } else {
            glBindTextureUnit(1, resources_.colorTexture);
            glBindTextureUnit(2, resources_.selectionColorTexture);
        }
        glVertexArrayVertexBuffer(resources_.vao, 1, resources_.compositeElevationBuffer, 0, sizeof(float));
        glEnableVertexArrayAttrib(resources_.vao, 4);
        glEnableVertexArrayAttrib(resources_.vao, 5);
        glEnableVertexArrayAttrib(resources_.vao, 6);
        glVertexArrayVertexBuffer(resources_.vao, 4, resources_.compositeValidityBuffer, 0, sizeof(float));
        glVertexArrayVertexBuffer(resources_.vao, 5, resources_.compositeLayerBuffer, 0, sizeof(float));
        glVertexArrayVertexBuffer(resources_.vao, 6, resources_.compositeElevationBuffer, 0, sizeof(float));
    } else {
        glBindTextureUnit(1, resources_.colorTexture);
        glBindTextureUnit(2, resources_.selectionColorTexture);
        glVertexArrayVertexBuffer(resources_.vao, 1, resources_.elevationBuffer, 0, sizeof(float));
    }
    glProgramUniform1i(program, locations.colorInterpolate, colorInterpolate ? 1 : 0);
    glProgramUniform1i(program, locations.selectionColorInterpolate,
                       selectionColorInterpolate ? 1 : 0);
    glProgramUniform1i(program, locations.densityColorInterpolate,
                       densityColorMapInterpolated_ ? 1 : 0);
    glBindVertexArray(resources_.vao);
    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    {
        const LatencyGpuProfileScope timing(LatencyGpuStage::Globe);
        glDrawElements(GL_TRIANGLES, indexCount_, GL_UNSIGNED_INT, nullptr);
    }
    glDisable(GL_BLEND);
    glVertexArrayVertexBuffer(resources_.vao, 1, resources_.elevationBuffer, 0, sizeof(float));
    glDisableVertexArrayAttrib(resources_.vao, 4);
    glDisableVertexArrayAttrib(resources_.vao, 5);
    glDisableVertexArrayAttrib(resources_.vao, 6);
    glBindVertexArray(0);

    if (wireframeEnabled_ && wireVertexCount_ > 0 &&
        (!layerStackEnabled_ || layerVisible_)) {
        if (wireWeightsDirty_) UploadWireWeights();
        glUseProgram(resources_.wireProgram);
        glProgramUniformMatrix4fv(resources_.wireProgram, wireMatrixLocation_, 1, GL_FALSE,
                                  glm::value_ptr(matrix));
        glProgramUniform1f(resources_.wireProgram, wireDepthBiasLocation_, 0.006F);
        glProgramUniform1i(resources_.wireProgram, wireSelectionActiveLocation_,
                           selectionActive_ ? 1 : 0);
        glProgramUniform1i(resources_.wireProgram, wireEquirectangularLocation_,
                   equirectangular_ ? 1 : 0);
        glProgramUniform3fv(resources_.wireProgram, wireUnselectedColorLocation_, 1,
                            glm::value_ptr(wireframeColor_));
        glProgramUniform3fv(resources_.wireProgram, wireSelectedColorLocation_, 1,
                            glm::value_ptr(wireframeSelectedColor_));
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glEnable(GL_LINE_SMOOTH);
        glBindVertexArray(resources_.wireVao);
        {
            const LatencyGpuProfileScope timing(LatencyGpuStage::Wireframe);
            glDrawArrays(GL_LINES, 0, wireVertexCount_);
        }
        glBindVertexArray(0);
        glDisable(GL_LINE_SMOOTH);
        glDisable(GL_BLEND);
    }
    glUseProgram(0);
    checkGl("Drawing globe");
}

float GlobeRenderer::ChooseMajorGraticuleSpacingDegrees(float visibleWidthDegrees,
                                                        int density) {
    static constexpr std::array<float, 9> intervals{
        15.0F, 5.0F, 2.5F, 1.0F,
        0.5F, 0.25F, 1.0F / 12.0F, 1.0F / 24.0F, 1.0F / 60.0F};
    if (!std::isfinite(visibleWidthDegrees) || visibleWidthDegrees <= 0.0F) return intervals[0];
    const float targetDensity = std::clamp(static_cast<float>(density), 0.0F, 100.0F);
    const float targetDivisions = 4.0F + targetDensity * 0.04F;
    std::size_t best = 0;
    float bestError = std::numeric_limits<float>::infinity();
    for (std::size_t i = 0; i < intervals.size(); ++i) {
        const float divisions = visibleWidthDegrees / intervals[i];
        const bool inPreferredRange = divisions >= 4.0F && divisions <= 8.0F;
        float error = std::abs(divisions - targetDivisions);
        if (!inPreferredRange) error += 0.01F;
        if (error < bestError - 1.0e-4F ||
            (std::abs(error - bestError) <= 1.0e-4F &&
             intervals[i] < intervals[best])) {
            bestError = error;
            best = i;
        }
    }
    return intervals[best];
}

void GlobeRenderer::SetGraticuleSettings(const GraticuleSettings& settings) {
    if (!validColor(settings.major.color) || !validColor(settings.minor.color) ||
        !validColor(settings.tropics.color) || !validColor(settings.polarCircles.color)) {
        throw std::invalid_argument("Graticule colours must be finite RGB values in [0, 1].");
    }
    if (settings.major.weight < 1 || settings.major.weight > 10 ||
        settings.minor.weight < 1 || settings.minor.weight > 10 ||
        settings.tropics.weight < 1 || settings.tropics.weight > 10 ||
        settings.polarCircles.weight < 1 || settings.polarCircles.weight > 10) {
        throw std::invalid_argument("Graticule weight must be between 1 and 10.");
    }
    graticuleSettings_ = settings;
    graticuleSettings_.major.weight = std::clamp(graticuleSettings_.major.weight, 1, 10);
    graticuleSettings_.minor.weight = std::clamp(graticuleSettings_.minor.weight, 1, 10);
    graticuleSettings_.tropics.weight = std::clamp(graticuleSettings_.tropics.weight, 1, 10);
    graticuleSettings_.polarCircles.weight = std::clamp(graticuleSettings_.polarCircles.weight, 1, 10);
    graticuleSettings_.density = std::clamp(graticuleSettings_.density, 0, 100);
    graticuleSettings_.minor.enabled = graticuleSettings_.minorEnabled;
    graticuleColor_ = graticuleSettings_.major.color;
    highlightedGraticuleColor_ = graticuleSettings_.major.color;
}

void GlobeRenderer::UpdateLayerComposition() {
    if (!layerStackEnabled_) return;
    std::vector<std::tuple<const ElevationLayer*, LayerBlendMode, bool>> signature;
    signature.reserve(layerStack_.size());
    for (const auto& entry : layerStack_) signature.emplace_back(entry.layer, entry.layer->GetBlendMode(), entry.layer->IsVisible());
    if (!compositeDirty_ && composedLayers_ == signature) return;

    glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT | GL_BUFFER_UPDATE_BARRIER_BIT);
    glUseProgram(resources_.compositeProgram);
    glProgramUniform1ui(resources_.compositeProgram, compositeCountLocation_, static_cast<GLuint>(vertexCount_));
    for (std::size_t index = 0; index < layerStack_.size(); ++index) {
        const auto& entry = layerStack_[index];
        const auto elevation = resources_.layerElevationBuffers.find(entry.layer);
        const auto validity = resources_.layerValidityBuffers.find(entry.layer);
        const auto composite = resources_.layerCompositeBuffers.find(entry.layer);
        if (elevation == resources_.layerElevationBuffers.end() || validity == resources_.layerValidityBuffers.end() || composite == resources_.layerCompositeBuffers.end()) {
            throw std::logic_error("Layer stack GPU buffers are incomplete.");
        }
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, elevation->second);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, resources_.compositeElevationBuffer);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, validity->second);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, resources_.compositeValidityBuffer);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 4, resources_.compositeLayerBuffer);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 5, composite->second.elevation);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 6, composite->second.validity);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 7, composite->second.coverage);
        int blendMode = 0;
        switch (entry.layer->GetBlendMode()) {
        case LayerBlendMode::Add: blendMode = 1; break;
        case LayerBlendMode::Subtract: blendMode = 2; break;
        case LayerBlendMode::Multiply: blendMode = 3; break;
        case LayerBlendMode::Minimum: blendMode = 4; break;
        case LayerBlendMode::Maximum: blendMode = 5; break;
        default: break;
        }
        glProgramUniform1i(resources_.compositeProgram, compositeModeLocation_, blendMode);
        glProgramUniform1i(resources_.compositeProgram, compositeFirstLocation_, index == 0 ? 1 : 0);
        glProgramUniform1i(resources_.compositeProgram, compositeVisibleLocation_, entry.layer->IsVisible() ? 1 : 0);
        glDispatchCompute(static_cast<GLuint>((vertexCount_ + 255) / 256), 1, 1);
        glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);
    }
    for (GLuint binding = 0; binding <= 7; ++binding) glBindBufferBase(GL_SHADER_STORAGE_BUFFER, binding, 0);
    glUseProgram(0);
    composedLayers_ = std::move(signature);
    compositeDirty_ = false;
    normalsDirty_ = true;
    glMemoryBarrier(GL_VERTEX_ATTRIB_ARRAY_BARRIER_BIT | GL_SHADER_STORAGE_BARRIER_BIT);
}
