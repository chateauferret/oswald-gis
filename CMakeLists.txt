cmake_minimum_required(VERSION 4.0)
project(oswald_gis LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Downloaded dependencies still declare policy versions deprecated by CMake 4.
if(NOT DEFINED CMAKE_POLICY_VERSION_MINIMUM OR CMAKE_POLICY_VERSION_MINIMUM VERSION_LESS 3.10)
    set(CMAKE_POLICY_VERSION_MINIMUM 3.10)
endif()

include(FetchContent)

set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
    glfw
    GIT_REPOSITORY https://github.com/glfw/glfw.git
    GIT_TAG 3.4
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(glfw)

FetchContent_Declare(
    glad
    GIT_REPOSITORY https://github.com/Dav1dde/glad.git
    GIT_TAG v2.0.8
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR cmake
)
FetchContent_MakeAvailable(glad)
glad_add_library(glad_gl_core_45 STATIC REPRODUCIBLE LOADER API gl:core=4.5)

FetchContent_Declare(
    glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git
    GIT_TAG 1.0.1
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(glm)

FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.90.4
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(imgui)

add_library(imgui_lib STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/misc/cpp/imgui_stdlib.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
)
target_include_directories(imgui_lib PUBLIC
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
)
target_link_libraries(imgui_lib PUBLIC glfw)
add_library(imgui ALIAS imgui_lib)

FetchContent_Declare(
    imgradienthdr
    GIT_REPOSITORY https://github.com/effekseer/ImGradientHDR.git
    GIT_TAG caf3c488d37f81a572d9674a059b5fe01d605c8d
    GIT_SHALLOW TRUE
)
set(IMGRADIENTHDR_BUILD_EXAMPLE OFF CACHE BOOL "" FORCE)
set(IMGRADIENTHDR_BUILD_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(imgradienthdr)

# Keep the widget and all consumers on the same larger marker capacity.
set(OSWALD_GRADIENT_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated/imgradienthdr")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
             "${imgradienthdr_SOURCE_DIR}/src/ImGradientHDR.h")
file(READ "${imgradienthdr_SOURCE_DIR}/src/ImGradientHDR.h" OSWALD_GRADIENT_HEADER)
string(REPLACE "const int32_t MarkerMax = 8;" "const int32_t MarkerMax = 64;"
       OSWALD_GRADIENT_HEADER_EXPANDED "${OSWALD_GRADIENT_HEADER}")
if(OSWALD_GRADIENT_HEADER_EXPANDED STREQUAL OSWALD_GRADIENT_HEADER)
    message(FATAL_ERROR "Could not update the ImGradientHDR marker capacity.")
endif()
file(CONFIGURE OUTPUT "${OSWALD_GRADIENT_DIR}/ImGradientHDR.h"
     CONTENT "${OSWALD_GRADIENT_HEADER_EXPANDED}" @ONLY)
configure_file("${imgradienthdr_SOURCE_DIR}/src/ImGradientHDR.cpp"
               "${OSWALD_GRADIENT_DIR}/ImGradientHDR.cpp" COPYONLY)
set_property(TARGET ImGradientHDR PROPERTY SOURCES "${OSWALD_GRADIENT_DIR}/ImGradientHDR.cpp")
set_property(TARGET ImGradientHDR PROPERTY INTERFACE_INCLUDE_DIRECTORIES "${OSWALD_GRADIENT_DIR}")

FetchContent_Declare(
    imgui_color_text_edit
    GIT_REPOSITORY https://github.com/BalazsJako/ImGuiColorTextEdit.git
    GIT_TAG ca2f9f1462e3b60e56351bc466acda448c5ea50d
)
FetchContent_MakeAvailable(imgui_color_text_edit)
add_library(imgui_color_text_edit_lib STATIC src/ImGuiColorTextEditCompat.cpp)
target_include_directories(imgui_color_text_edit_lib PUBLIC ${imgui_color_text_edit_SOURCE_DIR})
target_link_libraries(imgui_color_text_edit_lib PUBLIC imgui_lib)

FetchContent_Declare(
    imcurve
    GIT_REPOSITORY https://github.com/jsoulier/imcurve.git
    # The next revision uses the newer ImGui AddPolyline argument order.
    GIT_TAG fb2fc9b745091301f29a1aff2eb03c581858c483
    GIT_SUBMODULES ""
)
FetchContent_MakeAvailable(imcurve)

FetchContent_Declare(
    qhull
    GIT_REPOSITORY https://github.com/qhull/qhull.git
    GIT_TAG v8.0.2
    GIT_SHALLOW TRUE
)
function(oswald_fetch_qhull)
    FetchContent_MakeAvailable(qhull)
    # Only build linked Qhull targets, not its tools or pre-C++20 C++ wrapper.
    set_property(DIRECTORY "${qhull_SOURCE_DIR}" PROPERTY EXCLUDE_FROM_ALL TRUE)
    target_include_directories(qhullstatic_r INTERFACE "$<BUILD_INTERFACE:${qhull_SOURCE_DIR}/src>")
endfunction()
oswald_fetch_qhull()

set(NANOFLANN_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(NANOFLANN_BUILD_TESTS OFF CACHE BOOL "" FORCE)
# Qhull owns the uninstall target; nanoflann attaches its own cleanup to it.
set(MASTER_PROJECT_HAS_TARGET_UNINSTALL ON CACHE BOOL "" FORCE)
FetchContent_Declare(
    nanoflann
    GIT_REPOSITORY https://github.com/jlblancoc/nanoflann.git
    GIT_TAG v1.5.5
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(nanoflann)

FetchContent_Declare(
    stb
    GIT_REPOSITORY https://github.com/nothings/stb.git
    GIT_TAG 4e9b368bfc071e97206ea5c6adba68dd0cbf8897
)
FetchContent_MakeAvailable(stb)

# Upstream's example CMakeLists builds an SDL application, not a reusable library.
FetchContent_Declare(
    imfiledialog_pinned
    GIT_REPOSITORY https://github.com/dfranx/ImFileDialog.git
    GIT_TAG 0a74b0566e556b1a1f2fa0998cc4309e66f5d36c
    SOURCE_SUBDIR no-cmake
    PATCH_COMMAND git apply "${CMAKE_CURRENT_SOURCE_DIR}/cmake/imfiledialog-imgui-includes.patch"
)
FetchContent_MakeAvailable(imfiledialog_pinned)
add_library(imfiledialog_lib STATIC "${imfiledialog_pinned_SOURCE_DIR}/ImFileDialog.cpp")
target_include_directories(imfiledialog_lib SYSTEM PUBLIC "${imfiledialog_pinned_SOURCE_DIR}")
target_include_directories(imfiledialog_lib PRIVATE "${stb_SOURCE_DIR}")
target_link_libraries(imfiledialog_lib PUBLIC imgui_lib PRIVATE Threads::Threads)
if(WIN32)
    target_link_libraries(imfiledialog_lib PRIVATE shell32 user32 gdi32 advapi32)
endif()
# Upstream assumes path::u8string() returns std::string, as it does before C++20.
set_target_properties(imfiledialog_lib PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
# Keep its stb_image implementation private to avoid colliding with oswald_model.
target_compile_definitions(imfiledialog_lib PRIVATE STB_IMAGE_STATIC)

set(FASTNOISE2_TOOLS OFF CACHE BOOL "" FORCE)
set(FASTNOISE2_TESTS OFF CACHE BOOL "" FORCE)
set(FASTNOISE2_UTILITY OFF CACHE BOOL "" FORCE)
set(FASTNOISE2_STRICT_FP ON CACHE BOOL "" FORCE)
FetchContent_Declare(
    FastNoise2
    GIT_REPOSITORY https://github.com/Auburn/FastNoise2.git
    GIT_TAG v1.1.1
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(FastNoise2)

# exprtk is a single header; SOURCE_SUBDIR points at a directory without a
# CMakeLists.txt so only the sources are fetched.
FetchContent_Declare(
    exprtk
    GIT_REPOSITORY https://github.com/ArashPartow/exprtk.git
    GIT_TAG 0.0.3
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR no-cmake
)
FetchContent_MakeAvailable(exprtk)
add_library(exprtk INTERFACE)
target_include_directories(exprtk SYSTEM INTERFACE "${exprtk_SOURCE_DIR}")

# toml++ parses brush script and application configuration files.
FetchContent_Declare(
    tomlplusplus
    GIT_REPOSITORY https://github.com/marzer/tomlplusplus.git
    GIT_TAG v3.4.0
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR no-cmake
)
FetchContent_MakeAvailable(tomlplusplus)
add_library(tomlplusplus_header INTERFACE)
target_include_directories(tomlplusplus_header SYSTEM INTERFACE "${tomlplusplus_SOURCE_DIR}/include")

add_library(oswald_config STATIC src/ApplicationConfig.cpp)
target_include_directories(oswald_config PUBLIC include)
target_link_libraries(oswald_config PRIVATE tomlplusplus_header)

find_package(OpenGL REQUIRED)
find_package(Threads REQUIRED)
find_package(TIFF REQUIRED)
find_package(PNG REQUIRED)

add_library(oswald_model STATIC src/Layer.cpp src/ColorMap.cpp src/SphericalGrid.cpp src/DensityMap.cpp src/ProjectFile.cpp src/ElevationRaster.cpp src/BrushTool.cpp src/StampProjection.cpp src/StampRaster.cpp
    src/SelectionTool.cpp src/EditBuffer.cpp src/Filter.cpp src/Noise.cpp)
target_include_directories(oswald_model PUBLIC include)
target_include_directories(oswald_model PRIVATE "${stb_SOURCE_DIR}")
target_link_libraries(oswald_model PUBLIC glm::glm nanoflann::nanoflann imcurve::imcurve PRIVATE qhullstatic_r TIFF::TIFF PNG::PNG FastNoise Threads::Threads)

# exprtk is only included by ScriptEngine.cpp, keeping its compile cost in one unit.
add_library(oswald_scripting STATIC src/ScriptEngine.cpp src/ScriptedBrushTool.cpp
    src/BrushScriptFile.cpp)
target_include_directories(oswald_scripting PUBLIC include)
target_link_libraries(oswald_scripting PUBLIC oswald_model PRIVATE exprtk tomlplusplus_header)
if(MSVC)
    target_compile_options(oswald_scripting PRIVATE /bigobj)
elseif(MINGW)
    target_compile_options(oswald_scripting PRIVATE -Wa,-mbig-obj)
endif()

add_library(oswald_controller STATIC src/CameraController.cpp)
target_include_directories(oswald_controller PUBLIC include)
target_link_libraries(oswald_controller PUBLIC glm::glm)

add_library(oswald_operations STATIC src/OperationsService.cpp)
target_include_directories(oswald_operations PUBLIC include)
target_link_libraries(oswald_operations PUBLIC oswald_model oswald_view)

add_library(oswald_view STATIC src/GlobeRenderer.cpp src/ComputeContext.cpp)
target_include_directories(oswald_view PUBLIC include "${OSWALD_GRADIENT_DIR}")
target_link_libraries(oswald_view PUBLIC oswald_model glad_gl_core_45)

add_library(oswald_graphics_startup STATIC src/GraphicsStartup.cpp)
target_include_directories(oswald_graphics_startup PUBLIC include)
target_compile_definitions(oswald_graphics_startup PRIVATE GLFW_INCLUDE_NONE)
target_link_libraries(oswald_graphics_startup PUBLIC glad_gl_core_45 glfw Threads::Threads)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    FetchContent_Declare(
        nlohmann_json
        GIT_REPOSITORY https://github.com/nlohmann/json.git
        GIT_TAG v3.11.3
        GIT_SHALLOW TRUE
    )
    set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(nlohmann_json)
    add_library(oswald_automation_transport STATIC
        src/AutomationTransport.cpp src/AutomationUnixTransport.cpp src/AutomationOwnership.cpp
        src/AutomationHandshake.cpp src/AutomationConnection.cpp src/AutomationWorker.cpp
        src/AutomationHost.cpp src/AutomationMutation.cpp src/AutomationNativeProcess.cpp
        src/AutomationRunLog.cpp src/AutomationManagedRunner.cpp)
    target_include_directories(oswald_automation_transport PUBLIC include)
    target_link_libraries(oswald_automation_transport PUBLIC oswald_operations oswald_config
        PRIVATE nlohmann_json::nlohmann_json oswald_scripting)
    add_executable(oswald_native_worker src/NativePreparationMain.cpp)
    target_link_libraries(oswald_native_worker PRIVATE oswald_automation_transport oswald_model oswald_view)
endif()

set(OSWALD_RESOURCE_DIR "${CMAKE_CURRENT_BINARY_DIR}/resources")
configure_file("${imgui_color_text_edit_SOURCE_DIR}/LICENSE"
               "${OSWALD_RESOURCE_DIR}/licenses/ImGuiColorTextEdit.txt" COPYONLY)
configure_file("${imgradienthdr_SOURCE_DIR}/LICENSE"
               "${OSWALD_RESOURCE_DIR}/licenses/ImGradientHDR.txt" COPYONLY)
configure_file("${imfiledialog_pinned_SOURCE_DIR}/LICENSE"
               "${OSWALD_RESOURCE_DIR}/licenses/ImFileDialog.txt" COPYONLY)
foreach(license ImGuiColorTextEdit ImGradientHDR ImFileDialog)
    configure_file("${OSWALD_RESOURCE_DIR}/licenses/${license}.txt"
                   "${OSWALD_RESOURCE_DIR}/assets/licenses/${license}.txt" COPYONLY)
endforeach()
foreach(resource shaders/globe.vert shaders/globe_vertex_only.vert shaders/globe.geom shaders/globe.frag shaders/wire.vert
                 shaders/wire.geom shaders/wire.frag shaders/elevation.comp shaders/terrain_normals.comp)
    configure_file("${resource}" "${OSWALD_RESOURCE_DIR}/${resource}" COPYONLY)
    configure_file("${resource}" "${OSWALD_RESOURCE_DIR}/assets/${resource}" COPYONLY)
endforeach()
file(MAKE_DIRECTORY "${OSWALD_RESOURCE_DIR}/shaders/compute")
foreach(resource shaders/compute/terrain.comp shaders/compute/selection.comp
                 shaders/compute/histogram.comp shaders/compute/glacial.comp
                 shaders/compute/raster_sample.comp shaders/compute/raster_export.comp
                 shaders/compute/noise.glsl)
    configure_file("${resource}" "${OSWALD_RESOURCE_DIR}/${resource}" COPYONLY)
    configure_file("${resource}" "${OSWALD_RESOURCE_DIR}/assets/${resource}" COPYONLY)
endforeach()
file(GLOB OSWALD_COLORMAP_FILES CONFIGURE_DEPENDS
     "${CMAKE_CURRENT_SOURCE_DIR}/assets/colormaps/*.map")
foreach(colormap IN LISTS OSWALD_COLORMAP_FILES)
    get_filename_component(colormap_name "${colormap}" NAME)
    configure_file("${colormap}" "${OSWALD_RESOURCE_DIR}/assets/colormaps/${colormap_name}"
                   COPYONLY)
endforeach()

file(GLOB OSWALD_BRUSH_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/assets/brushes/*.toml")
foreach(brush IN LISTS OSWALD_BRUSH_FILES)
    get_filename_component(brush_name "${brush}" NAME)
    configure_file("${brush}" "${OSWALD_RESOURCE_DIR}/assets/brushes/${brush_name}" COPYONLY)
endforeach()

file(MAKE_DIRECTORY "${OSWALD_RESOURCE_DIR}/assets/help")
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/assets/help/about.txt"
               "${OSWALD_RESOURCE_DIR}/assets/help/about.txt" COPYONLY)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/assets/images/splash.png")
    file(MAKE_DIRECTORY "${OSWALD_RESOURCE_DIR}/assets/images")
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/assets/images/splash.png"
                   "${OSWALD_RESOURCE_DIR}/assets/images/splash.png" COPYONLY)
endif()

foreach(resource python/managed_setup.py python/pyproject.toml python/README.md
                 python/oswald/__init__.py python/oswald/_transport.py
                 python/oswald/client.py python/oswald/errors.py python/oswald/types.py
                 python/oswald/py.typed)
    configure_file("${resource}" "${OSWALD_RESOURCE_DIR}/${resource}" COPYONLY)
    configure_file("${resource}" "${OSWALD_RESOURCE_DIR}/assets/${resource}" COPYONLY)
endforeach()

add_executable(oswald_gis src/main.cpp src/FileDialogTextures.cpp src/UIManager.cpp src/ViewportControls.cpp src/PlanetDialog.cpp src/RasterFileBrowser.cpp
    src/MemoryStatusBar.cpp)
target_include_directories(oswald_gis PRIVATE "${OSWALD_GRADIENT_DIR}")
target_include_directories(oswald_gis PRIVATE "${stb_SOURCE_DIR}")
target_link_libraries(oswald_gis PRIVATE imgui_color_text_edit_lib imfiledialog_lib)
target_compile_definitions(oswald_gis PRIVATE
    GLFW_INCLUDE_NONE
    OSWALD_CONFIG_FILE="${CMAKE_CURRENT_SOURCE_DIR}/assets/oswald.toml"
)
target_link_libraries(oswald_gis PRIVATE
    oswald_graphics_startup
    oswald_view
    oswald_model
    oswald_operations
    oswald_scripting
    oswald_controller
    oswald_config
    glfw
    glad_gl_core_45
    glm::glm
    imgui_lib
    ImGradientHDR::ImGradientHDR
    nanoflann::nanoflann
    OpenGL::GL
    Threads::Threads
)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_dependencies(oswald_gis oswald_native_worker)
    target_link_libraries(oswald_gis PRIVATE oswald_automation_transport)
    target_compile_definitions(oswald_gis PRIVATE OSWALD_AUTOMATION_HOST)
endif()

include(CTest)
add_executable(compute_benchmarks tests/ComputeBenchmarks.cpp)
target_link_libraries(compute_benchmarks PRIVATE oswald_model oswald_scripting)
target_compile_definitions(compute_benchmarks PRIVATE
    OSWALD_BENCHMARK_COLORMAP="${CMAKE_CURRENT_SOURCE_DIR}/assets/colormaps/default.map")
if(BUILD_TESTING)
    find_package(Threads REQUIRED)
    add_executable(application_config_tests tests/ApplicationConfigTests.cpp)
    target_link_libraries(application_config_tests PRIVATE oswald_config)
    target_compile_definitions(application_config_tests PRIVATE
        OSWALD_CONFIG_FILE="${CMAKE_CURRENT_SOURCE_DIR}/assets/oswald.toml"
        OSWALD_RESOURCE_DIR="${OSWALD_RESOURCE_DIR}")
    add_test(NAME application_config COMMAND application_config_tests)
    set_tests_properties(application_config PROPERTIES LABELS cpu TIMEOUT 30)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_executable(automation_run_log_tests tests/AutomationRunLogTests.cpp)
        target_link_libraries(automation_run_log_tests PRIVATE oswald_automation_transport)
        add_test(NAME automation_run_log COMMAND automation_run_log_tests)
        set_tests_properties(automation_run_log PROPERTIES LABELS "cpu;automation" TIMEOUT 30)
        add_executable(automation_native_process_tests tests/AutomationNativeProcessTests.cpp)
        target_link_libraries(automation_native_process_tests PRIVATE oswald_automation_transport
            oswald_scripting)
        target_compile_definitions(automation_native_process_tests PRIVATE
            OSWALD_NATIVE_WORKER="$<TARGET_FILE:oswald_native_worker>")
        add_dependencies(automation_native_process_tests oswald_native_worker)
        add_test(NAME automation_native_process COMMAND automation_native_process_tests)
        set_tests_properties(automation_native_process PROPERTIES LABELS "cpu;automation" TIMEOUT 120)
        add_executable(automation_worker_fixture tests/AutomationWorkerFixture.cpp)
        target_link_libraries(automation_worker_fixture PRIVATE oswald_automation_transport)
        add_executable(automation_mutation_tests tests/AutomationMutationTests.cpp)
        target_link_libraries(automation_mutation_tests PRIVATE oswald_automation_transport oswald_controller
            glfw nlohmann_json::nlohmann_json)
        target_compile_definitions(automation_mutation_tests PRIVATE GLFW_INCLUDE_NONE
            OSWALD_NATIVE_WORKER="$<TARGET_FILE:oswald_native_worker>"
            OSWALD_WORKER_FIXTURE="$<TARGET_FILE:automation_worker_fixture>"
            OSWALD_RESOURCE_DIR="${OSWALD_RESOURCE_DIR}"
            OSWALD_MAPPER_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/AutomationMapperFixture.py")
        add_dependencies(automation_mutation_tests oswald_native_worker automation_worker_fixture)
        add_test(NAME automation_mutations COMMAND automation_mutation_tests)
        set_tests_properties(automation_mutations PROPERTIES LABELS "gpu;automation" TIMEOUT 120)
        add_executable(automation_transport_tests tests/AutomationTransportTests.cpp)
        target_link_libraries(automation_transport_tests PRIVATE oswald_automation_transport)
        add_test(NAME automation_transport COMMAND automation_transport_tests)
        set_tests_properties(automation_transport PROPERTIES LABELS "cpu;automation" TIMEOUT 30)
        add_executable(automation_handshake_tests tests/AutomationHandshakeTests.cpp)
        target_link_libraries(automation_handshake_tests PRIVATE oswald_automation_transport nlohmann_json::nlohmann_json)
        add_test(NAME automation_handshake COMMAND automation_handshake_tests)
        set_tests_properties(automation_handshake PROPERTIES LABELS "cpu;automation" TIMEOUT 30)
        add_executable(automation_query_tests tests/AutomationQueryTests.cpp)
        target_link_libraries(automation_query_tests PRIVATE oswald_automation_transport
            oswald_operations glfw nlohmann_json::nlohmann_json)
        target_compile_definitions(automation_query_tests PRIVATE GLFW_INCLUDE_NONE
            OSWALD_RESOURCE_DIR="${OSWALD_RESOURCE_DIR}")
        add_test(NAME automation_queries COMMAND automation_query_tests)
        set_tests_properties(automation_queries PROPERTIES LABELS "gpu;automation" TIMEOUT 60)
    endif()
    add_executable(globe_shader_equivalence tests/GlobeShaderEquivalence.cpp)
    target_link_libraries(globe_shader_equivalence PRIVATE oswald_view glfw)
    target_compile_definitions(globe_shader_equivalence PRIVATE GLFW_INCLUDE_NONE
        OSWALD_RESOURCE_DIR="${OSWALD_RESOURCE_DIR}")
    add_test(NAME globe_shader_equivalence COMMAND globe_shader_equivalence)
    set_tests_properties(globe_shader_equivalence PROPERTIES LABELS gpu TIMEOUT 120)
    add_executable(globe_render_profile tests/GlobeRenderProfile.cpp)
    target_link_libraries(globe_render_profile PRIVATE oswald_view glfw Threads::Threads)
    target_compile_definitions(globe_render_profile PRIVATE
        GLFW_INCLUDE_NONE OSWALD_RESOURCE_DIR="${OSWALD_RESOURCE_DIR}")
    add_test(NAME globe_render_profile_smoke COMMAND globe_render_profile
        --vertices 1000 --warmup 1 --frames 10 --repetitions 1)
    set_tests_properties(globe_render_profile_smoke PROPERTIES LABELS gpu TIMEOUT 120)
    if(UNIX)
        add_test(NAME globe_render_profile_output
            COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_globe_render_profile.sh"
                    $<TARGET_FILE:globe_render_profile>)
        set_tests_properties(globe_render_profile_output PROPERTIES LABELS gpu TIMEOUT 120)
    endif()

    add_executable(cursor_latency_profile tests/CursorLatencyProfile.cpp src/UIManager.cpp
        src/ViewportControls.cpp src/PlanetDialog.cpp src/RasterFileBrowser.cpp src/MemoryStatusBar.cpp)
    target_include_directories(cursor_latency_profile PRIVATE src "${OSWALD_GRADIENT_DIR}" "${stb_SOURCE_DIR}")
    target_link_libraries(cursor_latency_profile PRIVATE
        oswald_graphics_startup oswald_view oswald_operations oswald_scripting oswald_controller oswald_config imgui_lib imgui_color_text_edit_lib imfiledialog_lib ImGradientHDR::ImGradientHDR glfw Threads::Threads)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_link_libraries(cursor_latency_profile PRIVATE oswald_automation_transport)
    endif()
    target_compile_definitions(cursor_latency_profile PRIVATE
        GLFW_INCLUDE_NONE
        OSWALD_BRUSH_SCRIPT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets/brushes"
        OSWALD_RESOURCE_DIR="${OSWALD_RESOURCE_DIR}")
    add_executable(graphics_startup_tests tests/GraphicsStartupTests.cpp)
    target_compile_definitions(graphics_startup_tests PRIVATE GLFW_INCLUDE_NONE)
    target_link_libraries(graphics_startup_tests PRIVATE oswald_graphics_startup)
    add_test(NAME graphics_startup COMMAND graphics_startup_tests)
    set_tests_properties(graphics_startup PROPERTIES LABELS gpu TIMEOUT 60)
    find_file(OSWALD_MESA_EGL_VENDOR 50_mesa.json
        PATHS /usr/share/glvnd/egl_vendor.d /etc/glvnd/egl_vendor.d NO_DEFAULT_PATH)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND OSWALD_MESA_EGL_VENDOR)
        add_test(NAME graphics_startup_software COMMAND graphics_startup_tests --expect-software)
        set_tests_properties(graphics_startup_software PROPERTIES LABELS gpu TIMEOUT 60
            ENVIRONMENT "LIBGL_ALWAYS_SOFTWARE=1;__EGL_VENDOR_LIBRARY_FILENAMES=${OSWALD_MESA_EGL_VENDOR}")
    endif()
    foreach(profile_scenario hover brush-hover paint selection)
        set(profile_test "cursor_profile_${profile_scenario}_cpu")
        add_test(NAME "${profile_test}" COMMAND cursor_latency_profile
            --vertices 10000 --scenario "${profile_scenario}" --backend cpu
            --warmup 6 --frames 10)
        set_tests_properties("${profile_test}" PROPERTIES LABELS gpu TIMEOUT 120)
    endforeach()
    add_test(NAME cursor_profile_wireframe COMMAND cursor_latency_profile
        --vertices 10000 --scenario hover --wireframe --warmup 6 --frames 10)
    set_tests_properties(cursor_profile_wireframe PROPERTIES LABELS gpu TIMEOUT 120)
    add_test(NAME cursor_profile_suite COMMAND cursor_latency_profile
        --vertices 10000 --suite --warmup 6 --frames 10)
    set_tests_properties(cursor_profile_suite PROPERTIES LABELS gpu TIMEOUT 180)
    if(UNIX)
        add_test(NAME cursor_profile_shader_comparison
            COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_globe_shader_profile.sh"
                    $<TARGET_FILE:cursor_latency_profile>)
        set_tests_properties(cursor_profile_shader_comparison PROPERTIES LABELS gpu TIMEOUT 120)
        foreach(hover_projection globe map)
            add_test(NAME "cursor_profile_hover_detail_${hover_projection}"
                COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_hover_profile.sh"
                        $<TARGET_FILE:cursor_latency_profile> "${hover_projection}")
            set_tests_properties("cursor_profile_hover_detail_${hover_projection}"
                PROPERTIES LABELS gpu TIMEOUT 120
                WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
        endforeach()
        add_test(NAME cursor_profile_pacing_output
            COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_pacing_profile.sh"
                    $<TARGET_FILE:cursor_latency_profile>)
        set_tests_properties(cursor_profile_pacing_output PROPERTIES LABELS gpu TIMEOUT 120)
        add_test(NAME cursor_profile_hover_cost_output
            COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_hover_cost_profile.sh"
                    $<TARGET_FILE:cursor_latency_profile>)
        set_tests_properties(cursor_profile_hover_cost_output PROPERTIES LABELS gpu TIMEOUT 120)
        add_test(NAME cursor_profile_stroke_output
            COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_stroke_profile.sh"
                    $<TARGET_FILE:cursor_latency_profile>)
        set_tests_properties(cursor_profile_stroke_output PROPERTIES LABELS gpu TIMEOUT 120)
        add_test(NAME cursor_profile_brush_output
            COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_brush_profile.sh"
                    $<TARGET_FILE:cursor_latency_profile>)
        set_tests_properties(cursor_profile_brush_output PROPERTIES LABELS gpu TIMEOUT 120)
    endif()

    foreach(benchmark_case grid_generation lloyd_generation regrid refine coarsen
            precipiton thermal grooving scour glacial incise fill_basins fill fill_raise
            fill_minimum fill_maximum absolute_noise select_value select_radius select_clear
            select_invert select_polygon histogram
            export_data export_image import_raster simplex value_noise ridge_noise
            spectral_noise gaussian scripted clamp hover)
        add_test(NAME "benchmark_${benchmark_case}" COMMAND compute_benchmarks
                 --vertices 1000 --case "${benchmark_case}")
        set_tests_properties("benchmark_${benchmark_case}" PROPERTIES
            LABELS benchmark_smoke TIMEOUT 120
            PASS_REGULAR_EXPRESSION "${benchmark_case},1000,0,[0-9.eE+-]+,[0-9.eE+-]+")
    endforeach()
    add_test(NAME benchmark_grouped COMMAND compute_benchmarks --vertices 1000
             --case fill --case precipiton --case fill_raise --iterations 2)
    set_tests_properties(benchmark_grouped PROPERTIES LABELS benchmark_smoke TIMEOUT 120
        PASS_REGULAR_EXPRESSION "fill_raise,1000,1,[0-9.eE+-]+,[0-9.eE+-]+")
    add_executable(spherical_grid_tests tests/SphericalGridTests.cpp)
    target_link_libraries(spherical_grid_tests PRIVATE oswald_model Threads::Threads)
    add_test(NAME spherical_grid COMMAND spherical_grid_tests)
    add_test(NAME spherical_grid_scale COMMAND spherical_grid_tests --scale)
    set_tests_properties(spherical_grid_scale PROPERTIES LABELS scale TIMEOUT 180)

    add_executable(camera_controller_tests tests/CameraControllerTests.cpp)
    target_link_libraries(camera_controller_tests PRIVATE oswald_controller)
    add_test(NAME camera_controller COMMAND camera_controller_tests)

    add_executable(elevation_raster_tests tests/ElevationRasterTests.cpp)
    target_include_directories(elevation_raster_tests PRIVATE "${stb_SOURCE_DIR}")
    target_link_libraries(elevation_raster_tests PRIVATE oswald_model TIFF::TIFF)
    add_test(NAME elevation_raster COMMAND elevation_raster_tests)

    add_executable(brush_tool_tests tests/BrushToolTests.cpp)
    target_link_libraries(brush_tool_tests PRIVATE oswald_model)
    add_test(NAME brush_tool COMMAND brush_tool_tests)
    add_executable(stamp_projection_tests tests/StampProjectionTests.cpp)
    target_link_libraries(stamp_projection_tests PRIVATE oswald_model)
    add_test(NAME stamp_projection COMMAND stamp_projection_tests)
    add_executable(edit_buffer_tests tests/EditBufferTests.cpp)
    target_link_libraries(edit_buffer_tests PRIVATE oswald_model)
    add_test(NAME edit_buffer COMMAND edit_buffer_tests)
    add_executable(stamp_raster_tests tests/StampRasterTests.cpp)
    target_link_libraries(stamp_raster_tests PRIVATE oswald_model TIFF::TIFF)
    add_test(NAME stamp_raster COMMAND stamp_raster_tests)

    add_executable(noise_tests tests/NoiseTests.cpp)
    target_link_libraries(noise_tests PRIVATE oswald_model FastNoise Threads::Threads)
    add_test(NAME noise COMMAND noise_tests)

    add_executable(script_engine_tests tests/ScriptEngineTests.cpp)
    target_link_libraries(script_engine_tests PRIVATE oswald_scripting)
    add_test(NAME script_engine COMMAND script_engine_tests)

    add_executable(scripted_brush_tool_tests tests/ScriptedBrushToolTests.cpp)
    target_link_libraries(scripted_brush_tool_tests PRIVATE oswald_scripting)
    target_compile_definitions(scripted_brush_tool_tests PRIVATE
        OSWALD_BRUSH_SCRIPT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets/brushes")
    add_test(NAME scripted_brush_tool COMMAND scripted_brush_tool_tests)

    add_executable(brush_script_file_tests tests/BrushScriptFileTests.cpp)
    target_link_libraries(brush_script_file_tests PRIVATE oswald_scripting)
    target_compile_definitions(brush_script_file_tests PRIVATE
        OSWALD_BRUSH_SCRIPT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets/brushes")
    add_test(NAME brush_script_file COMMAND brush_script_file_tests)

    add_executable(selection_tool_tests tests/SelectionToolTests.cpp)
    target_link_libraries(selection_tool_tests PRIVATE oswald_model)
    add_test(NAME selection_tool COMMAND selection_tool_tests)

    add_executable(filter_tests tests/FilterTests.cpp)
    target_link_libraries(filter_tests PRIVATE oswald_model)
    add_test(NAME filter COMMAND filter_tests)

    add_executable(layer_tests tests/LayerTests.cpp)
    target_link_libraries(layer_tests PRIVATE oswald_model)
    add_test(NAME layer COMMAND layer_tests)

    add_executable(project_file_tests tests/ProjectFileTests.cpp)
    target_link_libraries(project_file_tests PRIVATE oswald_model)
    add_test(NAME project_file COMMAND project_file_tests)

    add_executable(raster_file_browser_tests tests/RasterFileBrowserTests.cpp src/RasterFileBrowser.cpp)
    target_include_directories(raster_file_browser_tests PRIVATE include)
    add_test(NAME raster_file_browser COMMAND raster_file_browser_tests)

    add_executable(undo_stack_tests tests/UndoStackTests.cpp)
    target_include_directories(undo_stack_tests PRIVATE include)
    add_test(NAME undo_stack COMMAND undo_stack_tests)

    add_executable(ui_manager_tests tests/UIManagerTests.cpp src/FileDialogTextures.cpp src/UIManager.cpp src/ViewportControls.cpp
        src/PlanetDialog.cpp src/RasterFileBrowser.cpp src/MemoryStatusBar.cpp)
    target_include_directories(ui_manager_tests PRIVATE src "${OSWALD_GRADIENT_DIR}" "${stb_SOURCE_DIR}")
    target_link_libraries(ui_manager_tests PRIVATE oswald_view oswald_operations oswald_scripting oswald_controller oswald_config imgui_lib imgui_color_text_edit_lib imfiledialog_lib ImGradientHDR::ImGradientHDR glfw Threads::Threads)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_link_libraries(ui_manager_tests PRIVATE oswald_automation_transport)
    endif()
    target_compile_definitions(ui_manager_tests PRIVATE
        GLFW_INCLUDE_NONE
        OSWALD_BRUSH_SCRIPT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets/brushes"
        OSWALD_RESOURCE_DIR="${OSWALD_RESOURCE_DIR}"
    )
    add_test(NAME raster_file_dialog COMMAND ui_manager_tests)
    set_tests_properties(raster_file_dialog PROPERTIES LABELS gpu TIMEOUT 60)
    add_test(NAME colourmap_stop_capacity COMMAND ui_manager_tests --colourmap-stops)
    set_tests_properties(colourmap_stop_capacity PROPERTIES LABELS gpu TIMEOUT 30)
    add_test(NAME graticule_label_layering COMMAND ui_manager_tests --graticule-labels)
    set_tests_properties(graticule_label_layering PROPERTIES LABELS cpu TIMEOUT 30)
    add_test(NAME graticule_label_settings COMMAND ui_manager_tests --graticule-label-settings)
    set_tests_properties(graticule_label_settings PROPERTIES LABELS cpu TIMEOUT 30)
    add_test(NAME raster_file_dialog_opengl COMMAND ui_manager_tests --raster-dialog-gl)
    set_tests_properties(raster_file_dialog_opengl PROPERTIES LABELS gpu TIMEOUT 60)
    add_test(NAME raster_file_dialog_opengl_gpu_import COMMAND ui_manager_tests --raster-dialog-gl-gpu)
    set_tests_properties(raster_file_dialog_opengl_gpu_import PROPERTIES LABELS gpu TIMEOUT 60)
    add_test(NAME automation_macro_setup_ui COMMAND ui_manager_tests --macro-setup)
    set_tests_properties(automation_macro_setup_ui PROPERTIES LABELS "cpu;automation" TIMEOUT 30)
    add_test(NAME path_picker_ui COMMAND ui_manager_tests --path-picker)
    set_tests_properties(path_picker_ui PROPERTIES LABELS cpu TIMEOUT 30)
    add_test(NAME automation_python_editor COMMAND ui_manager_tests --python-editor)
    set_tests_properties(automation_python_editor PROPERTIES LABELS "cpu;automation" TIMEOUT 30)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_test(NAME automation_data_value_ui COMMAND ui_manager_tests --data-value)
        set_tests_properties(automation_data_value_ui PROPERTIES LABELS "gpu;automation" TIMEOUT 30)
    endif()
    add_test(NAME raster_stamp_ui COMMAND ui_manager_tests --raster-stamp)
    set_tests_properties(raster_stamp_ui PROPERTIES LABELS gpu TIMEOUT 120)
    add_test(NAME brush_scroll_ui COMMAND ui_manager_tests --brush-scroll)
    set_tests_properties(brush_scroll_ui PROPERTIES LABELS gpu TIMEOUT 120)
    add_test(NAME edit_buffer_drag_ui COMMAND ui_manager_tests --edit-buffer-drag)
    set_tests_properties(edit_buffer_drag_ui PROPERTIES LABELS gpu TIMEOUT 120)
    add_test(NAME affine_transform_ui COMMAND ui_manager_tests --affine-transforms)
    set_tests_properties(affine_transform_ui PROPERTIES LABELS gpu TIMEOUT 120)
    add_test(NAME no_data_editing_ui COMMAND ui_manager_tests --no-data-editing)
    set_tests_properties(no_data_editing_ui PROPERTIES LABELS gpu TIMEOUT 30)
    add_test(NAME operations_service_ui COMMAND ui_manager_tests --operations-service)
    set_tests_properties(operations_service_ui PROPERTIES LABELS "gpu;automation" TIMEOUT 60)
    add_test(NAME automation_ui_gate COMMAND ui_manager_tests --automation-gate)
    set_tests_properties(automation_ui_gate PROPERTIES LABELS "gpu;automation" TIMEOUT 60)
    add_test(NAME background_filters_ui COMMAND ui_manager_tests --background-filters)
    set_tests_properties(background_filters_ui PROPERTIES LABELS gpu TIMEOUT 60)
    add_test(NAME value_mapping_ui COMMAND ui_manager_tests --value-mapping)
    set_tests_properties(value_mapping_ui PROPERTIES LABELS gpu TIMEOUT 60)
    add_test(NAME background_brushes_ui COMMAND ui_manager_tests --background-brushes)
    set_tests_properties(background_brushes_ui PROPERTIES LABELS gpu TIMEOUT 60)
    add_test(NAME background_selection_ui COMMAND ui_manager_tests --background-selection)
    set_tests_properties(background_selection_ui PROPERTIES LABELS gpu TIMEOUT 60)
    add_test(NAME background_stamps_ui COMMAND ui_manager_tests --background-stamps)
    set_tests_properties(background_stamps_ui PROPERTIES LABELS gpu TIMEOUT 60)
    add_test(NAME background_paste_ui COMMAND ui_manager_tests --background-paste)
    set_tests_properties(background_paste_ui PROPERTIES LABELS gpu TIMEOUT 60)
    add_test(NAME background_gpu_ui COMMAND ui_manager_tests --background-gpu)
    set_tests_properties(background_gpu_ui PROPERTIES LABELS gpu TIMEOUT 60)
    add_test(NAME gpu_dialogs_ui COMMAND ui_manager_tests --gpu-dialogs)
    set_tests_properties(gpu_dialogs_ui PROPERTIES LABELS gpu TIMEOUT 90)
    add_test(NAME layer_export_ui COMMAND ui_manager_tests --layer-export)
    set_tests_properties(layer_export_ui PROPERTIES LABELS gpu TIMEOUT 60)
    add_test(NAME layer_borders_ui COMMAND ui_manager_tests --layer-borders)
    set_tests_properties(layer_borders_ui PROPERTIES LABELS gpu TIMEOUT 60)
    add_test(NAME layer_names_ui COMMAND ui_manager_tests --layer-names)
    set_tests_properties(layer_names_ui PROPERTIES LABELS gpu TIMEOUT 60)
    add_test(NAME layer_controls_ui COMMAND ui_manager_tests --layer-controls)
    set_tests_properties(layer_controls_ui PROPERTIES LABELS gpu TIMEOUT 60)
    add_test(NAME memory_status_bar COMMAND ui_manager_tests --memory-status-bar)
    set_tests_properties(memory_status_bar PROPERTIES LABELS gpu TIMEOUT 30)
    add_test(NAME planet_density COMMAND ui_manager_tests --planet-density)
    set_tests_properties(planet_density PROPERTIES LABELS gpu TIMEOUT 30)

    add_executable(globe_renderer_tests tests/GlobeRendererTests.cpp)
    target_link_libraries(globe_renderer_tests PRIVATE oswald_view oswald_scripting glfw)
    target_compile_definitions(globe_renderer_tests PRIVATE
        GLFW_INCLUDE_NONE
        OSWALD_BRUSH_SCRIPT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets/brushes"
        OSWALD_RESOURCE_DIR="${OSWALD_RESOURCE_DIR}"
    )
    add_test(NAME color_map COMMAND globe_renderer_tests)
    add_test(NAME globe_renderer COMMAND globe_renderer_tests --gpu)
    set_tests_properties(globe_renderer PROPERTIES LABELS gpu TIMEOUT 60)
    add_test(NAME hill_shading COMMAND globe_renderer_tests --hill_shading)
    set_tests_properties(hill_shading PROPERTIES LABELS gpu TIMEOUT 60)

    add_executable(glacial_link_probe tests/GlacialLinkProbe.cpp)
    target_link_libraries(glacial_link_probe PRIVATE glfw glad_gl_core_45 OpenGL::GL)
    target_compile_definitions(glacial_link_probe PRIVATE GLFW_INCLUDE_NONE
        OSWALD_GLACIAL_SHADER="${CMAKE_CURRENT_SOURCE_DIR}/shaders/compute/glacial.comp")
    add_test(NAME glacial_link_probe COMMAND glacial_link_probe)
    set_tests_properties(glacial_link_probe PROPERTIES LABELS gpu TIMEOUT 45)

    add_executable(automation_baseline_tests tests/AutomationBaselineTests.cpp)
    target_link_libraries(automation_baseline_tests PRIVATE oswald_model oswald_operations oswald_scripting)
    add_test(NAME automation_baseline_ui COMMAND automation_baseline_tests)
    set_tests_properties(automation_baseline_ui PROPERTIES LABELS "cpu;automation" TIMEOUT 60)
endif()

if(BUILD_TESTING)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME automation_python_client
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/AutomationPythonClientTests.py")
        set_tests_properties(automation_python_client PROPERTIES
            LABELS "cpu;automation;python"
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
            TIMEOUT 30)
        add_test(NAME automation_python_setup
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/AutomationPythonSetupTests.py")
        set_tests_properties(automation_python_setup PROPERTIES LABELS "cpu;automation;python" TIMEOUT 30)
    endif()
endif()

add_executable(automation_managed_runner_tests tests/AutomationManagedRunnerTests.cpp)
        target_link_libraries(automation_managed_runner_tests PRIVATE oswald_automation_transport)
        target_compile_definitions(automation_managed_runner_tests PRIVATE
            OSWALD_PYTHON_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/managed_runner_fixture.py")
        add_test(NAME automation_managed_runner COMMAND automation_managed_runner_tests)
        set_tests_properties(automation_managed_runner PROPERTIES LABELS "cpu;automation" TIMEOUT 30)
