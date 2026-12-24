cmake_minimum_required(VERSION 3.24)
project(SH4RHDBuild LANGUAGES CXX)

# SH4R_HDBuild.exe: builds the HD font / maps / signs on the player's PC (Real-ESRGAN through ncnn + Vulkan) and
# imports the community mods the player downloaded. Shipped in the installer payload next to SH4_Remaster.exe.
# ncnn: prebuilt Tencent/ncnn release (BSD-3), fetched by scripts/fetch_deps.sh into tools/deps/.
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()
# The prebuilt ncnn uses the DLL runtime (+ OpenMP); the payload ships msvcp140/vcruntime140/vcomp140 app-local.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreadedDLL")

get_filename_component(SH4R_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(ncnn_DIR "${SH4R_ROOT}/tools/deps/ncnn-20261020-windows-vs2022/x64/lib/cmake/ncnn" CACHE PATH "ncnn cmake dir")
find_package(ncnn REQUIRED)

add_executable(SH4R_HDBuild "${CMAKE_CURRENT_SOURCE_DIR}/main.cpp")
target_include_directories(SH4R_HDBuild PRIVATE "${SH4R_ROOT}/tools/deps/FidelityFX-SDK/Kits/OpenSource/stb")
target_compile_definitions(SH4R_HDBuild PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS)
target_link_libraries(SH4R_HDBuild PRIVATE ncnn shlwapi)
if(MSVC)
    target_compile_options(SH4R_HDBuild PRIVATE /W3 /wd4244 /wd4267 /O2 /EHsc /utf-8)
endif()
