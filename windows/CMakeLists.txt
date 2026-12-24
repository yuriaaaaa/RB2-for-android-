# Dragon Ball: Raging Blast 2 - Windows x64 build of the Android port's game code
# (same rexglue codegen output and SDK overlays). Built by windows/build.ps1.
cmake_minimum_required(VERSION 3.25)
project(rb2_windows LANGUAGES C CXX RC)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(RB2_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../android/rb2" CACHE PATH "android/rb2")
set(REXSDK_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../android/rexglue-sdk" CACHE PATH "rexglue-sdk with overlays")
option(RB2_SKIP_GAME "Only the SDK and the rexglue code generator" OFF)

set(REXGLUE_USE_VULKAN ON CACHE BOOL "" FORCE)
set(REXGLUE_USE_D3D12 ON CACHE BOOL "" FORCE)
set(REXGLUE_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(REXGLUE_ENABLE_TRACY OFF CACHE BOOL "" FORCE)
set(REXGLUE_ENABLE_PERF_COUNTERS OFF CACHE BOOL "" FORCE)
add_subdirectory("${REXSDK_SOURCE_DIR}" rexglue-sdk)
include("${REXSDK_SOURCE_DIR}/cmake/rexglue_helpers.cmake")
if(RB2_SKIP_GAME)
  return()
endif()

set(GENERATED_DIR "${RB2_SOURCE_DIR}/generated/default")
include("${GENERATED_DIR}/sources.cmake")
add_library(rb2_recomp OBJECT ${GENERATED_SOURCES})
target_include_directories(rb2_recomp PRIVATE "${RB2_SOURCE_DIR}" "${RB2_SOURCE_DIR}/src" "${GENERATED_DIR}")
target_link_libraries(rb2_recomp PRIVATE rex::runtime)
target_precompile_headers(rb2_recomp PRIVATE "${GENERATED_DIR}/rb2_pch.h")
set(SDK_SEMANTICS_FLAGS -fno-strict-aliasing -ffp-model=strict -fno-char8_t)
target_compile_options(rb2_recomp PRIVATE ${SDK_SEMANTICS_FLAGS} -msse4.1 -Wno-everything)

add_executable(RagingBlast2 WIN32
  "${RB2_SOURCE_DIR}/src/main.cpp"
  "${RB2_SOURCE_DIR}/src/rb2_hooks.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/win_glue.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/rb2.rc")
target_include_directories(RagingBlast2 PRIVATE
  "${RB2_SOURCE_DIR}" "${RB2_SOURCE_DIR}/src" "${GENERATED_DIR}"
  "${REXSDK_SOURCE_DIR}/thirdparty/imgui" "${REXSDK_SOURCE_DIR}/include/renderdoc")
target_compile_options(RagingBlast2 PRIVATE ${SDK_SEMANTICS_FLAGS} -Wno-unused-parameter -Wno-unused-variable)
target_link_libraries(RagingBlast2 PRIVATE rb2_recomp rex::runtime rex::ui)
set(REXGLUE_SHARE_DIR "${REXSDK_SOURCE_DIR}/src/ui")
rexglue_configure_target(RagingBlast2 GPU_PLUGINS xenos)
