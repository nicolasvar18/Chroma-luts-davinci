cmake_minimum_required(VERSION 3.16)
project(ChromaPro VERSION 1.1.1 LANGUAGES CXX)
if (APPLE)
    enable_language(OBJCXX)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
if (NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

option(CHROMA_BUILD_TOOLS "Build the LUT generator and self-test executables" ON)

if (APPLE)
    # Universal Binary (Apple Silicon + Intel)
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "" FORCE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "" FORCE)
endif()

if (MSVC)
    # Link CRT statically (/MT) into the OFX DLL so Windows hosts (which often bundle
    # an older msvcp140.dll in Resolve's app directory) never fail LoadLibrary or hit
    # VS 2022/2026 std::mutex ABI mismatches. No C++ STL/heap crosses the C OFX ABI.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    add_compile_definitions(NOMINMAX _CRT_SECURE_NO_WARNINGS _DISABLE_CONSTEXPR_MUTEX_CONSTRUCTOR)
endif()

include_directories(
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/include/ofx
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

# ---------------------------------------------------------------------------
# Colour engine (shared by the plugin, the LUT generator and the tests)
# ---------------------------------------------------------------------------
set(CHROMA_CORE_SOURCES
    src/ColorScience.cpp
    src/Looks.cpp
    src/LutEngine.cpp
    src/ColorPipeline.cpp
    src/GpuKernels.cpp
    src/GpuOpenCL.cpp
    src/Localization.cpp
    src/MiniJson.cpp
    src/PngEncoder.cpp
    src/AiAssistant.cpp
    src/MiniJson.h
    src/PngEncoder.h
    src/AiAssistant.h
    src/HttpClient.h
    src/ColorScience.h
    src/Looks.h
    src/LutEngine.h
    src/ColorPipeline.h
    src/GpuRender.h
    src/MiniCL.h
)
if (APPLE)
    list(APPEND CHROMA_CORE_SOURCES src/GpuMetal.mm src/HttpClientMac.mm)
    set_source_files_properties(src/GpuMetal.mm src/HttpClientMac.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
else()
    list(APPEND CHROMA_CORE_SOURCES src/HttpClient.cpp)
endif()
add_library(chroma_core STATIC ${CHROMA_CORE_SOURCES})
if (MSVC)
    set_target_properties(chroma_core PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
if (APPLE)
    target_link_libraries(chroma_core PUBLIC "-framework Metal" "-framework Foundation" "-framework CoreFoundation")
elseif (WIN32)
    target_link_libraries(chroma_core PUBLIC winhttp)
endif()
if (MSVC)
    target_compile_options(chroma_core PRIVATE /O2 /W3)
else()
    target_compile_options(chroma_core PRIVATE -O3 -Wall -Wextra -Wno-unused-parameter)
endif()
if (UNIX AND NOT APPLE)
    target_link_libraries(chroma_core PUBLIC dl pthread)
endif()

# ---------------------------------------------------------------------------
# OpenFX plugin
# ---------------------------------------------------------------------------
set(CHROMA_PLUGIN_SOURCES src/ChromaPlugin.cpp src/ChromaPlugin.h src/NativeDialog.h)
if (APPLE)
    list(APPEND CHROMA_PLUGIN_SOURCES src/NativeDialogMac.mm)
    set_source_files_properties(src/NativeDialogMac.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
else()
    list(APPEND CHROMA_PLUGIN_SOURCES src/NativeDialog.cpp)
endif()
add_library(ChromaPro MODULE ${CHROMA_PLUGIN_SOURCES})
target_link_libraries(ChromaPro PRIVATE chroma_core)
if (APPLE)
    target_link_libraries(ChromaPro PRIVATE "-framework Cocoa")
elseif (WIN32)
    target_link_libraries(ChromaPro PRIVATE ole32 shell32 uuid user32)
endif()
set_target_properties(ChromaPro PROPERTIES
    PREFIX ""
    SUFFIX ".ofx"
    OUTPUT_NAME "ChromaPro"
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
)
if (MSVC)
    target_compile_options(ChromaPro PRIVATE /O2 /W3)
else()
    target_compile_options(ChromaPro PRIVATE -O3 -Wall -Wextra -Wno-unused-parameter)
endif()
if (APPLE)
    set_target_properties(ChromaPro PROPERTIES LINK_FLAGS "-Wl,-exported_symbol,_OfxGetPlugin -Wl,-exported_symbol,_OfxGetNumberOfPlugins -Wl,-exported_symbol,_OfxSetHost")
elseif (UNIX)
    set_target_properties(ChromaPro PROPERTIES LINK_FLAGS "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/ofx_exports.map")
endif()

# Bundle packaging
set(BUNDLE_DIR "${CMAKE_BINARY_DIR}/ChromaPro.ofx.bundle/Contents")
if (WIN32)
    set(OFX_BINARY_DIR "${BUNDLE_DIR}/Win64")
elseif (APPLE)
    set(OFX_BINARY_DIR "${BUNDLE_DIR}/MacOS")
else()
    set(OFX_BINARY_DIR "${BUNDLE_DIR}/Linux-x86-64")
endif()

add_custom_command(TARGET ChromaPro POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${OFX_BINARY_DIR}"
    COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:ChromaPro>" "${OFX_BINARY_DIR}/"
    COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_SOURCE_DIR}/packaging/Info.plist" "${BUNDLE_DIR}/Info.plist"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${BUNDLE_DIR}/Resources"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/assets/LUTs" "${BUNDLE_DIR}/Resources/LUTs"
    COMMENT "Packaging ChromaPro.ofx.bundle for DaVinci Resolve"
)

# ---------------------------------------------------------------------------
# Tools
# ---------------------------------------------------------------------------
if (CHROMA_BUILD_TOOLS)
    add_executable(chroma_lutgen tools/lutgen/lutgen.cpp)
    target_link_libraries(chroma_lutgen PRIVATE chroma_core)

    add_executable(chroma_selftest tools/selftest/selftest.cpp)
    target_link_libraries(chroma_selftest PRIVATE chroma_core)

    # Mock OpenFX host: loads the real ChromaPro.ofx with dlopen and exercises it end-to-end
    add_executable(chroma_mockhost tools/mockhost/mockhost.cpp)
    if (MSVC)
        # Keep mockhost on /MD (just like DaVinci Resolve) to test /MD host loading /MT ChromaPro.ofx
        set_target_properties(chroma_mockhost PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
    elseif (UNIX AND NOT APPLE)
        target_link_libraries(chroma_mockhost PRIVATE dl pthread)
    endif()
    add_dependencies(chroma_mockhost ChromaPro)

    add_executable(chroma_dctlcheck tools/dctlcheck/dctlcheck.cpp)
    target_link_libraries(chroma_dctlcheck PRIVATE chroma_core)

    add_executable(chroma_gputest tools/gputest/gputest.cpp)
    target_link_libraries(chroma_gputest PRIVATE chroma_core)

    # Timing of the hot paths (LUT bake per slider tick, CPU frame, AI snapshot)
    add_executable(chroma_bench tools/bench/bench.cpp)
    target_link_libraries(chroma_bench PRIVATE chroma_core)

    enable_testing()
    add_test(NAME chroma_dctlcheck COMMAND chroma_dctlcheck)
    add_test(NAME chroma_gputest COMMAND chroma_gputest)
    add_test(NAME chroma_selftest COMMAND chroma_selftest)
    add_test(NAME chroma_mockhost COMMAND chroma_mockhost $<TARGET_FILE:ChromaPro>)
endif()
