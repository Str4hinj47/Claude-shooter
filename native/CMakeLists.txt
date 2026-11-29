cmake_minimum_required(VERSION 3.24)
cmake_policy(SET CMP0091 NEW)

project(WestgateNativeEngine VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Force consistent /MD (/MDd in Debug) across all targets on Windows MSVC (prevents LNK2038 with Jolt)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
if(WIN32)
  add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
endif()

option(WESTGATE_BUILD_DESKTOP "Build SDL3 + wgpu-native windowed desktop executable" ON)
option(WESTGATE_BUILD_TESTS "Build native engine unit/integration tests" ON)

include(FetchContent)

# ---------------------------------------------------------------------------
# 1. Core Dependencies (Cross-platform, zero OS windowing required)
# ---------------------------------------------------------------------------
set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)
set(CPP_EXCEPTIONS_ENABLED ON CACHE BOOL "" FORCE)
set(CPP_RTTI_ENABLED ON CACHE BOOL "" FORCE)
set(ENABLE_ALL_WARNINGS OFF CACHE BOOL "" FORCE)
set(OVERRIDE_CXX_FLAGS OFF CACHE BOOL "" FORCE)
set(INTERPROCEDURAL_OPTIMIZATION OFF CACHE BOOL "" FORCE)
set(FLOATING_POINT_EXCEPTIONS_ENABLED OFF CACHE BOOL "" FORCE)
set(TARGET_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(TARGET_HELLO_WORLD OFF CACHE BOOL "" FORCE)
set(TARGET_PERFORMANCE_TEST OFF CACHE BOOL "" FORCE)
set(TARGET_SAMPLES OFF CACHE BOOL "" FORCE)
set(TARGET_VIEWER OFF CACHE BOOL "" FORCE)
set(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "" FORCE)
set(PROFILER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "" FORCE)
set(JPH_USE_DX12 OFF CACHE BOOL "" FORCE)
set(JPH_USE_VK OFF CACHE BOOL "" FORCE)
set(JPH_USE_MTL OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
  JoltPhysics
  URL https://codeload.github.com/jrouwe/JoltPhysics/tar.gz/refs/tags/v5.7.0
  SOURCE_SUBDIR Build
)

set(MESHOPT_BUILD_DEMO OFF CACHE BOOL "" FORCE)
set(MESHOPT_BUILD_GLTFPACK OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
  meshoptimizer
  URL https://codeload.github.com/zeux/meshoptimizer/tar.gz/refs/tags/v1.3
)

FetchContent_Declare(
  cgltf
  URL https://codeload.github.com/jkuhlmann/cgltf/tar.gz/refs/tags/v1.15
)

set(GLM_BUILD_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
  glm
  URL https://codeload.github.com/g-truc/glm/tar.gz/refs/tags/1.0.1
)

set(JSON_BuildTests OFF CACHE INTERNAL "")
FetchContent_Declare(
  nlohmann_json
  URL https://codeload.github.com/nlohmann/json/tar.gz/refs/tags/v3.11.3
)

FetchContent_Declare(
  stb
  URL https://codeload.github.com/nothings/stb/tar.gz/6b5799bae8a1fe3792691ef4b72ae26434c3e799
)

FetchContent_Declare(
  miniaudio
  URL https://codeload.github.com/mackron/miniaudio/tar.gz/4a5b74bef029b3592c54b6048650ee5f972c1a48
)

FetchContent_Declare(
  effekseer_pkg
  URL https://codeload.github.com/effekseer/Effekseer/tar.gz/refs/tags/170e
)

FetchContent_MakeAvailable(JoltPhysics meshoptimizer cgltf glm nlohmann_json stb miniaudio)

# Populate Effekseer C++ runtime source without executing its root CMakeLists (preserves MSVC /MD CRT & C++20 flags)
FetchContent_GetProperties(effekseer_pkg)
if(NOT effekseer_pkg_POPULATED)
  cmake_policy(PUSH)
  if(POLICY CMP0169)
    cmake_policy(SET CMP0169 OLD)
  endif()
  FetchContent_Populate(effekseer_pkg)
  cmake_policy(POP)
endif()

find_package(Threads REQUIRED)
set(EFK_CPP_ROOT "${effekseer_pkg_SOURCE_DIR}/Dev/Cpp/Effekseer")
add_library(effekseer_core STATIC
  "${EFK_CPP_ROOT}/Effekseer/Effekseer.Color.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Effekseer.CurveLoader.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Effekseer.DefaultEffectLoader.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Effekseer.DefaultFile.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Effekseer.Effect.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Effekseer.EffectNode.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Effekseer.EffectNodeModel.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Effekseer.EffectNodeRibbon.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Effekseer.EffectNodeRing.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Effekseer.EffectNodeRoot.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Effekseer.EffectNodeSprite.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Effekseer.EffectNodeTrack.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Effekseer.FCurves.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Effekseer.Instance.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Effekseer.InstanceChunk.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Effekseer.InstanceContainer.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Effekseer.InstanceGlobal.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Effekseer.InstanceGroup.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Effekseer.InternalScript.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Effekseer.Manager.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Effekseer.Matrix43.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Effekseer.Matrix44.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Effekseer.Random.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Effekseer.RectF.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Effekseer.Resource.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Effekseer.ResourceManager.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Effekseer.Setting.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Effekseer.Vector2D.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Effekseer.Vector3D.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Effekseer.WorkerThread.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Material/Effekseer.MaterialFile.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Material/Effekseer.CompiledMaterial.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Material/Effekseer.MaterialCompiler.cpp"
  "${EFK_CPP_ROOT}/Effekseer/IO/Effekseer.EfkEfcFactory.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Parameter/Easing.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Parameter/Effekseer.Parameters.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Parameter/Rotation.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Utils/Effekseer.CustomAllocator.cpp"
  "${EFK_CPP_ROOT}/Effekseer/SIMD/Mat43f.cpp"
  "${EFK_CPP_ROOT}/Effekseer/SIMD/Mat44f.cpp"
  "${EFK_CPP_ROOT}/Effekseer/SIMD/Utils.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Noise/CurlNoise.cpp"
  "${EFK_CPP_ROOT}/Effekseer/ForceField/ForceFields.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Model/ProceduralModelGenerator.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Model/Model.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Model/ModelLoader.cpp"
  "${EFK_CPP_ROOT}/Effekseer/Model/SplineGenerator.cpp"
)
target_include_directories(effekseer_core PUBLIC "${EFK_CPP_ROOT}")
target_link_libraries(effekseer_core PUBLIC Threads::Threads)
if(MSVC)
  target_compile_options(effekseer_core PRIVATE /W0 /MP)
else()
  target_compile_options(effekseer_core PRIVATE -w)
endif()

# ---------------------------------------------------------------------------
# 2. Core Native Engine Library (westgate_core)
# ---------------------------------------------------------------------------
add_library(westgate_core STATIC
  src/audio/AudioEngine.cpp
  src/core/GameSettings.cpp
  src/core/AtlasPlaces.cpp
  src/core/RoadGraph.cpp
  src/core/WorldData.cpp
  src/core/UrbanArchitecture.cpp
  src/core/GltfAssetLoader.cpp
  src/core/CharacterAnimator.cpp
  src/core/CharacterTailor.cpp
  src/core/PhysicsWorld.cpp
  src/core/PlayerController.cpp
  src/core/VehiclePhysicsReal.cpp
  src/core/VfxSystem.cpp
  src/core/GameSession.cpp
  src/core/GameSessionCampaign.cpp
  src/core/GameSessionWorld.cpp
  src/core/GameSessionGym.cpp
  src/core/GameSessionSandbox.cpp
  src/core/GameSessionEmpire.cpp
  src/render/WeaponSystem3D.cpp
  src/core/NpcBehaviorAndDialogue.cpp
  src/render/IblAndClusterSystem.cpp
)

target_include_directories(westgate_core PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/include"
  "${cgltf_SOURCE_DIR}"
  "${stb_SOURCE_DIR}"
  "${miniaudio_SOURCE_DIR}"
)

target_link_libraries(westgate_core PUBLIC
  Jolt::Jolt
  effekseer_core
  meshoptimizer
  glm::glm
  nlohmann_json::nlohmann_json
)
if(UNIX AND NOT APPLE)
  target_link_libraries(westgate_core PUBLIC dl pthread m)
endif()

if(MSVC)
  target_compile_options(westgate_core PRIVATE /W3 /MP)
else()
  target_compile_options(westgate_core PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
endif()

# ---------------------------------------------------------------------------
# 3. Native Engine Headless Tests (westgate_tests)
# ---------------------------------------------------------------------------
if(WESTGATE_BUILD_TESTS)
  add_executable(westgate_tests tests/test_engine.cpp)
  get_filename_component(WESTGATE_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
  target_compile_definitions(westgate_tests PRIVATE
    WESTGATE_SOURCE_ROOT="${WESTGATE_REPO_ROOT}"
  )
  target_link_libraries(westgate_tests PRIVATE westgate_core)
  enable_testing()
  add_test(NAME westgate_core_tests COMMAND westgate_tests)
  add_executable(westgate_atlas_tests tests/test_city_atlas.cpp)
  target_compile_definitions(westgate_atlas_tests PRIVATE WESTGATE_SOURCE_ROOT="${WESTGATE_REPO_ROOT}")
  target_link_libraries(westgate_atlas_tests PRIVATE westgate_core)
  add_test(NAME westgate_city_atlas COMMAND westgate_atlas_tests)
endif()

if(UNIX)
  get_filename_component(WESTGATE_REPO_ROOT_PREVIEW "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
  add_executable(WestgateCharPreview src/preview/char_preview_server.cpp)
  target_compile_definitions(WestgateCharPreview PRIVATE
    WESTGATE_SOURCE_ROOT="${WESTGATE_REPO_ROOT_PREVIEW}"
  )
  target_link_libraries(WestgateCharPreview PRIVATE westgate_core)
endif()

# ---------------------------------------------------------------------------
# 4. Desktop Windowed Engine (SDL3 + wgpu-native v29 + Dear ImGui + miniaudio)
# ---------------------------------------------------------------------------
if(WESTGATE_BUILD_DESKTOP)
  set(SDL_SHARED OFF CACHE BOOL "" FORCE)
  set(SDL_STATIC ON CACHE BOOL "" FORCE)
  set(SDL_FORCE_STATIC_VCRT OFF CACHE BOOL "" FORCE)
  set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
  set(SDL_TESTS OFF CACHE BOOL "" FORCE)
  if(UNIX AND NOT APPLE AND NOT EXISTS "/usr/include/X11/Xlib.h" AND NOT EXISTS "/usr/include/wayland-client.h")
    set(SDL_UNIX_CONSOLE_BUILD ON CACHE BOOL "" FORCE)
    set(SDL_AUDIO OFF CACHE BOOL "" FORCE)
  endif()
  FetchContent_Declare(
    SDL3
    URL https://codeload.github.com/libsdl-org/SDL/tar.gz/refs/tags/release-3.4.20
  )

  FetchContent_Declare(
    imgui
    URL https://codeload.github.com/ocornut/imgui/tar.gz/0baafdcd3870bcdf5714a81ee2e4b1cc90ed134c
  )

  FetchContent_MakeAvailable(SDL3 imgui)

  # Download official prebuilt wgpu-native v29.0.1.1 binary for host platform
  set(WGPU_VERSION "v29.0.1.1")
  if(WIN32)
    if(MINGW)
      set(WGPU_ARCHIVE "wgpu-windows-x86_64-gnu-release.zip")
    else()
      set(WGPU_ARCHIVE "wgpu-windows-x86_64-msvc-release.zip")
    endif()
  elseif(APPLE)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64")
      set(WGPU_ARCHIVE "wgpu-macos-aarch64-release.zip")
    else()
      set(WGPU_ARCHIVE "wgpu-macos-x86_64-release.zip")
    endif()
  else()
    set(WGPU_ARCHIVE "wgpu-linux-x86_64-release.zip")
  endif()

  set(WGPU_DIR "${CMAKE_BINARY_DIR}/_deps/wgpu-native")
  set(WGPU_ZIP "${CMAKE_BINARY_DIR}/_deps/${WGPU_ARCHIVE}")
  if(NOT EXISTS "${WGPU_DIR}/include/webgpu/webgpu.h")
    file(MAKE_DIRECTORY "${WGPU_DIR}")
    message(STATUS "Downloading wgpu-native ${WGPU_VERSION} (${WGPU_ARCHIVE})...")
    file(DOWNLOAD
      "https://github.com/gfx-rs/wgpu-native/releases/download/${WGPU_VERSION}/${WGPU_ARCHIVE}"
      "${WGPU_ZIP}"
      SHOW_PROGRESS
      STATUS WGPU_DL_STATUS
    )
    list(GET WGPU_DL_STATUS 0 WGPU_DL_CODE)
    if(NOT WGPU_DL_CODE EQUAL 0)
      list(GET WGPU_DL_STATUS 1 WGPU_DL_MSG)
      message(FATAL_ERROR "Failed to download wgpu-native: ${WGPU_DL_MSG}")
    endif()
    file(ARCHIVE_EXTRACT INPUT "${WGPU_ZIP}" DESTINATION "${WGPU_DIR}")
  endif()

  add_library(wgpu_native INTERFACE)
  target_include_directories(wgpu_native INTERFACE "${WGPU_DIR}/include")
  if(WIN32)
    if(MSVC)
      target_link_libraries(wgpu_native INTERFACE "${WGPU_DIR}/lib/wgpu_native.dll.lib")
    else()
      target_link_libraries(wgpu_native INTERFACE "${WGPU_DIR}/lib/libwgpu_native.dll.a")
    endif()
  elseif(APPLE)
    target_link_libraries(wgpu_native INTERFACE "${WGPU_DIR}/lib/libwgpu_native.dylib")
  else()
    target_link_libraries(wgpu_native INTERFACE "${WGPU_DIR}/lib/libwgpu_native.so")
  endif()

  # Dear ImGui static library (SDL3 + WebGPU backend)
  add_library(imgui_sdl3_wgpu STATIC
    "${imgui_SOURCE_DIR}/imgui.cpp"
    "${imgui_SOURCE_DIR}/imgui_draw.cpp"
    "${imgui_SOURCE_DIR}/imgui_tables.cpp"
    "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
    "${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp"
    "${imgui_SOURCE_DIR}/backends/imgui_impl_wgpu.cpp"
  )
  target_include_directories(imgui_sdl3_wgpu PUBLIC
    "${imgui_SOURCE_DIR}"
    "${imgui_SOURCE_DIR}/backends"
  )
  target_compile_definitions(imgui_sdl3_wgpu PUBLIC IMGUI_IMPL_WEBGPU_BACKEND_WGPU=1)
  target_link_libraries(imgui_sdl3_wgpu PUBLIC SDL3::SDL3 wgpu_native)

  # Background Native Engine Runtime Library (westgate_runtime)
  # Encapsulates WebGPU swapchain/PBR rendering, TrueType UI typography/theming, PearOS Phone OS, SDL3, and westgate_core
  add_library(westgate_runtime STATIC
    src/render/WgpuContext.cpp
    src/render/WorldRenderer.cpp
    src/render/UiTheme.cpp
    src/app/AtlasDrawing.cpp
    src/app/CityAtlasView.cpp
    src/app/CityRadar.cpp
    src/app/PhoneOs.cpp
  )
  target_include_directories(westgate_runtime PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${stb_SOURCE_DIR}"
  )
  target_link_libraries(westgate_runtime PUBLIC
    westgate_core
    SDL3::SDL3
    wgpu_native
    imgui_sdl3_wgpu
  )

  # Standalone Shipping AAA Game Client (WestgateBay)
  add_executable(WestgateBay
    src/app/GameHud.cpp
    src/app/WestgateMapAndOverlays.cpp
    src/app/main.cpp
  )
  target_link_libraries(WestgateBay PRIVATE westgate_runtime)

  if(WESTGATE_BUILD_TESTS)
    add_executable(westgate_atlas_input_tests tests/test_atlas_input.cpp)
    target_compile_definitions(westgate_atlas_input_tests PRIVATE WESTGATE_SOURCE_ROOT="${WESTGATE_REPO_ROOT}")
    target_link_libraries(westgate_atlas_input_tests PRIVATE westgate_runtime)
    if(WIN32)
      add_custom_command(TARGET westgate_atlas_input_tests POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${WGPU_DIR}/lib/wgpu_native.dll" "$<TARGET_FILE_DIR:westgate_atlas_input_tests>/")
    endif()
    add_test(NAME westgate_atlas_input COMMAND westgate_atlas_input_tests)
  endif()

  # Standalone Native Desktop Pre-Game Launcher (WestgateLauncher)
  add_executable(WestgateLauncher
    src/launcher/launcher_main.cpp
  )
  target_link_libraries(WestgateLauncher PRIVATE westgate_runtime)
  add_custom_command(TARGET WestgateLauncher POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
      "${CMAKE_CURRENT_SOURCE_DIR}/assets/launcher"
      "$<TARGET_FILE_DIR:WestgateLauncher>/assets/launcher"
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:WestgateLauncher>/assets/fonts"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      "${imgui_SOURCE_DIR}/misc/fonts/Roboto-Medium.ttf"
      "${imgui_SOURCE_DIR}/misc/fonts/Cousine-Regular.ttf"
      "$<TARGET_FILE_DIR:WestgateLauncher>/assets/fonts/"
  )
  if(MSVC)
    set_target_properties(WestgateLauncher PROPERTIES
      WIN32_EXECUTABLE TRUE
      LINK_FLAGS "/ENTRY:mainCRTStartup"
    )
  endif()
  # The launcher renders its key art through WebGPU, so it needs the runtime DLL beside it
  # even when it is the only target that was built.
  if(WIN32)
    add_custom_command(TARGET WestgateLauncher POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${WGPU_DIR}/lib/wgpu_native.dll"
        "$<TARGET_FILE_DIR:WestgateLauncher>/wgpu_native.dll"
    )
  endif()

  # Stage runtime DLL, WGSL shaders, TrueType fonts, world data, and compatibility binary beside WestgateBay
  if(WIN32)
    add_custom_command(TARGET WestgateBay POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${WGPU_DIR}/lib/wgpu_native.dll"
        "$<TARGET_FILE_DIR:WestgateBay>/wgpu_native.dll"
    )
  endif()

  add_custom_command(TARGET WestgateBay POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
      "${CMAKE_CURRENT_SOURCE_DIR}/assets"
      "$<TARGET_FILE_DIR:WestgateBay>/assets"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
      "${CMAKE_CURRENT_SOURCE_DIR}/shaders"
      "$<TARGET_FILE_DIR:WestgateBay>/assets/shaders"
    COMMAND ${CMAKE_COMMAND} -E make_directory
      "$<TARGET_FILE_DIR:WestgateBay>/assets/fonts"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      "${imgui_SOURCE_DIR}/misc/fonts/Roboto-Medium.ttf"
      "${imgui_SOURCE_DIR}/misc/fonts/Cousine-Regular.ttf"
      "$<TARGET_FILE_DIR:WestgateBay>/assets/fonts/"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      "$<TARGET_FILE:WestgateBay>"
      "$<TARGET_FILE_DIR:WestgateBay>/westgate_engine$<TARGET_FILE_SUFFIX:WestgateBay>"
  )
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../public/characters/fighter/base_body.glb")
    # Model/texture/audio staging used to be Windows-only, which left Linux/macOS builds without
    # assets/models entirely (no vehicles, no GLB props). Stage them on every platform.
    if(TRUE)
      add_custom_command(TARGET WestgateBay POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory
          "$<TARGET_FILE_DIR:WestgateBay>/assets/characters/fighter"
        COMMAND ${CMAKE_COMMAND} -E make_directory
          "$<TARGET_FILE_DIR:WestgateBay>/assets/animations/combat"
        COMMAND ${CMAKE_COMMAND} -E make_directory
          "$<TARGET_FILE_DIR:WestgateBay>/assets/models"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
          "${CMAKE_CURRENT_SOURCE_DIR}/../public/characters/fighter/base_body.glb"
          "${CMAKE_CURRENT_SOURCE_DIR}/../public/characters/fighter/clothing_shorts.glb"
          "${CMAKE_CURRENT_SOURCE_DIR}/../public/characters/fighter/clothing_jeans.glb"
          "${CMAKE_CURRENT_SOURCE_DIR}/../public/characters/fighter/clothing_boots.glb"
          "${CMAKE_CURRENT_SOURCE_DIR}/../public/characters/fighter/hair_short02.glb"
          "${CMAKE_CURRENT_SOURCE_DIR}/../public/characters/fighter/hair_short04.glb"
          "$<TARGET_FILE_DIR:WestgateBay>/assets/characters/fighter/"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
          "${CMAKE_CURRENT_SOURCE_DIR}/../public/characters/soldier.glb"
          "${CMAKE_CURRENT_SOURCE_DIR}/../public/characters/military.glb"
          "${CMAKE_CURRENT_SOURCE_DIR}/../public/characters/construction.glb"
          "${CMAKE_CURRENT_SOURCE_DIR}/../public/characters/delivery.glb"
          "${CMAKE_CURRENT_SOURCE_DIR}/../public/characters/firefighter.glb"
          "${CMAKE_CURRENT_SOURCE_DIR}/../public/characters/sports.glb"
          "${CMAKE_CURRENT_SOURCE_DIR}/../public/characters/business.glb"
          "${CMAKE_CURRENT_SOURCE_DIR}/../public/characters/civilian.glb"
          "${CMAKE_CURRENT_SOURCE_DIR}/../public/characters/police.glb"
          "${CMAKE_CURRENT_SOURCE_DIR}/../public/characters/security.glb"
          "$<TARGET_FILE_DIR:WestgateBay>/assets/characters/"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
          "${CMAKE_CURRENT_SOURCE_DIR}/../public/animations/combat"
          "$<TARGET_FILE_DIR:WestgateBay>/assets/animations/combat"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
          "${CMAKE_CURRENT_SOURCE_DIR}/../public/models"
          "$<TARGET_FILE_DIR:WestgateBay>/assets/models"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
          "${CMAKE_CURRENT_SOURCE_DIR}/../public/textures"
          "$<TARGET_FILE_DIR:WestgateBay>/assets/textures"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
          "${CMAKE_CURRENT_SOURCE_DIR}/../public/audio"
          "$<TARGET_FILE_DIR:WestgateBay>/assets/audio"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
          "${CMAKE_CURRENT_SOURCE_DIR}/../public/vfx"
          "$<TARGET_FILE_DIR:WestgateBay>/assets/vfx"
      )
    else()
      add_custom_command(TARGET WestgateBay POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
          "${CMAKE_CURRENT_SOURCE_DIR}/shaders"
          "$<TARGET_FILE_DIR:WestgateBay>/assets/shaders"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
          "${CMAKE_CURRENT_SOURCE_DIR}/../public/vfx"
          "$<TARGET_FILE_DIR:WestgateBay>/assets/vfx"
      )
    endif()
  endif()
endif()
