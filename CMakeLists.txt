cmake_minimum_required(VERSION 3.21)
project(OniMD LANGUAGES CXX)

find_package(SDL2 CONFIG REQUIRED)
find_package(SDL2_ttf CONFIG REQUIRED)

add_executable(OniMD src/main.cpp src/document.cpp src/markdown_list.cpp src/theme.cpp src/writing_dictionary.cpp)
set_target_properties(OniMD PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED YES
    CXX_EXTENSIONS NO
)
target_compile_definitions(OniMD PRIVATE SDL_MAIN_HANDLED)
target_link_libraries(OniMD PRIVATE SDL2::SDL2 SDL2_ttf::SDL2_ttf)

# Embed the window icon so launching the executable works from any directory.
set(window_icon "${CMAKE_CURRENT_SOURCE_DIR}/assets/onimd-window.bmp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${window_icon}")
file(READ "${window_icon}" window_icon_hex HEX)
string(REGEX REPLACE "(..)" "    0x\\1,\n" window_icon_bytes "${window_icon_hex}")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/onimd_window_icon.hpp"
    CONTENT "inline constexpr unsigned char onimdWindowIcon[] = {\n${window_icon_bytes}};\n")
target_include_directories(OniMD PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")

# Keep the bundled reference tabs available without a working directory or a network connection.
set(shortcuts_markdown "${CMAKE_CURRENT_SOURCE_DIR}/docs/Shortcuts.md")
set(credits_markdown "${CMAKE_CURRENT_SOURCE_DIR}/docs/Credits.md")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${shortcuts_markdown}" "${credits_markdown}")
file(READ "${shortcuts_markdown}" shortcuts_text)
file(READ "${credits_markdown}" credits_text)
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/onimd_reference.hpp" CONTENT [=[
#pragma once
namespace ReferenceText {
inline constexpr char shortcuts[] = R"onimdReference(@shortcuts_text@)onimdReference";
inline constexpr char credits[] = R"onimdReference(@credits_text@)onimdReference";
}
]=] @ONLY)

add_custom_command(TARGET OniMD POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/src/PHOSPHOR-LICENSE.txt" "$<TARGET_FILE_DIR:OniMD>"
    VERBATIM
)

# Keep the offline dictionaries and their licenses alongside the executable.
add_custom_target(onimd_dictionaries
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/dictionaries" "$<TARGET_FILE_DIR:OniMD>/dictionaries"
    VERBATIM
)
add_dependencies(OniMD onimd_dictionaries)

# Ship the redistributable typefaces and their licenses for offline use.
file(GLOB onimd_font_files CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/*")
add_custom_target(onimd_fonts
    COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:OniMD>/fonts"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${onimd_font_files} "$<TARGET_FILE_DIR:OniMD>/fonts"
    VERBATIM
)
add_dependencies(OniMD onimd_fonts)

if(MINGW AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    # Keep the LLVM-MinGW runtime in the executable.
    target_link_options(OniMD PRIVATE -static)
endif()

if(WIN32)
    enable_language(RC)
    target_sources(OniMD PRIVATE src/onimd.rc)
    target_include_directories(OniMD PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/assets")
    set_source_files_properties(src/onimd.rc PROPERTIES
        OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/assets/onimd.ico")
    target_link_libraries(OniMD PRIVATE advapi32 dwmapi comdlg32 ole32 shell32 uuid)
    add_custom_command(TARGET OniMD POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            $<TARGET_RUNTIME_DLLS:OniMD> "$<TARGET_FILE_DIR:OniMD>"
        COMMAND_EXPAND_LISTS
        VERBATIM
    )
endif()

if(APPLE)
    find_library(ONIMD_CORE_FOUNDATION CoreFoundation REQUIRED)
    target_link_libraries(OniMD PRIVATE "${ONIMD_CORE_FOUNDATION}")
endif()
