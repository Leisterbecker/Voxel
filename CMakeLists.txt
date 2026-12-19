cmake_minimum_required(VERSION 3.24)
include(cmake/CheckWindowsGenerator.cmake)
project(Voxel LANGUAGES C CXX VERSION 0.1.0)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

if(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR
        "32-Bit-Compiler erkannt. Die normale Developer PowerShell richtet x86 ein.\n"
        "Bitte die \"x64 Native Tools-Eingabeaufforderung fuer VS 2026\" verwenden, den Ordner "
        "${CMAKE_BINARY_DIR} loeschen und neu konfigurieren.")
endif()

option(VOX_NATIVE_ARCH "Optimize for the CPU of the build machine (AVX2 etc.)" OFF)
option(VOX_TRACY "Tracy profiler client (connect with the Tracy GUI of the same version, see cmake/Dependencies.cmake)" OFF)

include(cmake/Dependencies.cmake)

# ------------------------------------------------------------------------------------
# Shaders: GLSL -> SPIR-V at build time (glslc comes with the Vulkan SDK)
# ------------------------------------------------------------------------------------
find_program(GLSLC_EXECUTABLE glslc HINTS "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin" REQUIRED)
file(GLOB SHADER_SOURCES CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/shaders/*.comp)
file(GLOB SHADER_INCLUDES CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/shaders/*.glsl)
set(SHADER_OUTPUT_DIR ${CMAKE_BINARY_DIR}/shaders)
set(SPIRV_FILES)
foreach(SRC ${SHADER_SOURCES})
    get_filename_component(NAME ${SRC} NAME)
    set(OUT ${SHADER_OUTPUT_DIR}/${NAME}.spv)
    add_custom_command(
        OUTPUT ${OUT}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${SHADER_OUTPUT_DIR}
        COMMAND ${GLSLC_EXECUTABLE} --target-env=vulkan1.3 -O -I${PROJECT_SOURCE_DIR}/shaders ${SRC} -o ${OUT}
        DEPENDS ${SRC} ${SHADER_INCLUDES}
        COMMENT "Compiling shader ${NAME}"
        VERBATIM)
    list(APPEND SPIRV_FILES ${OUT})
endforeach()
add_custom_target(shaders ALL DEPENDS ${SPIRV_FILES})

# ------------------------------------------------------------------------------------
# Engine library
# ------------------------------------------------------------------------------------
file(GLOB_RECURSE ENGINE_SOURCES CONFIGURE_DEPENDS engine/*.cpp engine/*.hpp)
add_library(engine STATIC ${ENGINE_SOURCES})
target_include_directories(engine PUBLIC ${PROJECT_SOURCE_DIR}/engine)
target_link_libraries(engine PUBLIC
    volk vma SDL3::SDL3-static glm::glm FastNoise nlohmann_json::nlohmann_json EnTT::EnTT imgui ogt_vox miniaudio pffft)
if(VOX_TRACY)
    target_link_libraries(engine PUBLIC Tracy::TracyClient)
    target_compile_definitions(engine PUBLIC VOX_TRACY)
endif()
target_compile_definitions(engine PUBLIC
    GLM_FORCE_DEPTH_ZERO_TO_ONE GLM_FORCE_RADIANS GLM_ENABLE_EXPERIMENTAL
    VOX_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
    VOX_SHADER_DIR="${SHADER_OUTPUT_DIR}")
if(MSVC)
    target_compile_options(engine PUBLIC /W3 /permissive- /utf-8 /Zc:__cplusplus /MP)
    target_compile_definitions(engine PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    if(VOX_NATIVE_ARCH)
        target_compile_options(engine PUBLIC /arch:AVX2)
    endif()
else()
    target_compile_options(engine PUBLIC -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)
    if(VOX_NATIVE_ARCH)
        target_compile_options(engine PUBLIC -march=native)
    endif()
endif()
add_dependencies(engine shaders)

# ------------------------------------------------------------------------------------
# Game executable
# ------------------------------------------------------------------------------------
file(GLOB_RECURSE GAME_SOURCES CONFIGURE_DEPENDS game/*.cpp game/*.hpp)
add_executable(voxelgame ${GAME_SOURCES})
target_link_libraries(voxelgame PRIVATE engine)
if(MSVC)
    set_property(DIRECTORY ${PROJECT_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT voxelgame)
    set_target_properties(voxelgame PROPERTIES VS_DEBUGGER_WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
endif()
