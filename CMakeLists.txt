cmake_minimum_required(VERSION 3.16)
project(ChromaPro VERSION 1.0.2 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if (APPLE)
    # Universal Binary (Apple Silicon M1/M2/M3/M4 + Intel)
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "" FORCE)
endif()

if (MSVC)
    add_compile_definitions(NOMINMAX _CRT_SECURE_NO_WARNINGS)
endif()

include_directories(
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/include/ofx
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

set(SOURCES
    src/ChromaPlugin.cpp
    src/ColorScience.cpp
    src/LutEngine.cpp
)

set(HEADERS
    src/ChromaPlugin.h
    src/ColorScience.h
    src/LutEngine.h
)

add_library(ChromaPro SHARED ${SOURCES} ${HEADERS})

set_target_properties(ChromaPro PROPERTIES
    PREFIX ""
    SUFFIX ".ofx"
    OUTPUT_NAME "ChromaPro"
    WINDOWS_EXPORT_ALL_SYMBOLS ON
)

# Cross-platform compiler optimizations
if (MSVC)
    target_compile_options(ChromaPro PRIVATE /O2 /fp:fast /W3)
else()
    target_compile_options(ChromaPro PRIVATE -O3 -ffast-math -fPIC -Wall)
endif()

# Bundle packaging logic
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
    COMMAND ${CMAKE_COMMAND} -E make_directory "${BUNDLE_DIR}/Resources"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/assets/LUTs" "${BUNDLE_DIR}/Resources/LUTs"
    COMMENT "Packaging ChromaPro.ofx.bundle for DaVinci Resolve"
)
