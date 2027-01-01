cmake_minimum_required(VERSION 3.21)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" onimd_source_version LIMIT_COUNT 1)
project(OniMD VERSION "${onimd_source_version}" LANGUAGES CXX)
if(NOT DEFINED ONIMD_VERSION)
    set(ONIMD_VERSION "${PROJECT_VERSION}")
endif()
if(NOT ONIMD_VERSION MATCHES "^[0-9]+[.][0-9]+[.][0-9]+$")
    message(FATAL_ERROR "ONIMD_VERSION must be in major.minor.patch format.")
endif()
set(onimd_version "${ONIMD_VERSION}")

if(ONIMD_SWITCH)
    enable_language(C)
    set(ONIMD_KEYBOARD_TACO_DIR "" CACHE PATH "KeyboardTaco source directory")
    set(ONIMD_KEYBOARD_TACO_KIP "" CACHE FILEPATH "Built KeyboardTaco HCI module for on-console setup")
    if(DEFINED ONIMD_SWITCH_VERSION)
        set(onimd_version "${ONIMD_SWITCH_VERSION}")
    endif()
    if(NOT EXISTS "${ONIMD_KEYBOARD_TACO_DIR}/include/keyboard_taco/k380_input.h")
        message(FATAL_ERROR "Set ONIMD_KEYBOARD_TACO_DIR to the KeyboardTaco repository.")
    endif()
    set(switch_portlibs "$ENV{DEVKITPRO}/portlibs/switch")
    if(NOT EXISTS "${switch_portlibs}/include/SDL2/SDL.h" OR
       NOT EXISTS "${switch_portlibs}/lib/libSDL2_ttf.a")
        message(FATAL_ERROR "Install the devkitPro switch-sdl2 and switch-sdl2_ttf packages.")
    endif()
else()
    find_package(SDL2 CONFIG REQUIRED)
    find_package(SDL2_ttf CONFIG REQUIRED)
endif()

# Build the pinned upstream Hunspell sources offline.
set(hunspell_source "${CMAKE_CURRENT_BINARY_DIR}/hunspell-1.7.3/src/hunspell")
if(NOT EXISTS "${hunspell_source}/hunspell.hxx")
    file(ARCHIVE_EXTRACT INPUT "${CMAKE_CURRENT_SOURCE_DIR}/vendor/hunspell-v1.7.3.tar.gz"
        DESTINATION "${CMAKE_CURRENT_BINARY_DIR}" PATTERNS "hunspell-1.7.3/src/hunspell/*")
endif()
set(hunspell_license_dir "${CMAKE_CURRENT_BINARY_DIR}/hunspell-1.7.3")
if(NOT EXISTS "${hunspell_license_dir}/license.hunspell")
    file(ARCHIVE_EXTRACT INPUT "${CMAKE_CURRENT_SOURCE_DIR}/vendor/hunspell-v1.7.3.tar.gz"
        DESTINATION "${CMAKE_CURRENT_BINARY_DIR}"
        PATTERNS "hunspell-1.7.3/COPYING*" "hunspell-1.7.3/license.*")
endif()

set(hunspell_csutil "${hunspell_source}/csutil.cxx")
if(MINGW)
    # Upstream's wide-path branch is MSVC-only. Preserve UTF-8 paths with LLVM-MinGW.
    file(READ "${hunspell_csutil}" hunspell_csutil_text)
    string(REPLACE "#include <windows.h>" "#include <windows.h>\n#include <filesystem>"
        hunspell_csutil_text "${hunspell_csutil_text}")
    string(REPLACE "  stream.open(path, mode);" "  stream.open(std::filesystem::u8path(path), mode);"
        hunspell_csutil_text "${hunspell_csutil_text}")
    set(hunspell_csutil "${CMAKE_CURRENT_BINARY_DIR}/onimd_hunspell_csutil.cxx")
    file(CONFIGURE OUTPUT "${hunspell_csutil}" CONTENT "${hunspell_csutil_text}" @ONLY)
endif()
add_library(onimd_hunspell STATIC
    "${hunspell_source}/affentry.cxx"
    "${hunspell_source}/affixmgr.cxx"
    "${hunspell_csutil}"
    "${hunspell_source}/filemgr.cxx"
    "${hunspell_source}/hashmgr.cxx"
    "${hunspell_source}/hunspell.cxx"
    "${hunspell_source}/hunzip.cxx"
    "${hunspell_source}/phonet.cxx"
    "${hunspell_source}/replist.cxx"
    "${hunspell_source}/suggestmgr.cxx"
)
target_include_directories(onimd_hunspell PUBLIC "${hunspell_source}")
target_compile_definitions(onimd_hunspell PUBLIC HUNSPELL_STATIC)
target_compile_features(onimd_hunspell PRIVATE cxx_std_17)

add_executable(OniMD src/main.cpp src/document.cpp src/markdown_list.cpp src/theme.cpp src/writing_dictionary.cpp src/spelling_dictionary.cpp)
set_target_properties(OniMD PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED YES
    CXX_EXTENSIONS NO
)
target_compile_definitions(OniMD PRIVATE SDL_MAIN_HANDLED ONIMD_APP_VERSION="${onimd_version}")
if(ONIMD_SWITCH)
    set(kt "${ONIMD_KEYBOARD_TACO_DIR}")
    target_sources(OniMD PRIVATE src/switch_keyboard.cpp
        "${kt}/src/k380_text.cpp"
        "${kt}/probe/setup.c" "${kt}/probe/setup_ini.c" "${kt}/probe/setup_asset.c")
    target_include_directories(OniMD PRIVATE "${kt}/include" "${kt}/probe"
        "$ENV{DEVKITPRO}/libnx/include" "${switch_portlibs}/include/SDL2")
    target_link_directories(OniMD PRIVATE "$ENV{DEVKITPRO}/libnx/lib" "${switch_portlibs}/lib")
    target_link_options(OniMD PRIVATE "-specs=$ENV{DEVKITPRO}/libnx/switch.specs")
    target_link_libraries(OniMD PRIVATE onimd_hunspell
        -Wl,--start-group SDL2_ttf SDL2 harfbuzz freetype png z bz2 EGL glapi drm_nouveau nx pthread -Wl,--end-group)

    if(ONIMD_KEYBOARD_TACO_KIP)
        if(NOT EXISTS "${ONIMD_KEYBOARD_TACO_KIP}")
            message(FATAL_ERROR "The KeyboardTaco KIP does not exist: ${ONIMD_KEYBOARD_TACO_KIP}")
        endif()
        set(setup_dir "${CMAKE_CURRENT_BINARY_DIR}/setup")
        file(MAKE_DIRECTORY "${setup_dir}")
        set(kip_object "${setup_dir}/k380-hci.o")
        add_custom_command(OUTPUT "${kip_object}"
            COMMAND "${CMAKE_COMMAND}" -E copy "${ONIMD_KEYBOARD_TACO_KIP}" k380-hci.kip
            COMMAND "${CMAKE_OBJCOPY}" -I binary -O elf64-littleaarch64 -B aarch64
                --rename-section .data=.rodata,alloc,load,readonly,data,contents k380-hci.kip "${kip_object}"
            DEPENDS "${ONIMD_KEYBOARD_TACO_KIP}"
            WORKING_DIRECTORY "${setup_dir}"
            VERBATIM)
        set_source_files_properties("${kt}/probe/setup_asset.c" PROPERTIES COMPILE_DEFINITIONS KT_EMBEDDED_KIP)
        set_source_files_properties("${kip_object}" PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
        target_sources(OniMD PRIVATE "${kip_object}")
    endif()
    set(asset_directory "${CMAKE_CURRENT_BINARY_DIR}/romfs")
    find_program(nacptool nacptool HINTS "$ENV{DEVKITPRO}/tools/bin" REQUIRED NO_CMAKE_FIND_ROOT_PATH)
    find_program(elf2nro elf2nro HINTS "$ENV{DEVKITPRO}/tools/bin" REQUIRED NO_CMAKE_FIND_ROOT_PATH)
    set(hbmenu_icon "${CMAKE_CURRENT_SOURCE_DIR}/assets/onimd-hbmenu.jpg")
    add_custom_target(OniMD_nro ALL
        COMMAND "${nacptool}" --create "OniMD" "TacoMD" "${onimd_version}" OniMD.nacp
        COMMAND "${elf2nro}" "$<TARGET_FILE:OniMD>" OniMD.nro --nacp=OniMD.nacp "--icon=${hbmenu_icon}" "--romfsdir=${asset_directory}"
        BYPRODUCTS OniMD.nro OniMD.nacp
        DEPENDS OniMD "${hbmenu_icon}" VERBATIM)
else()
    target_link_libraries(OniMD PRIVATE SDL2::SDL2 SDL2_ttf::SDL2_ttf onimd_hunspell)
    set(asset_directory "$<TARGET_FILE_DIR:OniMD>")
endif()

# Embed the window icon so launching the executable works from any directory.
set(window_icon "${CMAKE_CURRENT_SOURCE_DIR}/assets/onimd-window.bmp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${window_icon}")
file(READ "${window_icon}" window_icon_hex HEX)
string(REGEX REPLACE "(..)" "    0x\\1,\n" window_icon_bytes "${window_icon_hex}")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/onimd_window_icon.hpp"
    CONTENT "inline constexpr unsigned char onimdWindowIcon[] = {\n${window_icon_bytes}};\n")
target_include_directories(OniMD PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")

# Keep the bundled reference tabs available without a working directory or a network connection.
if(ONIMD_SWITCH)
    set(welcome_markdown "${CMAKE_CURRENT_SOURCE_DIR}/docs/Welcome-Switch.md")
else()
    set(welcome_markdown "${CMAKE_CURRENT_SOURCE_DIR}/docs/Welcome.md")
endif()
set(shortcuts_markdown "${CMAKE_CURRENT_SOURCE_DIR}/docs/Shortcuts.md")
set(credits_markdown "${CMAKE_CURRENT_SOURCE_DIR}/docs/Credits.md")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${welcome_markdown}" "${shortcuts_markdown}" "${credits_markdown}")
file(READ "${welcome_markdown}" welcome_text)
file(READ "${shortcuts_markdown}" shortcuts_text)
file(READ "${credits_markdown}" credits_text)
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/onimd_reference.hpp" CONTENT [=[
#pragma once
namespace ReferenceText {
inline constexpr char welcome[] = R"onimdReference(@welcome_text@)onimdReference";
inline constexpr char shortcuts[] = R"onimdReference(@shortcuts_text@)onimdReference";
inline constexpr char credits[] = R"onimdReference(@credits_text@)onimdReference";
}
]=] @ONLY)

add_custom_command(TARGET OniMD POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/src/PHOSPHOR-LICENSE.txt" "${asset_directory}"
    VERBATIM
)

# Keep the offline dictionaries and their licenses alongside the executable.
add_custom_target(onimd_dictionaries
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/dictionaries" "${asset_directory}/dictionaries"
    VERBATIM
)
add_dependencies(OniMD onimd_dictionaries)

# Ship the redistributable typefaces and their licenses for offline use.
file(GLOB onimd_font_files CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/*")
add_custom_target(onimd_fonts
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${asset_directory}/fonts"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${onimd_font_files} "${asset_directory}/fonts"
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

set(onimd_licenses "${CMAKE_CURRENT_SOURCE_DIR}/src/PHOSPHOR-LICENSE.txt"
    "${hunspell_license_dir}/COPYING" "${hunspell_license_dir}/COPYING.LESSER"
    "${hunspell_license_dir}/COPYING.MPL" "${hunspell_license_dir}/license.hunspell"
    "${hunspell_license_dir}/license.myspell")
if(ONIMD_SWITCH)
    add_custom_target(onimd_licenses
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${asset_directory}/licenses"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${onimd_licenses} "${asset_directory}/licenses"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE" "${asset_directory}"
        VERBATIM)
    add_dependencies(OniMD_nro onimd_licenses)
else()
    install(TARGETS OniMD RUNTIME DESTINATION .)
    install(DIRECTORY assets/fonts assets/dictionaries DESTINATION .)
    install(FILES LICENSE DESTINATION .)
    install(FILES ${onimd_licenses} DESTINATION licenses)
    if(WIN32)
        install(FILES $<TARGET_RUNTIME_DLLS:OniMD> DESTINATION .)
    endif()
endif()
