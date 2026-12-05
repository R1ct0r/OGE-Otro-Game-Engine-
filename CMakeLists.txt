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

# NVIDIA Blast SDK (static library with zero Boost/PhysX dependencies)
set(BLAST_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/blast")
add_library(BlastSDK STATIC
    src/physics/boge_mesh_cleaner_stub.cpp
    "${BLAST_DIR}/source/sdk/common/NvBlastAssert.cpp"
    "${BLAST_DIR}/source/sdk/common/NvBlastAtomic.cpp"
    "${BLAST_DIR}/source/sdk/common/NvBlastTime.cpp"
    "${BLAST_DIR}/source/sdk/common/NvBlastTimers.cpp"
    "${BLAST_DIR}/source/sdk/globals/NvBlastGlobals.cpp"
    "${BLAST_DIR}/source/sdk/globals/NvBlastInternalProfiler.cpp"
    "${BLAST_DIR}/source/sdk/lowlevel/NvBlastActor.cpp"
    "${BLAST_DIR}/source/sdk/lowlevel/NvBlastActorSerializationBlock.cpp"
    "${BLAST_DIR}/source/sdk/lowlevel/NvBlastAsset.cpp"
    "${BLAST_DIR}/source/sdk/lowlevel/NvBlastAssetHelper.cpp"
    "${BLAST_DIR}/source/sdk/lowlevel/NvBlastFamily.cpp"
    "${BLAST_DIR}/source/sdk/lowlevel/NvBlastFamilyGraph.cpp"
    "${BLAST_DIR}/source/sdk/toolkit/NvBlastTkActorImpl.cpp"
    "${BLAST_DIR}/source/sdk/toolkit/NvBlastTkAssetImpl.cpp"
    "${BLAST_DIR}/source/sdk/toolkit/NvBlastTkFamilyImpl.cpp"
    "${BLAST_DIR}/source/sdk/toolkit/NvBlastTkFrameworkImpl.cpp"
    "${BLAST_DIR}/source/sdk/toolkit/NvBlastTkGroupImpl.cpp"
    "${BLAST_DIR}/source/sdk/toolkit/NvBlastTkJointImpl.cpp"
    "${BLAST_DIR}/source/sdk/toolkit/NvBlastTkTask.cpp"
    "${BLAST_DIR}/source/sdk/toolkit/NvBlastTkTaskImpl.cpp"
    "${BLAST_DIR}/source/sdk/toolkit/NvBlastTkTaskManager.cpp"
    "${BLAST_DIR}/source/sdk/extensions/shaders/NvBlastExtDamageAcceleratorAABBTree.cpp"
    "${BLAST_DIR}/source/sdk/extensions/shaders/NvBlastExtDamageAccelerators.cpp"
    "${BLAST_DIR}/source/sdk/extensions/shaders/NvBlastExtDamageShaders.cpp"
    "${BLAST_DIR}/source/sdk/extensions/assetutils/NvBlastExtAssetUtils.cpp"
    "${BLAST_DIR}/source/sdk/extensions/stress/NvBlastExtStressSolver.cpp"
    "${BLAST_DIR}/source/shared/stress_solver/stress.cpp"
    "${BLAST_DIR}/source/sdk/extensions/authoringCommon/NvBlastExtAuthoringAcceleratorImpl.cpp"
    "${BLAST_DIR}/source/sdk/extensions/authoringCommon/NvBlastExtAuthoringMeshImpl.cpp"
    "${BLAST_DIR}/source/sdk/extensions/authoring/NvBlastExtApexSharedParts.cpp"
    "${BLAST_DIR}/source/sdk/extensions/authoring/NvBlastExtAuthoring.cpp"
    "${BLAST_DIR}/source/sdk/extensions/authoring/NvBlastExtAuthoringBondGeneratorImpl.cpp"
    "${BLAST_DIR}/source/sdk/extensions/authoring/NvBlastExtAuthoringBooleanToolImpl.cpp"
    "${BLAST_DIR}/source/sdk/extensions/authoring/NvBlastExtAuthoringCollisionBuilderImpl.cpp"
    "${BLAST_DIR}/source/sdk/extensions/authoring/NvBlastExtAuthoringCutoutImpl.cpp"
    "${BLAST_DIR}/source/sdk/extensions/authoring/NvBlastExtAuthoringFractureToolImpl.cpp"
    "${BLAST_DIR}/source/sdk/extensions/authoring/NvBlastExtAuthoringMeshNoiser.cpp"
    "${BLAST_DIR}/source/sdk/extensions/authoring/NvBlastExtAuthoringMeshUtils.cpp"
    "${BLAST_DIR}/source/sdk/extensions/authoring/NvBlastExtAuthoringPatternGeneratorImpl.cpp"
    "${BLAST_DIR}/source/sdk/extensions/authoring/NvBlastExtAuthoringTriangulator.cpp"
    "${BLAST_DIR}/source/sdk/extensions/authoring/NvBlastExtTriangleProcessor.cpp"
    "${BLAST_DIR}/source/sdk/extensions/authoring/VHACD/src/btAlignedAllocator.cpp"
    "${BLAST_DIR}/source/sdk/extensions/authoring/VHACD/src/btConvexHullComputer.cpp"
    "${BLAST_DIR}/source/sdk/extensions/authoring/VHACD/src/FloatMath.cpp"
    "${BLAST_DIR}/source/sdk/extensions/authoring/VHACD/src/VHACD-ASYNC.cpp"
    "${BLAST_DIR}/source/sdk/extensions/authoring/VHACD/src/VHACD.cpp"
    "${BLAST_DIR}/source/sdk/extensions/authoring/VHACD/src/vhacdICHull.cpp"
    "${BLAST_DIR}/source/sdk/extensions/authoring/VHACD/src/vhacdManifoldMesh.cpp"
    "${BLAST_DIR}/source/sdk/extensions/authoring/VHACD/src/vhacdMesh.cpp"
    "${BLAST_DIR}/source/sdk/extensions/authoring/VHACD/src/vhacdRaycastMesh.cpp"
    "${BLAST_DIR}/source/sdk/extensions/authoring/VHACD/src/vhacdVolume.cpp"
)
target_compile_definitions(BlastSDK PUBLIC
    NV_FOUNDATION_DLL=0
    NV_PROFILE=0
)
target_include_directories(BlastSDK PUBLIC
    "${BLAST_DIR}/include"
    "${BLAST_DIR}/include/shared/NvFoundation"
    "${BLAST_DIR}/include/globals"
    "${BLAST_DIR}/include/lowlevel"
    "${BLAST_DIR}/include/toolkit"
    "${BLAST_DIR}/include/extensions/assetutils"
    "${BLAST_DIR}/include/extensions/authoring"
    "${BLAST_DIR}/include/extensions/authoringCommon"
    "${BLAST_DIR}/include/extensions/shaders"
    "${BLAST_DIR}/include/extensions/stress"
)
target_include_directories(BlastSDK PRIVATE
    "${BLAST_DIR}/source/sdk/common"
    "${BLAST_DIR}/source/sdk/globals"
    "${BLAST_DIR}/source/sdk/lowlevel"
    "${BLAST_DIR}/source/sdk/toolkit"
    "${BLAST_DIR}/source/sdk/extensions/authoring"
    "${BLAST_DIR}/source/sdk/extensions/authoring/VHACD/inc"
    "${BLAST_DIR}/source/sdk/extensions/authoring/VHACD/public"
    "${BLAST_DIR}/source/sdk/extensions/authoringCommon"
    "${BLAST_DIR}/source/sdk/extensions/shaders"
    "${BLAST_DIR}/source/sdk/extensions/stress"
    "${BLAST_DIR}/source/shared/NsFoundation/include"
    "${BLAST_DIR}/source/shared/NvTask/include"
    "${BLAST_DIR}/source/shared/stress_solver"
)
if(MSVC)
    target_compile_options(BlastSDK PRIVATE /W0 /utf-8 /EHsc)
endif()
target_link_libraries(BlastSDK PUBLIC
    $<$<PLATFORM_ID:Windows>:rpcrt4>
)

# Reusable Engine Core (shared by OGE Editor and standalone exported games)
add_library(OGE_Core STATIC
    src/core/gl_loader.hpp
    src/core/gl_loader.cpp
    src/core/units.hpp
    src/core/paths.hpp
    src/core/paths.cpp
    src/scene/camera.hpp
    src/scene/camera.cpp
    src/scene/scene.hpp
    src/scene/oge_format.hpp
    src/scene/oge_format.cpp
    src/scene/demo_scene.hpp
    src/scene/demo_scene.cpp
    src/scene/ogre_demo_scenes.hpp
    src/scene/ogre_demo_scenes.cpp
    src/scene/pego_demo_scenes.cpp
    src/scene/uv_projection.hpp
    src/scene/uv_projection.cpp
    src/animation/scene_evaluator.hpp
    src/animation/scene_evaluator.cpp
    src/character/character_data.hpp
    src/character/fbx_importer.hpp
    src/character/fbx_importer.cpp
    src/character/als_animator.hpp
    src/character/als_animator.cpp
    src/cinematics/cinematic_data.hpp
    src/cinematics/cinematic_eval.hpp
    src/cinematics/cinematic_eval.cpp
    src/cinematics/cinematic_navmap.cpp
    src/cinematics/cinematic_planner.hpp
    src/cinematics/cinematic_planner.cpp
    src/cinematics/cinematic_player.hpp
    src/cinematics/cinematic_player.cpp
    src/material/texture_manager.hpp
    src/material/texture_manager.cpp
    src/material/ogre_material.hpp
    src/material/ogre_material.cpp
    src/material/light_baker.hpp
    src/material/light_baker.cpp
    src/physics/physics_world.hpp
    src/physics/physics_world.cpp
    src/physics/terrain_physics.hpp
    src/physics/terrain_physics.cpp
    src/physics/boge_world.hpp
    src/physics/boge_world.cpp
    src/physics/fego_fluid.hpp
    src/physics/fego_fluid.cpp
    src/physics/zego_cloth.hpp
    src/physics/zego_cloth.cpp
    src/physics/zego_live.hpp
    src/physics/zego_live.cpp
    src/environment/env_systems.hpp
    src/environment/env_systems.cpp
    src/procgen/terrain_generator.cpp
    src/procgen/terrain_assets.cpp
    src/procgen/terrain_world.cpp
    src/procgen/city_plan.cpp
    src/procgen/city_assets.cpp
    src/procgen/city_textures.cpp
    src/procgen/city_build.cpp
    src/procgen/city_traffic.cpp
    src/procgen/city_world.cpp
    src/procgen/asset_kit.cpp
    src/procgen/asset_base.cpp
    src/render/renderer_terrain.cpp
    src/render/renderer_city.cpp
    src/render/renderer_extras.cpp
    src/render/renderer_noge.cpp
    src/render/noge_shaders.hpp
    src/extras/extra_settings.cpp
    src/extras/extra_shapes.cpp
    src/extras/extras_world.cpp
    src/extras/extra_base.cpp
    src/audio/audio_engine.hpp
    src/audio/audio_engine.cpp
    src/render/shader.hpp
    src/render/shader.cpp
    src/render/renderer.hpp
    src/render/renderer.cpp
    src/render/renderer_internal.hpp
    src/render/renderer_shaders.hpp
    src/render/renderer_objects.cpp
    src/render/renderer_environment.cpp
    src/render/renderer_shadows.cpp
    src/render/renderer_frame.cpp
    src/runtime/game_pack.hpp
    src/runtime/game_pack.cpp
    src/runtime/game_runner.hpp
    src/runtime/game_runner.cpp
    src/runtime/npc_navigation.hpp
    src/runtime/npc_navigation.cpp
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
    BlastSDK
    OpenGL::GL
    $<$<PLATFORM_ID:Windows>:winmm>
    $<$<PLATFORM_ID:Windows>:ole32>
    $<$<PLATFORM_ID:Windows>:mfplat>
    $<$<PLATFORM_ID:Windows>:mfreadwrite>
    $<$<PLATFORM_ID:Windows>:mfuuid>
    $<$<PLATFORM_ID:Windows>:shlwapi>
)

# Standalone Game Runtime template (and static runtime_main.obj for MSVC game export)
add_executable(OGE_GameRuntime
    src/runtime/runtime_main.cpp
    $<$<PLATFORM_ID:Windows>:src/resources/oge_icon.rc>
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

# Editor library: everything the editor needs except main(). Shared by the OGE editor
# executable and by OGE_Tests, so the self-tests exercise exactly the editor's code.
add_library(OGE_EditorLib STATIC
    src/core/file_dialog.hpp
    src/core/file_dialog.cpp
    src/import/blend_importer.hpp
    src/import/blend_importer.cpp
    src/export/game_exporter.hpp
    src/export/game_exporter.cpp
    src/ui/editor_ui.hpp
    src/ui/editor_ui.cpp
    src/ui/editor_ui_internal.hpp
    src/ui/editor_ui_node_editor.cpp
    src/ui/editor_ui_procgen.cpp
    src/ui/editor_ui_extras.cpp
    src/ui/editor_ui_asset_library.cpp
    src/addons/zip_archive.hpp
    src/addons/zip_archive.cpp
    src/addons/json_lite.hpp
    src/addons/json_lite.cpp
    src/addons/http_client.hpp
    src/addons/http_client.cpp
    src/addons/addon_manager.hpp
    src/addons/addon_manager.cpp
    src/addons/polyhaven_library.hpp
    src/addons/polyhaven_library.cpp
    src/ui/ui_theme.hpp
    src/ui/ui_theme.cpp
    src/ui/fonts/embedded_fonts.hpp
    src/ui/fonts/roboto_medium_ttf.cpp
    src/ui/inspector/tab_pego.cpp
    src/ui/inspector/tab_audio.cpp
    src/ui/inspector/tab_character.cpp
    src/ui/inspector/tab_environment.cpp
    src/ui/inspector/tab_fego.cpp
    src/ui/inspector/tab_boge.cpp
    src/ui/inspector/tab_zego.cpp
    src/ui/inspector/tab_ogre.cpp
    src/ui/inspector/tab_noge.cpp
    src/ui/inspector/tab_npcs.cpp
    src/ui/inspector/tab_cinematics.cpp
    src/editor/app_state.hpp
    src/editor/editor_actions.hpp
    src/editor/editor_transform.cpp
    src/editor/editor_input.cpp
    src/editor/editor_bake.cpp
    src/editor/editor_ui_actions.hpp
    src/editor/editor_ui_actions.cpp
    src/editor/blender_bases.cpp
    src/editor/extras_blender_base.cpp
    src/extras/extra_base_blender.cpp
    src/editor/editor_addon_actions.cpp
    src/editor/extras_preview.hpp
    src/editor/extras_preview.cpp
    src/editor/cinematic_editor.hpp
    src/editor/cinematic_editor.cpp
    src/editor/cinematic_editor_ui.cpp
    src/editor/zego_bake_runner.hpp
    src/editor/zego_bake_runner.cpp
)

target_link_libraries(OGE_EditorLib PUBLIC
    OGE_Core
    imgui
    comdlg32
    $<$<PLATFORM_ID:Windows>:shell32>
    $<$<PLATFORM_ID:Windows>:winhttp>
)

# OGE Editor Executable
add_executable(OGE
    src/main.cpp
    $<$<PLATFORM_ID:Windows>:src/resources/oge_icon.rc>
)

target_link_libraries(OGE PRIVATE
    OGE_EditorLib
)

# Engine self-tests and demo generators (console app): OGE_Tests.exe --all
add_executable(OGE_Tests
    src/tests/test_report.hpp
    src/tests/self_tests.hpp
    src/tests/tests_main.cpp
    src/tests/test_general.cpp
    src/tests/test_ogre.cpp
    src/tests/test_ogre_demos.cpp
    src/tests/test_triggers.cpp
    src/tests/test_terrain.cpp
    src/tests/test_city.cpp
    src/tests/test_extras.cpp
    src/tests/test_selection.cpp
    src/tests/test_noge.cpp
    src/tests/test_shots.cpp
    src/tests/test_bases.cpp
    src/tests/test_extras_base.cpp
    src/tests/test_character_controls.cpp
    src/tests/test_environment.cpp
    src/tests/test_audio.cpp
    src/tests/test_zego.cpp
    src/tests/test_zego_live.cpp
    src/tests/test_addons.cpp
    src/tests/test_cinematics.cpp
    src/tests/test_character.cpp
    src/tests/test_boge_calibration.cpp
)

target_link_libraries(OGE_Tests PRIVATE
    OGE_EditorLib
)

if(MSVC)
    target_compile_options(OGE_EditorLib PRIVATE /W4 /utf-8)
    target_compile_options(OGE PRIVATE /W4 /utf-8)
    target_compile_options(OGE_Tests PRIVATE /W4 /utf-8 /bigobj)
    set_property(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT OGE)
endif()

# Place compiled binaries in build/bin/<Config> for convenience
set_target_properties(OGE OGE_Tests PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)
add_dependencies(OGE_Tests OGE)

add_dependencies(OGE OGE_GameRuntime)

add_custom_command(TARGET OGE POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:OGE>/scripts"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/scripts/oge_blend_bridge.py"
        "$<TARGET_FILE_DIR:OGE>/scripts/oge_blend_bridge.py"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/scripts/oge_fbx_bridge.py"
        "$<TARGET_FILE_DIR:OGE>/scripts/oge_fbx_bridge.py"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/scripts/oge_base_bridge.py"
        "$<TARGET_FILE_DIR:OGE>/scripts/oge_base_bridge.py"
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:OGE>/ico"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/ico/OGE.ico"
        "$<TARGET_FILE_DIR:OGE>/ico/OGE.ico"
)
