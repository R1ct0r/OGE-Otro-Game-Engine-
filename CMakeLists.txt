cmake_minimum_required(VERSION 3.24)
project(OGE VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Static MSVC runtime (/MT) across all libraries and executables so exported games
# run on any Windows PC without requiring VC++ Redistributable DLLs.
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    set(USE_MSVC_RUNTIME_LIBRARY_DLL OFF CACHE BOOL "" FORCE)
    set(USE_STATIC_MSVC_RUNTIME_LIBRARY ON CACHE BOOL "" FORCE)
else()
    set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)
endif()

# Disable unnecessary GLFW targets for fast, clean builds
set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)

add_subdirectory(third_party/glfw)

# JoltPhysics configuration matching OGE's MSVC runtime and compiler settings
set(ENABLE_ALL_WARNINGS OFF CACHE BOOL "" FORCE)
set(OVERRIDE_CXX_FLAGS OFF CACHE BOOL "" FORCE)
set(CPP_EXCEPTIONS_ENABLED ON CACHE BOOL "" FORCE)
set(CPP_RTTI_ENABLED ON CACHE BOOL "" FORCE)
set(INTERPROCEDURAL_OPTIMIZATION OFF CACHE BOOL "" FORCE)
set(FLOATING_POINT_EXCEPTIONS_ENABLED OFF CACHE BOOL "" FORCE)
set(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "" FORCE)
set(PROFILER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "" FORCE)
set(ENABLE_OBJECT_STREAM OFF CACHE BOOL "" FORCE)
set(ENABLE_INSTALL OFF CACHE BOOL "" FORCE)

add_subdirectory(third_party/joltphysics/Build)

# GLM (header-only)
add_library(glm INTERFACE)
target_include_directories(glm INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/glm")

# Dear ImGui
set(IMGUI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui")
add_library(imgui STATIC
    "${IMGUI_DIR}/imgui.cpp"
    "${IMGUI_DIR}/imgui_draw.cpp"
    "${IMGUI_DIR}/imgui_tables.cpp"
    "${IMGUI_DIR}/imgui_widgets.cpp"
    "${IMGUI_DIR}/backends/imgui_impl_glfw.cpp"
    "${IMGUI_DIR}/backends/imgui_impl_opengl3.cpp"
)
target_include_directories(imgui PUBLIC
    "${IMGUI_DIR}"
    "${IMGUI_DIR}/backends"
)
target_link_libraries(imgui PUBLIC glfw)

# OpenGL
find_package(OpenGL REQUIRED)

# Reusable Engine Core (shared by OGE Editor and standalone exported games)
add_library(OGE_Core STATIC
    src/core/gl_loader.hpp
    src/core/gl_loader.cpp
    src/core/units.hpp
    src/scene/camera.hpp
    src/scene/camera.cpp
    src/scene/scene.hpp
    src/scene/oge_format.hpp
    src/scene/oge_format.cpp
    src/scene/demo_scene.hpp
    src/scene/demo_scene.cpp
    src/animation/scene_evaluator.hpp
    src/animation/scene_evaluator.cpp
    src/character/character_data.hpp
    src/character/fbx_importer.hpp
    src/character/fbx_importer.cpp
    src/character/als_animator.hpp
    src/character/als_animator.cpp
    src/material/texture_manager.hpp
    src/material/texture_manager.cpp
    src/material/ogre_material.hpp
    src/material/ogre_material.cpp
    src/material/light_baker.hpp
    src/material/light_baker.cpp
    src/physics/physics_world.hpp
    src/physics/physics_world.cpp
    src/physics/fego_fluid.hpp
    src/physics/fego_fluid.cpp
    src/environment/env_systems.hpp
    src/environment/env_systems.cpp
    src/audio/audio_engine.hpp
    src/audio/audio_engine.cpp
    src/render/shader.hpp
    src/render/shader.cpp
    src/render/renderer.hpp
    src/render/renderer.cpp
    src/runtime/game_pack.hpp
    src/runtime/game_pack.cpp
    src/runtime/game_runner.hpp
    src/runtime/game_runner.cpp
)

target_include_directories(OGE_Core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/tinyexr"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniaudio"
)

target_link_libraries(OGE_Core PUBLIC
    glfw
    glm
    Jolt
    OpenGL::GL
    $<$<PLATFORM_ID:Windows>:winmm>
    $<$<PLATFORM_ID:Windows>:ole32>
)

# Standalone Game Runtime template (and static runtime_main.obj for MSVC game export)
add_executable(OGE_GameRuntime
    src/runtime/runtime_main.cpp
)
target_link_libraries(OGE_GameRuntime PRIVATE
    OGE_Core
)
set_target_properties(OGE_GameRuntime PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)
if(MSVC)
    target_compile_options(OGE_Core PRIVATE /W4 /utf-8)
    target_compile_options(OGE_GameRuntime PRIVATE /W4 /utf-8)
    set_target_properties(OGE_GameRuntime PROPERTIES
        WIN32_EXECUTABLE TRUE
        LINK_FLAGS "/ENTRY:mainCRTStartup"
    )
endif()

# OGE Editor Executable
add_executable(OGE
    src/main.cpp
    src/core/file_dialog.hpp
    src/core/file_dialog.cpp
    src/import/blend_importer.hpp
    src/import/blend_importer.cpp
    src/export/game_exporter.hpp
    src/export/game_exporter.cpp
    src/ui/editor_ui.hpp
    src/ui/editor_ui.cpp
)

target_link_libraries(OGE PRIVATE
    OGE_Core
    imgui
    comdlg32
    $<$<PLATFORM_ID:Windows>:shell32>
)

if(MSVC)
    target_compile_options(OGE PRIVATE /W4 /utf-8)
    set_property(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT OGE)
endif()

# Place compiled binaries in build/bin/<Config> for convenience
set_target_properties(OGE PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

add_dependencies(OGE OGE_GameRuntime)

add_custom_command(TARGET OGE POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:OGE>/scripts"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/scripts/oge_blend_bridge.py"
        "$<TARGET_FILE_DIR:OGE>/scripts/oge_blend_bridge.py"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/scripts/oge_fbx_bridge.py"
        "$<TARGET_FILE_DIR:OGE>/scripts/oge_fbx_bridge.py"
)
