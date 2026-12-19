# Third-party dependencies, fetched at configure time and pinned to fixed versions.
include(FetchContent)
set(FETCHCONTENT_QUIET ON)

# --- Vulkan headers (pinned so Windows and Linux build against the same API) ----
FetchContent_Declare(VulkanHeaders
    GIT_REPOSITORY https://github.com/KhronosGroup/Vulkan-Headers.git GIT_TAG v1.4.304 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(VulkanHeaders)

# --- volk: Vulkan meta-loader ---------------------------------------------------
FetchContent_Declare(volk
    GIT_REPOSITORY https://github.com/zeux/volk.git GIT_TAG 1.4.304 GIT_SHALLOW TRUE)
set(VOLK_PULL_IN_VULKAN OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(volk)
target_link_libraries(volk PUBLIC Vulkan::Headers)

# --- Vulkan Memory Allocator ----------------------------------------------------
# SOURCE_SUBDIR points to a folder without CMakeLists.txt: download only, we define the target.
FetchContent_Declare(vma
    GIT_REPOSITORY https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator.git GIT_TAG v3.2.1 GIT_SHALLOW TRUE
    SOURCE_SUBDIR do-not-add)
FetchContent_MakeAvailable(vma)
add_library(vma INTERFACE)
target_include_directories(vma SYSTEM INTERFACE ${vma_SOURCE_DIR}/include)

# --- SDL3: window, input -----------------------------------------------------------
FetchContent_Declare(SDL3
    GIT_REPOSITORY https://github.com/libsdl-org/SDL.git GIT_TAG release-3.2.10 GIT_SHALLOW TRUE)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(SDL3)

# --- GLM: math ------------------------------------------------------------------------
FetchContent_Declare(glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git GIT_TAG 1.0.1 GIT_SHALLOW TRUE)
set(GLM_BUILD_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(glm)

# --- FastNoise2: SIMD noise for world generation ---------------------------------
FetchContent_Declare(FastNoise2
    GIT_REPOSITORY https://github.com/Auburn/FastNoise2.git GIT_TAG v0.10.0-alpha GIT_SHALLOW TRUE)
set(FASTNOISE2_NOISETOOL OFF CACHE BOOL "" FORCE)
set(FASTNOISE2_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(FastNoise2)

# --- nlohmann/json: asset files -------------------------------------------------------
FetchContent_Declare(json
    GIT_REPOSITORY https://github.com/nlohmann/json.git GIT_TAG v3.11.3 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(json)

# --- EnTT: entity component system ---------------------------------------------------
FetchContent_Declare(EnTT
    GIT_REPOSITORY https://github.com/skypjack/entt.git GIT_TAG v3.13.2 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(EnTT)

# --- Dear ImGui: debug UI (no CMake upstream, so we build it here) -----------------
FetchContent_Declare(imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git GIT_TAG v1.91.8 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(imgui)
add_library(imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/imgui_demo.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp)
target_include_directories(imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_compile_definitions(imgui PUBLIC IMGUI_IMPL_VULKAN_USE_VOLK)
target_link_libraries(imgui PUBLIC volk SDL3::SDL3-static)

# --- ogt_vox: MagicaVoxel .vox reader (vendored single header) ---------------------
add_library(ogt_vox INTERFACE)
target_include_directories(ogt_vox SYSTEM INTERFACE ${PROJECT_SOURCE_DIR}/third_party/ogt)

# --- Tracy (optional, -DVOX_TRACY=ON): CPU zones, frame marks and plots for the Tracy profiler GUI ------
# The GUI must match this version (https://github.com/wolfpld/tracy/releases/tag/v0.15.0).
if(VOX_TRACY)
    FetchContent_Declare(tracy
        GIT_REPOSITORY https://github.com/wolfpld/tracy.git GIT_TAG v0.15.0 GIT_SHALLOW TRUE)
    set(TRACY_ENABLE ON CACHE BOOL "" FORCE)
    set(TRACY_ON_DEMAND ON CACHE BOOL "" FORCE) # only collects while the GUI is connected
    FetchContent_MakeAvailable(tracy)
endif()

# --- miniaudio: audio device, mixing graph, 3D spatialization, decoding (public domain / MIT-0) ---------------
# Download only; built here as one C translation unit (the header is the implementation).
FetchContent_Declare(miniaudio
    GIT_REPOSITORY https://github.com/mackron/miniaudio.git GIT_TAG 0.11.26 GIT_SHALLOW TRUE
    SOURCE_SUBDIR do-not-add)
FetchContent_MakeAvailable(miniaudio)
set(MINIAUDIO_IMPL ${CMAKE_BINARY_DIR}/generated/miniaudio_impl.c)
file(WRITE ${MINIAUDIO_IMPL}.in "#define MINIAUDIO_IMPLEMENTATION\n#include \"miniaudio.h\"\n")
configure_file(${MINIAUDIO_IMPL}.in ${MINIAUDIO_IMPL} COPYONLY)
add_library(miniaudio STATIC ${MINIAUDIO_IMPL})
target_include_directories(miniaudio SYSTEM PUBLIC ${miniaudio_SOURCE_DIR})
# Only the backends we ship on; encoding is done by our own WAV writer.
target_compile_definitions(miniaudio PUBLIC MA_NO_ENCODING MA_NO_GENERATION MA_ENABLE_ONLY_SPECIFIC_BACKENDS
    MA_ENABLE_WASAPI MA_ENABLE_DSOUND MA_ENABLE_PULSEAUDIO MA_ENABLE_ALSA MA_ENABLE_COREAUDIO MA_ENABLE_NULL)
if(UNIX AND NOT APPLE)
    target_link_libraries(miniaudio PUBLIC ${CMAKE_DL_LIBS} m pthread)
endif()

# --- pffft: small SIMD FFT for the HRTF convolution (D-S7; BSD-style FFTPACK licence) --------------------------
# Download only; the float FFT is built here from its two C files.
FetchContent_Declare(pffft
    GIT_REPOSITORY https://github.com/marton78/pffft.git GIT_TAG v1.3.2 GIT_SHALLOW TRUE
    SOURCE_SUBDIR do-not-add)
FetchContent_MakeAvailable(pffft)
add_library(pffft STATIC ${pffft_SOURCE_DIR}/src/pffft.c ${pffft_SOURCE_DIR}/src/pffft_common.c)
target_include_directories(pffft SYSTEM PUBLIC ${pffft_SOURCE_DIR}/include ${pffft_SOURCE_DIR}/include/pffft
    PRIVATE ${pffft_SOURCE_DIR}/src)
# Static library: without this the header declares the functions __declspec(dllimport) under MSVC.
target_compile_definitions(pffft PUBLIC PFFFT_STATIC_DEFINE)
if(UNIX)
    target_link_libraries(pffft PUBLIC m)
endif()
