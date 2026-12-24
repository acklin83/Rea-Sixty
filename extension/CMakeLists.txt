cmake_minimum_required(VERSION 3.20)
project(reaper_uf8 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# ----- REAPER SDK + WDL (fetch if missing) ------------------------------------
# reaper_plugin.h on non-Windows includes "../WDL/swell/swell.h" relative to
# the sdk directory. We vendor both repos into vendor/ so the relative path
# resolves: vendor/reaper-sdk/sdk/reaper_plugin.h -> vendor/WDL/swell/swell.h
set(VENDOR_DIR "${CMAKE_CURRENT_SOURCE_DIR}/vendor")
set(REAPER_SDK_DIR "${VENDOR_DIR}/reaper-sdk")
set(WDL_DIR        "${VENDOR_DIR}/WDL")

include(FetchContent)
if(NOT EXISTS "${REAPER_SDK_DIR}/sdk/reaper_plugin.h")
    FetchContent_Declare(reaper_sdk
        GIT_REPOSITORY https://github.com/justinfrankel/reaper-sdk.git
        GIT_TAG main
        SOURCE_DIR "${REAPER_SDK_DIR}"
    )
    FetchContent_MakeAvailable(reaper_sdk)
endif()
if(NOT EXISTS "${WDL_DIR}/WDL/swell/swell.h")
    FetchContent_Declare(wdl
        GIT_REPOSITORY https://github.com/justinfrankel/WDL.git
        GIT_TAG main
        SOURCE_DIR "${WDL_DIR}"
    )
    FetchContent_MakeAvailable(wdl)
endif()

# ----- WDL patch: jsonparse.h leaks one element per object key ----------------
# ⛔ THIS IS NOT OUR BUG AND IT IS STILL OURS TO CARRY. In
# wdl_json_parser::parse_internal, an object member parses its KEY into a fresh
# element, keeps only that element's string pointer (m_object_names->Add), adds
# the VALUE to the tree, and drops the key element on the floor. It is reachable
# from nothing, so dispose_element(root) cannot find it and ~wdl_json_parser
# cannot free it: 32 bytes leaked per key, per parse, for ever.
#
# One-shot parses hid it for years. The Hue worker parses the bridge once a
# second and it came to 10'000 leaked elements a second, about a gigabyte an
# hour, measured on 2026-08-27 (the same day the tree leak in JsonTree.h took
# the machine down; that one was ours, this one is upstream's).
#
# vendor/ is gitignored and CMake fetches WDL fresh, so an edit in the working
# copy would work here and be gone on CI. Hence the patch lives here, runs on
# every configure, is idempotent via its marker, and FAILS THE BUILD if the
# anchor line ever moves, rather than silently leaking again.
set(REASIXTY_JSONPARSE "${WDL_DIR}/WDL/jsonparse.h")
if(EXISTS "${REASIXTY_JSONPARSE}")
    file(READ "${REASIXTY_JSONPARSE}" _reasixty_jp)
    string(FIND "${_reasixty_jp}" "rea-sixty: key element" _reasixty_jp_marker)
    if(_reasixty_jp_marker EQUAL -1)
        string(FIND "${_reasixty_jp}" "obj->m_array->Add(obj2);" _reasixty_jp_anchor)
        if(_reasixty_jp_anchor EQUAL -1)
            message(FATAL_ERROR
                "WDL jsonparse.h no longer has the object-member line this build "
                "patches for its key-element leak. Check upstream: if it is fixed "
                "there, drop this block; if it only moved, re-point the anchor. "
                "Do NOT ship without one or the other.")
        endif()
        string(REPLACE
            "obj->m_array->Add(obj2);"
            "obj->m_array->Add(obj2);\n            dispose_element(obj1); // rea-sixty: key element belongs to nobody"
            _reasixty_jp "${_reasixty_jp}")
        file(WRITE "${REASIXTY_JSONPARSE}" "${_reasixty_jp}")
        message(STATUS "Patched WDL jsonparse.h (object-key element leak)")
    endif()
endif()

# reaper_plugin.h does `#include "../WDL/swell/swell.h"` — expects WDL to
# live as a sibling of the sdk/ directory. POSIX uses a symlink; Windows
# falls back to a copy because symbolic links there need admin / dev mode.
# ⛔ RELATIVE ON POSIX: one source tree built on the Mac and in a Linux container
# (/src) saw an absolute link dangle on the other side, and each configure
# turned it to its own path (17.12.2026). A link that points nowhere is
# replaced.
if(NOT EXISTS "${REAPER_SDK_DIR}/WDL/swell/swell.h")
    if(IS_SYMLINK "${REAPER_SDK_DIR}/WDL")
        file(REMOVE "${REAPER_SDK_DIR}/WDL")
    endif()
    if(WIN32)
        file(CREATE_LINK "${WDL_DIR}/WDL" "${REAPER_SDK_DIR}/WDL"
             COPY_ON_ERROR SYMBOLIC)
    else()
        file(CREATE_LINK "../WDL/WDL" "${REAPER_SDK_DIR}/WDL" SYMBOLIC)
    endif()
endif()

# ----- libusb + hidapi --------------------------------------------------------
# macOS: brew install libusb hidapi  → discovered via pkg-config.
# Linux: apt install libusb-1.0-0-dev libhidapi-dev → same path.
# Windows: pkg-config isn't usually present. Either let CMake find a
# vcpkg-installed copy via find_package, or point us at a prebuilt drop
# with -DLIBUSB_ROOT=<path> / -DHIDAPI_ROOT=<path>. The Root variants
# match libusb's MSVC release layout (include/, MS64/dll/) and hidapi's
# Windows release layout (include/, x64/).
if(WIN32)
    if(NOT LIBUSB_ROOT)
        message(FATAL_ERROR
            "Set -DLIBUSB_ROOT=<path>. Expected layout: include/libusb-1.0/libusb.h, MS64/dll/libusb-1.0.lib (libusb MSVC release).")
    endif()
    if(NOT HIDAPI_ROOT)
        message(FATAL_ERROR
            "Set -DHIDAPI_ROOT=<path>. Expected layout: include/hidapi.h, x64/hidapi.lib (hidapi Windows release).")
    endif()
    add_library(reasixty_libusb INTERFACE)
    target_include_directories(reasixty_libusb INTERFACE
        "${LIBUSB_ROOT}/include")
    # Pick the per-MSVC subtree from the libusb release zip. Default to
    # VS2022; override with -DLIBUSB_MSVC=VS2019 etc. if a different
    # toolset is in use.
    if(NOT LIBUSB_MSVC)
        set(LIBUSB_MSVC "VS2022")
    endif()
    target_link_libraries(reasixty_libusb INTERFACE
        "${LIBUSB_ROOT}/${LIBUSB_MSVC}/MS64/dll/libusb-1.0.lib")
    add_library(reasixty_hidapi INTERFACE)
    target_include_directories(reasixty_hidapi INTERFACE
        "${HIDAPI_ROOT}/include")
    target_link_libraries(reasixty_hidapi INTERFACE
        "${HIDAPI_ROOT}/x64/hidapi.lib")
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(LIBUSB REQUIRED IMPORTED_TARGET libusb-1.0)
    # macOS exposes the hidapi module as plain "hidapi" (Homebrew). Linux
    # splits it into hidapi-hidraw (kernel-backed) and hidapi-libusb
    # (libusb-backed). Prefer hidraw on Linux so UC1's HID access doesn't
    # contend with libusb's UF8 claim on the same root hub.
    pkg_check_modules(HIDAPI IMPORTED_TARGET hidapi)
    if(NOT HIDAPI_FOUND)
        pkg_check_modules(HIDAPI IMPORTED_TARGET hidapi-hidraw)
    endif()
    if(NOT HIDAPI_FOUND)
        pkg_check_modules(HIDAPI REQUIRED IMPORTED_TARGET hidapi-libusb)
    endif()
    add_library(reasixty_libusb INTERFACE)
    target_link_libraries(reasixty_libusb INTERFACE PkgConfig::LIBUSB)
    add_library(reasixty_hidapi INTERFACE)
    target_link_libraries(reasixty_hidapi INTERFACE PkgConfig::HIDAPI)
endif()

# ----- the plugin -------------------------------------------------------------
# Generated header holding the current HEAD commit count + git-describe
# version string. Must regenerate on EVERY build because the inputs (git
# HEAD, tag list, working-tree dirty bit) change without touching any
# source file CMake can dependency-track. The previous OUTPUT+DEPENDS
# pattern only re-ran when the .cmake script itself changed, so a
# tag-push between builds produced a stale REASIXTY_VERSION_STR baked
# into the dylib (v0.1.8 Mac release shipped with v0.1.7-5-…-dirty).
# The script itself short-circuits when the new content matches the old,
# so always-run is cheap and doesn't trigger needless recompiles.
set(REASIXTY_COMMIT_HEADER "${CMAKE_CURRENT_BINARY_DIR}/generated/commit_count.h")
add_custom_target(reasixty_commit_count_gen ALL
    BYPRODUCTS ${REASIXTY_COMMIT_HEADER}
    COMMAND ${CMAKE_COMMAND}
        -DOUTFILE=${REASIXTY_COMMIT_HEADER}
        -DGIT_ROOT=${CMAKE_SOURCE_DIR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/write_commit_count.cmake
    COMMENT "Updating commit count + version for About"
    VERBATIM)
# Force SettingsScreen.cpp recompile when the header content changes so
# REASIXTY_VERSION_STR / REASIXTY_COMMIT_COUNT actually update in the
# binary. (Without this the new header could exist on disk but cached
# .o files would keep the old macro values.)
set_source_files_properties(src/SettingsScreen.cpp src/BuildId.cpp
    PROPERTIES OBJECT_DEPENDS ${REASIXTY_COMMIT_HEADER})

# Bake extension/resources/factory.rea60config into a header so a
# user-triggered "Reset to factory defaults" works on a fresh REAPER
# install without needing the file on disk.
set(REASIXTY_FACTORY_BUNDLE_SRC
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/factory.rea60config")
set(REASIXTY_FACTORY_BUNDLE_HEADER
    "${CMAKE_CURRENT_BINARY_DIR}/generated/factory_bundle.h")
add_custom_command(
    OUTPUT ${REASIXTY_FACTORY_BUNDLE_HEADER}
    COMMAND ${CMAKE_COMMAND}
        -DSRCFILE=${REASIXTY_FACTORY_BUNDLE_SRC}
        -DOUTFILE=${REASIXTY_FACTORY_BUNDLE_HEADER}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_factory_bundle.cmake
    DEPENDS
        ${REASIXTY_FACTORY_BUNDLE_SRC}
        ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_factory_bundle.cmake
    COMMENT "Embedding factory.rea60config"
    VERBATIM
)
add_custom_target(reasixty_factory_bundle_gen ALL
    DEPENDS ${REASIXTY_FACTORY_BUNDLE_HEADER})

# Same embedding pattern for the Rea-Sixty Input Level JSFX probe. The
# extension writes this into <ResourcePath>/Effects/Rea-Sixty/ on load so it
# shows up in REAPER's FX browser without a manual copy.
set(REASIXTY_INPUT_LEVEL_JSFX_SRC
    "${CMAKE_CURRENT_SOURCE_DIR}/jsfx/rea_sixty_input_level.jsfx")
set(REASIXTY_INPUT_LEVEL_JSFX_HEADER
    "${CMAKE_CURRENT_BINARY_DIR}/generated/input_level_jsfx.h")
add_custom_command(
    OUTPUT ${REASIXTY_INPUT_LEVEL_JSFX_HEADER}
    COMMAND ${CMAKE_COMMAND}
        -DSRCFILE=${REASIXTY_INPUT_LEVEL_JSFX_SRC}
        -DOUTFILE=${REASIXTY_INPUT_LEVEL_JSFX_HEADER}
        -DSYMBOL=kInputLevelJsfx
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_factory_bundle.cmake
    DEPENDS
        ${REASIXTY_INPUT_LEVEL_JSFX_SRC}
        ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_factory_bundle.cmake
    COMMENT "Embedding rea_sixty_input_level.jsfx"
    VERBATIM
)
add_custom_target(reasixty_input_level_jsfx_gen ALL
    DEPENDS ${REASIXTY_INPUT_LEVEL_JSFX_HEADER})

# Same embedding pattern for the Inserts overlay / dock-panel companion Lua.
# The extension writes this into <ResourcePath>/Scripts/rea-sixty/ on load and
# can run it straight from Settings via AddRemoveReaScript + Main_OnCommand —
# no ReaPack step, no manual action hunt.
set(REASIXTY_INSERTS_OVERLAY_LUA_SRC
    "${CMAKE_CURRENT_SOURCE_DIR}/scripts/rea_sixty_inserts_overlay.lua")
set(REASIXTY_INSERTS_OVERLAY_LUA_HEADER
    "${CMAKE_CURRENT_BINARY_DIR}/generated/inserts_overlay_lua.h")
add_custom_command(
    OUTPUT ${REASIXTY_INSERTS_OVERLAY_LUA_HEADER}
    COMMAND ${CMAKE_COMMAND}
        -DSRCFILE=${REASIXTY_INSERTS_OVERLAY_LUA_SRC}
        -DOUTFILE=${REASIXTY_INSERTS_OVERLAY_LUA_HEADER}
        -DSYMBOL=kInsertsOverlayLua
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_factory_bundle.cmake
    DEPENDS
        ${REASIXTY_INSERTS_OVERLAY_LUA_SRC}
        ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_factory_bundle.cmake
    COMMENT "Embedding rea_sixty_inserts_overlay.lua"
    VERBATIM
)
add_custom_target(reasixty_inserts_overlay_lua_gen ALL
    DEPENDS ${REASIXTY_INSERTS_OVERLAY_LUA_HEADER})

# Same embedding pattern for the Assignment-HUD companion Lua (ReaImGui
# place-anywhere surface-mockup that mirrors the focused plug-in's UC1 control
# assignments). 2026-06-16: replaced the legacy gfx HUD with the ReaImGui one.
set(REASIXTY_ASSIGNMENT_HUD_LUA_SRC
    "${CMAKE_CURRENT_SOURCE_DIR}/scripts/rea_sixty_assignment_hud_imgui.lua")
set(REASIXTY_ASSIGNMENT_HUD_LUA_HEADER
    "${CMAKE_CURRENT_BINARY_DIR}/generated/assignment_hud_lua.h")
add_custom_command(
    OUTPUT ${REASIXTY_ASSIGNMENT_HUD_LUA_HEADER}
    COMMAND ${CMAKE_COMMAND}
        -DSRCFILE=${REASIXTY_ASSIGNMENT_HUD_LUA_SRC}
        -DOUTFILE=${REASIXTY_ASSIGNMENT_HUD_LUA_HEADER}
        -DSYMBOL=kAssignmentHudLua
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_factory_bundle.cmake
    DEPENDS
        ${REASIXTY_ASSIGNMENT_HUD_LUA_SRC}
        ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_factory_bundle.cmake
    COMMENT "Embedding rea_sixty_assignment_hud_imgui.lua"
    VERBATIM
)
add_custom_target(reasixty_assignment_hud_lua_gen ALL
    DEPENDS ${REASIXTY_ASSIGNMENT_HUD_LUA_HEADER})

# Same embedding pattern for the frameless focused-track panel companion Lua.
# 2026-06-16: replaced the legacy JS_Composite panel with the ReaImGui one.
set(REASIXTY_FOCUSED_PANEL_LUA_SRC
    "${CMAKE_CURRENT_SOURCE_DIR}/scripts/rea_sixty_focused_panel_imgui.lua")
set(REASIXTY_FOCUSED_PANEL_LUA_HEADER
    "${CMAKE_CURRENT_BINARY_DIR}/generated/focused_panel_lua.h")
add_custom_command(
    OUTPUT ${REASIXTY_FOCUSED_PANEL_LUA_HEADER}
    COMMAND ${CMAKE_COMMAND}
        -DSRCFILE=${REASIXTY_FOCUSED_PANEL_LUA_SRC}
        -DOUTFILE=${REASIXTY_FOCUSED_PANEL_LUA_HEADER}
        -DSYMBOL=kFocusedPanelLua
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_factory_bundle.cmake
    DEPENDS
        ${REASIXTY_FOCUSED_PANEL_LUA_SRC}
        ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_factory_bundle.cmake
    COMMENT "Embedding rea_sixty_focused_panel_imgui.lua"
    VERBATIM
)
add_custom_target(reasixty_focused_panel_lua_gen ALL
    DEPENDS ${REASIXTY_FOCUSED_PANEL_LUA_HEADER})

# Same embedding pattern for the transient mode-change banner companion Lua
# (Stream B3, 2026-06-22).
set(REASIXTY_MODE_BANNER_LUA_SRC
    "${CMAKE_CURRENT_SOURCE_DIR}/scripts/rea_sixty_mode_banner.lua")
set(REASIXTY_MODE_BANNER_LUA_HEADER
    "${CMAKE_CURRENT_BINARY_DIR}/generated/mode_banner_lua.h")
add_custom_command(
    OUTPUT ${REASIXTY_MODE_BANNER_LUA_HEADER}
    COMMAND ${CMAKE_COMMAND}
        -DSRCFILE=${REASIXTY_MODE_BANNER_LUA_SRC}
        -DOUTFILE=${REASIXTY_MODE_BANNER_LUA_HEADER}
        -DSYMBOL=kModeBannerLua
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_factory_bundle.cmake
    DEPENDS
        ${REASIXTY_MODE_BANNER_LUA_SRC}
        ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_factory_bundle.cmake
    COMMENT "Embedding rea_sixty_mode_banner.lua"
    VERBATIM
)
add_custom_target(reasixty_mode_banner_lua_gen ALL
    DEPENDS ${REASIXTY_MODE_BANNER_LUA_HEADER})

# The typeface of the focused-track panel and the mode banner (Archivo, two
# weights, with its licence), embedded the same way. The extension writes the
# three files to <ResourcePath>/Scripts/rea-sixty/fonts/ on load, and the two
# scripts load the .ttf files from there through ReaImGui.
set(REASIXTY_COMPANION_FONT_HEADERS "")
foreach(pair
        "Archivo-Regular.ttf|companion_font_regular_ttf.h|kCompanionFontRegular"
        "Archivo-SemiBold.ttf|companion_font_semibold_ttf.h|kCompanionFontSemiBold"
        "OFL-Archivo.txt|companion_font_licence_txt.h|kCompanionFontLicence")
    string(REPLACE "|" ";" parts "${pair}")
    list(GET parts 0 font_file)
    list(GET parts 1 font_header)
    list(GET parts 2 font_symbol)
    set(font_src "${CMAKE_CURRENT_SOURCE_DIR}/scripts/fonts/${font_file}")
    set(font_out "${CMAKE_CURRENT_BINARY_DIR}/generated/${font_header}")
    add_custom_command(
        OUTPUT ${font_out}
        COMMAND ${CMAKE_COMMAND}
            -DSRCFILE=${font_src}
            -DOUTFILE=${font_out}
            -DSYMBOL=${font_symbol}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_factory_bundle.cmake
        DEPENDS
            ${font_src}
            ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_factory_bundle.cmake
        COMMENT "Embedding scripts/fonts/${font_file}"
        VERBATIM
    )
    list(APPEND REASIXTY_COMPANION_FONT_HEADERS ${font_out})
endforeach()
add_custom_target(reasixty_companion_fonts_gen ALL
    DEPENDS ${REASIXTY_COMPANION_FONT_HEADERS})

# Bake the canonical user manual (docs/user-manual.md) into a header so the
# Settings → Manual tab renders it offline, always in lockstep with the repo
# doc — no second copy to maintain, no runtime file to ship.
set(REASIXTY_USER_MANUAL_SRC
    "${CMAKE_CURRENT_SOURCE_DIR}/../docs/user-manual.md")
set(REASIXTY_USER_MANUAL_HEADER
    "${CMAKE_CURRENT_BINARY_DIR}/generated/user_manual.h")
add_custom_command(
    OUTPUT ${REASIXTY_USER_MANUAL_HEADER}
    COMMAND ${CMAKE_COMMAND}
        -DSRCFILE=${REASIXTY_USER_MANUAL_SRC}
        -DOUTFILE=${REASIXTY_USER_MANUAL_HEADER}
        -DSYMBOL=kUserManual
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_factory_bundle.cmake
    DEPENDS
        ${REASIXTY_USER_MANUAL_SRC}
        ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_factory_bundle.cmake
    COMMENT "Embedding docs/user-manual.md"
    VERBATIM
)
add_custom_target(reasixty_user_manual_gen ALL
    DEPENDS ${REASIXTY_USER_MANUAL_HEADER})

# Same embedding pattern for the Windows WinUSB INF. The Settings UI
# (Win-only branch) writes this to %TEMP% and feeds it to pnputil so
# the user can bind WinUSB to UF8 + UC1 with a single elevated click.
if(WIN32)
    set(REASIXTY_WINUSB_INF_SRC
        "${CMAKE_CURRENT_SOURCE_DIR}/resources/rea_sixty_winusb.inf")
    set(REASIXTY_WINUSB_INF_HEADER
        "${CMAKE_CURRENT_BINARY_DIR}/generated/winusb_inf.h")
    add_custom_command(
        OUTPUT ${REASIXTY_WINUSB_INF_HEADER}
        COMMAND ${CMAKE_COMMAND}
            -DSRCFILE=${REASIXTY_WINUSB_INF_SRC}
            -DOUTFILE=${REASIXTY_WINUSB_INF_HEADER}
            -DSYMBOL=kWinUsbInfBytes
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_factory_bundle.cmake
        DEPENDS
            ${REASIXTY_WINUSB_INF_SRC}
            ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_factory_bundle.cmake
        COMMENT "Embedding rea_sixty_winusb.inf"
        VERBATIM
    )
    add_custom_target(reasixty_winusb_inf_gen ALL
        DEPENDS ${REASIXTY_WINUSB_INF_HEADER})
endif()

# The web settings window's page (webui/), embedded the same way: one header per
# file, served from memory by src/webui/WebUi.cpp. No file beside the extension.
set(REASIXTY_WEBUI_HEADERS "")
foreach(pair
        "index.html|webui_index_html.h|kWebUiIndexHtml"
        "app.css|webui_app_css.h|kWebUiAppCss"
        "app.js|webui_app_js.h|kWebUiAppJs"
        "devices.css|webui_devices_css.h|kWebUiDevicesCss"
        "devices.js|webui_devices_js.h|kWebUiDevicesJs"
        "softkeys.css|webui_softkeys_css.h|kWebUiSoftkeysCss"
        "softkeys.js|webui_softkeys_js.h|kWebUiSoftkeysJs"
        "fxlearn.css|webui_fxlearn_css.h|kWebUiFxlearnCss"
        "fxlearn.js|webui_fxlearn_js.h|kWebUiFxlearnJs"
        "hud.css|webui_hud_css.h|kWebUiHudCss"
        "hud.js|webui_hud_js.h|kWebUiHudJs"
        "archivo.woff2|webui_archivo_woff2.h|kWebUiArchivoWoff2")
    string(REPLACE "|" ";" parts "${pair}")
    list(GET parts 0 webui_file)
    list(GET parts 1 webui_header)
    list(GET parts 2 webui_symbol)
    set(webui_src "${CMAKE_CURRENT_SOURCE_DIR}/webui/${webui_file}")
    set(webui_out "${CMAKE_CURRENT_BINARY_DIR}/generated/${webui_header}")
    add_custom_command(
        OUTPUT ${webui_out}
        COMMAND ${CMAKE_COMMAND}
            -DSRCFILE=${webui_src}
            -DOUTFILE=${webui_out}
            -DSYMBOL=${webui_symbol}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_factory_bundle.cmake
        DEPENDS
            ${webui_src}
            ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_factory_bundle.cmake
        COMMENT "Embedding webui/${webui_file}"
        VERBATIM
    )
    list(APPEND REASIXTY_WEBUI_HEADERS ${webui_out})
endforeach()
add_custom_target(reasixty_webui_gen ALL DEPENDS ${REASIXTY_WEBUI_HEADERS})

# The panes of the web settings window: the shell and one model per pane. Listed
# ONCE; the extension, webui_demo and test_webui_panes all take this list, so a
# pane that moves is added here and nowhere else.
set(REASIXTY_WEBUI_PANES
    src/webui/WebUiPages.cpp
    # The manual parsed and its search: the ImGui Manual pane's and the web page's.
    src/ManualModel.cpp
    src/webui/Model_About.cpp
    src/webui/Model_Manual.cpp
    src/webui/Model_Exchange.cpp
    src/webui/Model_Hud.cpp
    src/webui/Model_Hud_Menus.cpp
    # What the extension publishes for a HUD, read back and parsed (HudBackend.h).
    src/webui/HudWire.cpp
    src/webui/Model_Bindings.cpp
    src/webui/Model_Bindings_Editor.cpp
    src/webui/Model_Bindings_Layers.cpp
    src/webui/Model_FxLearn.cpp
    src/webui/Model_FxLearn_Dialogs.cpp
    src/webui/Model_FxLearn_Surface.cpp
    src/webui/Model_Bindings_SoftKeys.cpp
    src/webui/Model_Appearance.cpp
    src/webui/Model_Behaviour.cpp
    src/webui/Model_Devices.cpp
    src/webui/Model_Modes.cpp
    src/webui/Model_Modes_Dyna.cpp
    src/webui/Model_Modes_Hue.cpp
    src/webui/Model_Modes_Obs.cpp
    src/webui/Model_Favourites.cpp
    src/webui/Model_SelectionSets.cpp
    src/webui/Model_StickyPot.cpp
    src/webui/Model_ParameterGroups.cpp
)

add_library(reaper_uf8 MODULE
    src/main.cpp
    # Per-platform location of our diagnostic logs (/tmp vs %TEMP%)
    src/LogPath.cpp
    src/Protocol.cpp
    src/Palette.cpp
    src/Uf1EqCurve.cpp
    src/Uf1Meter.cpp
    src/RmeOsc.cpp
    src/RmeState.cpp
    src/RmeManager.cpp
    src/RmeUf1.cpp
    src/RmeStrip.cpp
    src/Uf1Text.cpp
    src/RmeInput.cpp
    src/RmeFace.cpp
    src/Uf8Rme.cpp
    src/ModeBuiltins.cpp
    src/ModeSettings.cpp
    src/RmeBuiltins.cpp
    src/RmeSoftKeys.cpp
    src/Uf1Pacer.cpp
    src/Uf1SoftKeys.cpp
    src/RmeNames.cpp
    src/TrackName.cpp
    src/PluginMap.cpp
    src/UserPluginCatalog.cpp
    src/AutoLearnEngine.cpp
    src/PluginChunkPatch.cpp
    src/SslPresetLibrary.cpp
    src/FocusedParam.cpp
    src/UF8Device.cpp
    src/UF1Protocol.cpp
    src/Uf1Spread.cpp
    src/UF1Device.cpp
    src/UC1Protocol.cpp
    src/UC1Device.cpp
    src/UC1PluginMap.cpp
    src/UC1Surface.cpp
    src/ColorSync.cpp
    src/MidiBridge.cpp
    # Phase 2.7 — the dockable window and the Settings panes it hosts.
    # (Phase 2.6, the Plug-in Mixer view, was never built; its MixerLayout
    #  scaffold was removed 2026-08-14.)
    src/MixerWindow.cpp
    src/ManualView.cpp
    src/KnobFeelPresets.cpp
    # Build identity, own TU so commit_count.h does not rebuild main.cpp
    src/BuildId.cpp
    src/SettingsScreen.cpp
    # Devices / Appearance / Behaviour panes, split out of SettingsScreen.cpp
    src/SettingsScreen_General.cpp
    src/SettingsScreen_MidiCc.cpp
    src/ThemeBridge.cpp
    # Phase 2.7 Bindings — Phase A
    src/Bindings.cpp
    # Keyboard-macro action type — chord synthesis to REAPER's main window
    src/KeyMacro.cpp
    src/KeyMacroSend.cpp
    # Virtual notch / detent for relative-encoder writes
    src/VirtualNotch.cpp
    # Multi-track parameter sync (8 persistent groups + temp-from-selection)
    src/ParameterGroups.cpp
    # Phase 2.8 — Nav Mode (Markers & Regions) overlay
    src/MarkerOverlay.cpp
    src/NavDispatch.cpp
    # Setup bundle (save/restore of the whole configuration)
    src/SetupBundle.cpp
    # DynaMount Mode — robotic mic-stand control over the LAN
    src/DynaMountClient.cpp
    src/DynaMountManager.cpp
    # Hue Mode — Philips Hue lights on the strips, CLIP API v2 over the LAN
    src/HueColor.cpp
    src/HueClient.cpp
    src/HueManager.cpp
    # OBS Mode — recording, chapter marks and scenes over obs-websocket v5.
    # Own WebSocket and own SHA-256 because the tree has neither and a vendored
    # library would cost notarisation and ReaPack what this costs in lines.
    src/Sha256.cpp
    src/WsClient.cpp
    src/ObsProto.cpp
    src/ObsManager.cpp
    src/StreamDeckBridge.cpp
    # SSL 360°Core impersonator — meter data straight from the SSL plug-in.
    # Self-contained (std lib only, no REAPER API); this is what supplies the
    # CS Gate/Comp gain reduction that no REAPER API exposes.
    src/SslMeterProtocol.cpp
    src/SslCoreImpersonator.cpp
    # Mapping Exchange — async HTTPS client + the in-app Exchange view. One
    # implementation per platform, each self-guarded by its own #if, so the
    # three compile to nothing where they don't apply: macos_http.mm
    # (NSURLSession, added under APPLE below), win_http.cpp (WinHTTP),
    # linux_http.cpp (libcurl via dlopen), HttpClient.cpp (the fallback stub).
    src/HttpClient.cpp
    src/win_http.cpp
    src/WinUsbDriver.cpp
    src/linux_http.cpp
    # Linux keyboard modifiers from the X server, libX11 by dlopen; compiles
    # to nothing elsewhere.
    src/linux_keys.cpp
    src/ExchangeView.cpp
    src/FavouriteNames.cpp
    # Stage 0 of the web-window plan: a test window for developers (ExtState
    # rea_sixty/web_stage0). One half per platform, each guarded by its own #if.
    src/webui/WebSpike.cpp
    src/webui/WebSpike_win.cpp
    src/webui/WebSpike_linux.cpp
    # The web settings window (BAUPLAN.md, stage 1): the local server (with ORC's
    # HTTP and WebSocket half), the shell, one model per pane, a window per platform.
    src/webui/LocalPageServer.cpp
    orc/WebSocket.cpp
    "${WDL_DIR}/WDL/sha.cpp"
    src/webui/WebUi.cpp
    ${REASIXTY_WEBUI_PANES}
    # What the Modes pane's device tabs read and set, from the managers (ModesBackends.h).
    src/webui/Backend_Dyna.cpp
    src/webui/Backend_Hue.cpp
    src/webui/Backend_Obs.cpp
    src/webui/WebUiWindow_win.cpp
    src/webui/WebUiWindow_linux.cpp
)

if(APPLE)
    # NSSavePanel-backed save dialog for layer export. See
    # macos_save_dialog.mm for why we bypass SWELL/plugin_getapi.
    target_sources(reaper_uf8 PRIVATE
        src/macos_save_dialog.mm
        src/macos_open_dialog.mm)
    set_source_files_properties(
        src/macos_save_dialog.mm
        src/macos_open_dialog.mm
        PROPERTIES COMPILE_FLAGS "-fno-objc-arc")
    # AppKit window-positioning helpers for the pin-FX-GUI feature.
    # Same rationale as the save dialog: SWELL SetWindowPos /
    # GetWindowRect / GetSystemMetrics aren't reliably reachable on
    # macOS 15.
    target_sources(reaper_uf8 PRIVATE src/macos_pin_fx_gui.mm)
    set_source_files_properties(src/macos_pin_fx_gui.mm PROPERTIES
        COMPILE_FLAGS "-fno-objc-arc")
    # The wheel event of the Mousewheel encoder mode, into REAPER's own windows.
    target_sources(reaper_uf8 PRIVATE src/macos_scroll.mm)
    set_source_files_properties(src/macos_scroll.mm PROPERTIES
        COMPILE_FLAGS "-fno-objc-arc")
    # NSURLSession HTTPS client for the mapping exchange. -fno-objc-arc to
    # match the other .mm files; the shared state manages task lifetime.
    target_sources(reaper_uf8 PRIVATE src/macos_http.mm)
    set_source_files_properties(src/macos_http.mm PROPERTIES
        COMPILE_FLAGS "-fno-objc-arc")
    # The stage-0 web test window (WKWebView). New code, so with ARC.
    target_sources(reaper_uf8 PRIVATE src/webui/WebSpike_mac.mm src/webui/WebUiWindow_mac.mm)
    set_source_files_properties(src/webui/WebSpike_mac.mm src/webui/WebUiWindow_mac.mm PROPERTIES
        COMPILE_FLAGS "-fobjc-arc")
endif()

# SWELL's swell-types.h #defines min/max as 2-arg macros, which collide
# with libstdc++'s 3-arg min/max overloads on Linux (and would on Windows
# too without NOMINMAX). The codebase already uses std::min/std::max
# everywhere, so opt out of SWELL's macros project-wide.
target_compile_definitions(reaper_uf8 PRIVATE WDL_NO_DEFINE_MINMAX)

# windows.h #defines min/max too, and SWELL's opt-out above does nothing about
# those. Unparenthesised std::min / std::max then fail to parse (MSVC C2589,
# "illegal token on right side of ::") — ~20 sites across main.cpp and
# SslCoreImpersonator.cpp, none of which the branch ever saw because CI only
# built main and the UF1 work lived on a branch until 2026-08-12. NOMINMAX at
# the project level beats parenthesising every call.
if(WIN32)
    target_compile_definitions(reaper_uf8 PRIVATE NOMINMAX)
endif()

# Windows gives the main thread 1 MB of stack and MSVC's prologue probes the
# whole frame before the first instruction, so an oversized local crashes in
# __chkstk with no breadcrumb and no usable stack trace (0xc00000fd). It has
# bitten twice: 699a0d0 (Config locals in bindings::load) and the Config
# temporary inside seedFactoryDefaults_, which reached 90% of the budget once
# the UF1 fields grew sizeof(Binding). macOS and Linux thread stacks are ~8 MB,
# so neither notices. Fail the build here instead of on a user's machine.
# 256 KB is well clear of the largest legitimate frame in the tree
# (drawFxLearnEditor_, ~149 KB) and well under the cliff. MSVC has no
# equivalent flag; frame size is a property of the code, so catching it on the
# other two compilers is enough. Both spellings are probed rather than assumed
# — GCC and Clang disagree about whether -Werror= accepts an option that takes
# an argument, and an unverified build flag is how the UF1 merge broke CI.
if(NOT MSVC)
    include(CheckCXXCompilerFlag)
    check_cxx_compiler_flag("-Wframe-larger-than=262144" HAVE_WFRAME_LARGER_THAN)
    if(HAVE_WFRAME_LARGER_THAN)
        target_compile_options(reaper_uf8 PRIVATE -Wframe-larger-than=262144)
        check_cxx_compiler_flag("-Werror=frame-larger-than" HAVE_WERROR_FRAME_BARE)
        if(HAVE_WERROR_FRAME_BARE)
            target_compile_options(reaper_uf8 PRIVATE -Werror=frame-larger-than)
        else()
            check_cxx_compiler_flag("-Werror=frame-larger-than=262144"
                                    HAVE_WERROR_FRAME_ARG)
            if(HAVE_WERROR_FRAME_ARG)
                target_compile_options(reaper_uf8 PRIVATE
                    -Werror=frame-larger-than=262144)
            endif()
        endif()
    endif()
endif()

target_link_libraries(reaper_uf8 PRIVATE reasixty_hidapi)

if(APPLE)
    target_link_libraries(reaper_uf8 PRIVATE
        "-framework CoreMIDI"
        "-framework CoreFoundation"
        "-framework Foundation"
        "-framework ApplicationServices"
        "-framework AppKit"
        # The stage-0 web test window (src/webui/WebSpike_mac.mm).
        "-framework WebKit")
endif()

if(WIN32)
    # WebView2's SDK with the static loader (no extra DLL) for the stage-0 web
    # test window (src/webui/WebSpike_win.cpp). Same package, version and checksum
    # as ORC's further down; declared here because the extension builds without ORC.
    include(FetchContent)
    FetchContent_Declare(orc_webview2
        URL "https://www.nuget.org/api/v2/package/Microsoft.Web.WebView2/1.0.4314.35"
        URL_HASH SHA256=90778deb1b77e36292828b4b5833c9255c27533f40e0ddd55891ae718944edc4
        DOWNLOAD_NAME webview2.zip
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(orc_webview2)
    target_include_directories(reaper_uf8 PRIVATE "${orc_webview2_SOURCE_DIR}/build/native/include")
    target_link_libraries(reaper_uf8 PRIVATE
        "${orc_webview2_SOURCE_DIR}/build/native/x64/WebView2LoaderStatic.lib"
        version shlwapi ole32)
    # ReaPack-friendly DLL discovery on Windows. With /DELAYLOAD the
    # actual LoadLibrary for libusb-1.0.dll / hidapi.dll happens lazily
    # on first call instead of at REAPER startup. REAPER_PLUGIN_ENTRY
    # extends the DLL search path to include our own DLL's directory
    # (= UserPlugins) before any libusb / hidapi function is touched,
    # so users can drop all three DLLs into UserPlugins without
    # touching the REAPER program-files directory.
    target_link_options(reaper_uf8 PRIVATE
        "/DELAYLOAD:libusb-1.0.dll"
        "/DELAYLOAD:hidapi.dll")
    # comdlg32 = Win32 GetSaveFileName (native Save-As; REAPER has no
    # BrowseForSaveFile on Windows — that is a SWELL-only symbol).
    # winhttp = the mapping exchange's HTTPS client (src/win_http.cpp). Ships
    # with Windows, so nothing extra to package.
    # setupapi = the WinUSB driver-status readout in Settings -> About. Reading
    # SPDRP_SERVICE / SPDRP_MFG needs no elevation and no PowerShell, which is
    # the whole point: the user can see what their devices are bound to without
    # a UAC prompt.
    target_link_libraries(reaper_uf8 PRIVATE
        delayimp.lib comdlg32.lib winhttp.lib setupapi.lib)
endif()

if(UNIX AND NOT APPLE)
    # dlopen for the mapping exchange's libcurl loader (src/linux_http.cpp).
    # Folded into libc from glibc 2.34, but older distributions still need -ldl
    # and CMAKE_DL_LIBS is empty where it isn't wanted.
    target_link_libraries(reaper_uf8 PRIVATE ${CMAKE_DL_LIBS})

    # Link the C++ runtime IN rather than depending on the build machine's.
    # A GCC 13 host records GLIBCXX_3.4.31 in the .so (std::string's
    # _M_replace_cold); the user's older libstdc++ has no such version and
    # REAPER's dlopen fails outright — v0.4.4 was unloadable on MX Linux 23 /
    # Debian 12, whose GCC 12 runtime tops out at GLIBCXX_3.4.30. Statically
    # linking removes the dependency instead of merely lowering it, so the
    # package no longer cares which GCC built it. (The glibc floor is handled
    # separately, by building on the baseline image — see
    # .github/workflows/build.yml and dist/check-linux-abi.py.)
    #
    # --exclude-libs,ALL localises the symbols pulled from the static
    # libstdc++.a / libgcc.a so this module cannot interpose on the C++
    # runtime of REAPER or of any other extension. Safe here because nothing
    # C++ crosses the plugin boundary: the REAPER SDK is a C API, and no
    # SWELL sources are compiled into this target.
    target_link_options(reaper_uf8 PRIVATE
        -static-libstdc++
        -static-libgcc
        -Wl,--exclude-libs,ALL)
endif()

add_dependencies(reaper_uf8 reasixty_commit_count_gen)
add_dependencies(reaper_uf8 reasixty_factory_bundle_gen)
add_dependencies(reaper_uf8 reasixty_input_level_jsfx_gen)
add_dependencies(reaper_uf8 reasixty_inserts_overlay_lua_gen)
add_dependencies(reaper_uf8 reasixty_assignment_hud_lua_gen)
add_dependencies(reaper_uf8 reasixty_focused_panel_lua_gen)
add_dependencies(reaper_uf8 reasixty_mode_banner_lua_gen)
add_dependencies(reaper_uf8 reasixty_companion_fonts_gen)
add_dependencies(reaper_uf8 reasixty_user_manual_gen)
add_dependencies(reaper_uf8 reasixty_webui_gen)
set_source_files_properties(src/webui/WebUi.cpp
    PROPERTIES OBJECT_DEPENDS "${REASIXTY_WEBUI_HEADERS}")
# Recompile the manual renderer whenever the embedded header changes so a
# fresh docs/user-manual.md propagates into the binary.
set_source_files_properties(src/ManualView.cpp
    PROPERTIES OBJECT_DEPENDS ${REASIXTY_USER_MANUAL_HEADER})
if(WIN32)
    add_dependencies(reaper_uf8 reasixty_winusb_inf_gen)
endif()
target_include_directories(reaper_uf8 PRIVATE
    ${CMAKE_CURRENT_BINARY_DIR}/generated
    src
    "${REAPER_SDK_DIR}/sdk"
    "${VENDOR_DIR}/reaimgui"
    "${WDL_DIR}"
)

target_link_libraries(reaper_uf8 PRIVATE reasixty_libusb)

# REAPER loads libraries matching "reaper_*.dylib" / "reaper_*.dll". The
# CMake target name stays `reaper_uf8` for historical / build-script
# stability; the output filename reflects the product brand "Rea-Sixty".
set_target_properties(reaper_uf8 PROPERTIES
    PREFIX ""
    OUTPUT_NAME "reaper_rea-sixty"
)

if(APPLE)
    set_target_properties(reaper_uf8 PROPERTIES SUFFIX ".dylib")
elseif(WIN32)
    set_target_properties(reaper_uf8 PROPERTIES SUFFIX ".dll")
endif()

# Windows Release builds write a PDB (symbol file) next to the DLL, so a
# crash dump from a customer's machine can be read by function and line
# (dna598's UC1 stack overflow, 2026-12-10). The DLL ships without it; the
# release runbook keeps the PDB of every tag. /DEBUG would switch the linker
# to /OPT:NOREF,NOICF, so both are set back explicitly: the shipped code stays
# what it was. /FS lets the parallel compiler processes share the PDB.
if(MSVC)
    target_compile_options(reaper_uf8 PRIVATE $<$<CONFIG:Release>:/Zi /FS>)
    # main.cpp passed the COFF limit of 65,279 sections on 2026-12-14
    # (C1128 "compile with /bigobj"); only MSVC has that limit.
    target_compile_options(reaper_uf8 PRIVATE /bigobj)
    target_link_options(reaper_uf8 PRIVATE $<$<CONFIG:Release>:/DEBUG /OPT:REF /OPT:ICF>)
endif()

# ----- macOS dylib bundling ---------------------------------------------------
# brew's libusb / hidapi land under its prefix with absolute install
# names. End users don't have brew, so we copy those dylibs next to
# ours and rewrite the install names to @loader_path so REAPER finds
# them in UserPlugins/. With this, the shipped dylib triple is
# self-contained. The brew prefix differs by CPU (Apple Silicon:
# /opt/homebrew, Intel: /usr/local), so ask brew at configure time
# rather than hard-coding either path.
if(APPLE)
    find_program(BREW_EXECUTABLE brew)
    if(NOT BREW_EXECUTABLE)
        message(FATAL_ERROR
            "Homebrew (brew) not found. Install from https://brew.sh, "
            "then: brew install libusb hidapi")
    endif()
    execute_process(COMMAND ${BREW_EXECUTABLE} --prefix libusb
        OUTPUT_VARIABLE LIBUSB_BREW_PREFIX
        OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE _libusb_brew_rc)
    execute_process(COMMAND ${BREW_EXECUTABLE} --prefix hidapi
        OUTPUT_VARIABLE HIDAPI_BREW_PREFIX
        OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE _hidapi_brew_rc)
    if(NOT _libusb_brew_rc EQUAL 0 OR NOT _hidapi_brew_rc EQUAL 0)
        message(FATAL_ERROR
            "Could not query brew for libusb/hidapi prefix. "
            "Run: brew install libusb hidapi")
    endif()

    foreach(LIB libusb-1.0.0 libhidapi.0)
        if(LIB STREQUAL "libusb-1.0.0")
            set(SRC_PATH "${LIBUSB_BREW_PREFIX}/lib/${LIB}.dylib")
        else()
            set(SRC_PATH "${HIDAPI_BREW_PREFIX}/lib/${LIB}.dylib")
        endif()
        set(OLD_NAME "${SRC_PATH}")
        # install_name_tool invalidates the Homebrew lib's code signature.
        # On macOS 15+ REAPER's dlopen path SIGKILLs on the first invalid
        # signature page (Frank 2026-05-19: REAPER crash report
        # CODESIGNING / "Invalid Page" during Plugins_Load). Ad-hoc
        # re-sign each bundled lib after the install_name_tool pass so
        # the on-disk signature matches the rewritten bytes.
        add_custom_command(TARGET reaper_uf8 POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${SRC_PATH}"
                "$<TARGET_FILE_DIR:reaper_uf8>/${LIB}.dylib"
            COMMAND install_name_tool -change
                "${OLD_NAME}"
                "@loader_path/${LIB}.dylib"
                "$<TARGET_FILE:reaper_uf8>"
            COMMAND install_name_tool -id
                "@loader_path/${LIB}.dylib"
                "$<TARGET_FILE_DIR:reaper_uf8>/${LIB}.dylib"
            COMMAND codesign --force --sign -
                "$<TARGET_FILE_DIR:reaper_uf8>/${LIB}.dylib"
            COMMENT "Bundling ${LIB}.dylib"
            VERBATIM
        )
    endforeach()

    # Our own dylib's signature is invalidated by the install_name_tool
    # -change above. Re-sign it last so the signature reflects the final
    # bytes (including the rewritten @loader_path entries).
    add_custom_command(TARGET reaper_uf8 POST_BUILD
        COMMAND codesign --force --sign - "$<TARGET_FILE:reaper_uf8>"
        COMMENT "Ad-hoc signing reaper_rea-sixty.dylib"
        VERBATIM
    )
endif()

# ----- Linux libusb / hidapi bundling ----------------------------------------
# The macOS mirror. Without this the .so hard-NEEDs libusb-1.0.so.0 and
# libhidapi-hidraw.so.0 from the SYSTEM linker path. libusb is almost always
# present; libhidapi-hidraw0 is almost never preinstalled (minimal Kubuntu /
# MX). When it's missing REAPER's dlopen fails and the plugin is silently
# dropped — installed via ReaPack yet absent from Control/OSC/Web with no
# actions (Frank forum support, 2026-08-04).
#
# Fix: copy the system libusb / hidapi next to our .so under their SONAME and
# give the .so an $ORIGIN RUNPATH so the loader resolves them from its own
# directory. ReaPack installs every file of a type="extension" package into
# UserPlugins (verified against reapack Source::targetPath — routing is by
# package type, not per-file extension), so the bundled copies land in the
# same dir as the .so (= $ORIGIN). Self-contained, no apt step for the user.
if(UNIX AND NOT APPLE)
    set_target_properties(reaper_uf8 PROPERTIES
        BUILD_WITH_INSTALL_RPATH TRUE
        INSTALL_RPATH "$ORIGIN")

    # readelf reads the DT_SONAME of the resolved dependency — the exact string
    # our .so records as its DT_NEEDED, so the bundled copy must carry that
    # name to be found. The dev symlink (libusb-1.0.so) and the realpath
    # (libusb-1.0.so.0.3.0) are both the wrong name; only the SONAME matches.
    find_program(READELF_EXECUTABLE NAMES readelf llvm-readelf)
    if(NOT READELF_EXECUTABLE)
        message(FATAL_ERROR
            "readelf not found — needed to read the SONAME of the bundled "
            "libusb / hidapi for the Linux self-contained package. "
            "Install binutils.")
    endif()

    # pkg_check_modules(IMPORTED_TARGET) populated *_LINK_LIBRARIES with
    # absolute paths; pick the entry for each library.
    function(_reasixty_resolve_lib LIST_VAR NEEDLE OUT_PATH)
        foreach(_cand IN LISTS ${LIST_VAR})
            if(_cand MATCHES "${NEEDLE}" AND EXISTS "${_cand}")
                set(${OUT_PATH} "${_cand}" PARENT_SCOPE)
                return()
            endif()
        endforeach()
        set(${OUT_PATH} "" PARENT_SCOPE)
    endfunction()

    function(_reasixty_soname LIB_PATH OUT_NAME)
        execute_process(
            COMMAND "${READELF_EXECUTABLE}" -d "${LIB_PATH}"
            OUTPUT_VARIABLE _readelf_out
            ERROR_QUIET)
        string(REGEX MATCH "Library soname: \\[([^]]+)\\]" _ignored "${_readelf_out}")
        set(${OUT_NAME} "${CMAKE_MATCH_1}" PARENT_SCOPE)
    endfunction()

    _reasixty_resolve_lib(LIBUSB_LINK_LIBRARIES "usb-1\\.0" _reasixty_libusb_path)
    _reasixty_resolve_lib(HIDAPI_LINK_LIBRARIES "hidapi" _reasixty_hidapi_path)
    if(NOT _reasixty_libusb_path OR NOT _reasixty_hidapi_path)
        message(FATAL_ERROR
            "Could not resolve absolute paths to bundle "
            "(libusb='${_reasixty_libusb_path}' hidapi='${_reasixty_hidapi_path}'). "
            "LIBUSB_LINK_LIBRARIES='${LIBUSB_LINK_LIBRARIES}' "
            "HIDAPI_LINK_LIBRARIES='${HIDAPI_LINK_LIBRARIES}'")
    endif()

    _reasixty_soname("${_reasixty_libusb_path}" _reasixty_libusb_soname)
    _reasixty_soname("${_reasixty_hidapi_path}" _reasixty_hidapi_soname)
    if(NOT _reasixty_libusb_soname OR NOT _reasixty_hidapi_soname)
        message(FATAL_ERROR
            "Could not read SONAME via ${READELF_EXECUTABLE} "
            "(libusb='${_reasixty_libusb_soname}' hidapi='${_reasixty_hidapi_soname}').")
    endif()

    # copy_if_different dereferences the symlink and writes the real ELF under
    # its SONAME next to the built .so.
    add_custom_command(TARGET reaper_uf8 POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${_reasixty_libusb_path}"
            "$<TARGET_FILE_DIR:reaper_uf8>/${_reasixty_libusb_soname}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${_reasixty_hidapi_path}"
            "$<TARGET_FILE_DIR:reaper_uf8>/${_reasixty_hidapi_soname}"
        COMMENT "Bundling ${_reasixty_libusb_soname} + ${_reasixty_hidapi_soname} (Linux)"
        VERBATIM
    )

    message(STATUS
        "Rea-Sixty Linux bundle: ${_reasixty_libusb_soname}, "
        "${_reasixty_hidapi_soname} (RUNPATH=\$ORIGIN)")
endif()

# ----- tests + CLI helpers (skipped on Windows for the initial port) ----------
# Tests use POSIX-ish patterns; tools link directly against libusb / hidapi.
# Gated off on Windows so a fresh checkout produces the DLL without forcing
# all the smoke-test wiring to be ported at the same time.
if(NOT WIN32)
    add_executable(test_protocol tests/test_protocol.cpp src/Protocol.cpp src/Palette.cpp)
    target_include_directories(test_protocol PRIVATE src)
    enable_testing()
    add_test(NAME protocol COMMAND test_protocol)

    # The two companion scripts that stay ReaImGui (focused-track panel, mode
    # banner), run for a few frames against a stand-in for REAPER and ReaImGui:
    # nothing left pushed after a frame, Archivo and the system font where
    # Archivo lacks a sign, factory and stored colours
    # (tests/companion_scripts_test.lua says what it holds them to). Needs a Lua
    # of 5.3 or newer on the build machine (REAPER's own is 5.4); left out
    # without one.
    find_program(LUA_EXECUTABLE NAMES lua lua5.4 lua5.3)
    set(REASIXTY_LUA_OK 1)
    if(LUA_EXECUTABLE)
        execute_process(
            COMMAND ${LUA_EXECUTABLE} -e "assert(math.type and string.unpack)"
            RESULT_VARIABLE REASIXTY_LUA_OK OUTPUT_QUIET ERROR_QUIET)
    endif()
    if(LUA_EXECUTABLE AND REASIXTY_LUA_OK EQUAL 0)
        add_test(NAME companion_scripts
            COMMAND ${LUA_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/companion_scripts_test.lua
                ${CMAKE_CURRENT_SOURCE_DIR}/scripts
                ${CMAKE_CURRENT_BINARY_DIR}/companion_scripts_test)
    else()
        message(STATUS "No Lua 5.3+ interpreter: ctest companion_scripts is left out")
    endif()

    # Press / Toggle on a key (Frank 2026-09-28): what fires on press and
    # release per kind of action, the modifiers, the editor's choice, the load
    # migration. Runs the real bindings engine.
    add_executable(test_press_mode tests/test_press_mode.cpp
        src/Bindings.cpp src/KeyMacro.cpp src/LogPath.cpp)
    target_include_directories(test_press_mode PRIVATE src "${WDL_DIR}")
    target_link_libraries(test_press_mode PRIVATE Threads::Threads)
    add_test(NAME press_mode COMMAND test_press_mode)

    # REAPER actions outside Main: the step's section through save and reload,
    # an unknown one falling back to Main, the press, toggle and press choice
    # asked in the step's own section. Runs the real bindings engine.
    add_executable(test_action_sections tests/test_action_sections.cpp
        src/Bindings.cpp src/KeyMacro.cpp src/LogPath.cpp)
    target_include_directories(test_action_sections PRIVATE src "${WDL_DIR}")
    target_link_libraries(test_action_sections PRIVATE Threads::Threads)
    add_test(NAME action_sections COMMAND test_action_sections)

    # ORC's transport keys: one decision for press and lamp, in ORC's colours.

    # The UF1 jog in Grid unit never falls between the grid (JogGrid.h, header only).
    add_executable(test_jog_grid tests/test_jog_grid.cpp)
    target_include_directories(test_jog_grid PRIVATE src)
    add_test(NAME jog_grid COMMAND test_jog_grid)

    # One or two UF8s as one surface: with one, every mapping is what it was
    # (Uf8Units.h, header only; docs/dual-uf8-plan.md stage 2).
    add_executable(test_uf8_units tests/test_uf8_units.cpp)
    target_include_directories(test_uf8_units PRIVATE src)
    add_test(NAME uf8_units COMMAND test_uf8_units)



    # UF8 bulk-IN packets to whole frames, shared by Rea-Sixty and ORC
    # (Uf8Frames.h, header only; docs/orc-uf8-plan.md stage 2).
    add_executable(test_uf8_frames tests/test_uf8_frames.cpp)
    target_include_directories(test_uf8_frames PRIVATE src)
    add_test(NAME uf8_frames COMMAND test_uf8_frames)

    # The UF8 fader as a controller: stops, the stream without bit 7, the
    # motor re-engage (Uf8Fader.h; docs/orc-uf8-plan.md stage 5).
    add_executable(test_uf8_fader tests/test_uf8_fader.cpp src/Protocol.cpp)
    target_include_directories(test_uf8_fader PRIVATE src)
    add_test(NAME uf8_fader COMMAND test_uf8_fader)

    # One UF8 strip as a controller surface, shared by the MIDI CC layer and
    # ORC's TotalMix side-car (Uf8Strips.h; docs/orc-uf8-plan.md stage 5).
    add_executable(test_uf8_strips tests/test_uf8_strips.cpp src/Protocol.cpp)
    target_include_directories(test_uf8_strips PRIVATE src)
    add_test(NAME uf8_strips COMMAND test_uf8_strips)

    # Project state follows the project tab (ProjectScoped.h, header only).
    add_executable(test_project_scoped tests/test_project_scoped.cpp)
    target_include_directories(test_project_scoped PRIVATE src)
    add_test(NAME project_scoped COMMAND test_project_scoped)

    # An SSL plug-in's track follows it when the track moves (SslTrackIdentity.h).
    add_executable(test_ssl_track_identity tests/test_ssl_track_identity.cpp)
    target_include_directories(test_ssl_track_identity PRIVATE src)
    add_test(NAME ssl_track_identity COMMAND test_ssl_track_identity)

    # A folder collapsed in the mixer takes its children off the surface
    # (McpFolderCollapse.h, header only).
    add_executable(test_mcp_folder_collapse tests/test_mcp_folder_collapse.cpp)
    target_include_directories(test_mcp_folder_collapse PRIVATE src)
    add_test(NAME mcp_folder_collapse COMMAND test_mcp_folder_collapse)

    # VCA spill: members, top leads, the chain of spilled leads (VcaSpill.h).
    add_executable(test_vca_spill tests/test_vca_spill.cpp)
    target_include_directories(test_vca_spill PRIVATE src)
    add_test(NAME vca_spill COMMAND test_vca_spill)

    # The "Selection Sets" dynamic bank: labels, lamps, gestures (SelsetBank.h).
    add_executable(test_selset_bank tests/test_selset_bank.cpp)
    target_include_directories(test_selset_bank PRIVATE src)
    add_test(NAME selset_bank COMMAND test_selset_bank)

    # Fixed item lanes: play set, stepping, A/B, razor per lane, comp map (LaneModel.h).
    add_executable(test_lane_model tests/test_lane_model.cpp)
    target_include_directories(test_lane_model PRIVATE src)
    add_test(NAME lane_model COMMAND test_lane_model)
    # MIDI CC layer: values, keys, messages out and back, CC lanes (MidiCcLayer.h).
    add_executable(test_midi_cc_layer tests/test_midi_cc_layer.cpp)
    target_include_directories(test_midi_cc_layer PRIVATE src)
    add_test(NAME midi_cc_layer COMMAND test_midi_cc_layer)
    # The MIDI CC layer in bindings.json: kind, CC set, presets, ccLayerActive.
    add_executable(test_midi_cc_bindings tests/test_midi_cc_bindings.cpp
        src/Bindings.cpp src/KeyMacro.cpp src/LogPath.cpp)
    target_include_directories(test_midi_cc_bindings PRIVATE src "${WDL_DIR}")
    target_link_libraries(test_midi_cc_bindings PRIVATE Threads::Threads)
    add_test(NAME midi_cc_bindings COMMAND test_midi_cc_bindings)
    # Dragging soft-key banks, sets and keys in Settings: the store side.
    add_executable(test_softkey_drop tests/test_softkey_drop.cpp
        src/Bindings.cpp src/KeyMacro.cpp src/LogPath.cpp)
    target_include_directories(test_softkey_drop PRIVATE src "${WDL_DIR}")
    target_link_libraries(test_softkey_drop PRIVATE Threads::Threads)
    add_test(NAME softkey_drop COMMAND test_softkey_drop)
    # Shift + Layer 2 / 3 = the Hue / DynaMount UF8 side-car (factory, v56 upgrade).
    add_executable(test_sidecar_keys tests/test_sidecar_keys.cpp
        src/Bindings.cpp src/KeyMacro.cpp src/LogPath.cpp)
    target_include_directories(test_sidecar_keys PRIVATE src "${WDL_DIR}")
    target_link_libraries(test_sidecar_keys PRIVATE Threads::Threads)
    add_test(NAME sidecar_keys COMMAND test_sidecar_keys)

    # Sleep: the clock Rea-Sixty and ORC share, the UF1's lights, the waking press
    # (SurfaceSleep.h).
    add_executable(test_surface_sleep tests/test_surface_sleep.cpp src/UF1Protocol.cpp src/Protocol.cpp)
    target_include_directories(test_surface_sleep PRIVATE src)
    add_test(NAME surface_sleep COMMAND test_surface_sleep)

    # The encoder-mode picker ring, UF1 and UF8 (EncoderRing.h, header only).
    add_executable(test_encoder_ring tests/test_encoder_ring.cpp)
    target_include_directories(test_encoder_ring PRIVATE src)
    add_test(NAME encoder_ring COMMAND test_encoder_ring)

    # The UF8 zoom pad and ENC PUSH per encoder mode: ids, seed, v51 upgrade.
    add_executable(test_uf8_enc_keys tests/test_uf8_enc_keys.cpp
        src/Bindings.cpp src/KeyMacro.cpp src/LogPath.cpp)
    target_include_directories(test_uf8_enc_keys PRIVATE src "${WDL_DIR}")
    target_link_libraries(test_uf8_enc_keys PRIVATE Threads::Threads)
    add_test(NAME uf8_enc_keys COMMAND test_uf8_enc_keys)

    # The UF1's own jog modes: turn arithmetic, ids, nav cross, v58 upgrade, slots.
    add_executable(test_uf1_jog_user tests/test_uf1_jog_user.cpp
        src/Bindings.cpp src/KeyMacro.cpp src/LogPath.cpp)
    target_include_directories(test_uf1_jog_user PRIVATE src "${WDL_DIR}")
    target_link_libraries(test_uf1_jog_user PRIVATE Threads::Threads)
    add_test(NAME uf1_jog_user COMMAND test_uf1_jog_user)

    # The device inventory: a surface ORC held at REAPER start stays in it.
    add_executable(test_devices_seen tests/test_devices_seen.cpp)
    target_include_directories(test_devices_seen PRIVATE src)
    add_test(NAME devices_seen COMMAND test_devices_seen)

    add_executable(test_linux_key_mods tests/test_linux_key_mods.cpp)
    target_include_directories(test_linux_key_mods PRIVATE src)
    add_test(NAME linux_key_mods COMMAND test_linux_key_mods)

    # The UC1's send queue: LED writes for one cell collapse to the newest.
    add_executable(test_uc1_send_queue tests/test_uc1_send_queue.cpp)
    target_include_directories(test_uc1_send_queue PRIVATE src)
    add_test(NAME uc1_send_queue COMMAND test_uc1_send_queue)

    add_executable(test_uc1_protocol tests/test_uc1_protocol.cpp src/UC1Protocol.cpp)
    target_include_directories(test_uc1_protocol PRIVATE src)
    add_test(NAME uc1_protocol COMMAND test_uc1_protocol)

    add_executable(test_dynamount tests/test_dynamount.cpp
        src/DynaMountClient.cpp src/DynaMountManager.cpp)
    target_include_directories(test_dynamount PRIVATE src)
    find_package(Threads REQUIRED)
    target_link_libraries(test_dynamount PRIVATE Threads::Threads)
    add_test(NAME dynamount COMMAND test_dynamount)

    # OBS Mode's WebSocket client on socket numbers above FD_SETSIZE. It used
    # select(), which faults the host past fd 1023 (REAPER crash reports
    # 26.11. and 30.11.2026). tools/check_no_select.py keeps select() out.
    add_executable(test_ws_high_fd tests/test_ws_high_fd.cpp
        src/WsClient.cpp src/Sha256.cpp)
    target_include_directories(test_ws_high_fd PRIVATE src)
    target_link_libraries(test_ws_high_fd PRIVATE Threads::Threads)
    add_test(NAME ws_high_fd COMMAND test_ws_high_fd)

    # Hue: colour maths, the CLIP v2 wire, and the manager's persistence.
    # HueManager is in here for ONE reason: serialize/deserialize. A newline in
    # that blob silently empties the whole configuration on the next REAPER start
    # (ExtState is an INI file), and no code path anywhere reports an error — so
    # the round trip needs a test, and that drags in the HTTP client behind it.
    # The UF1 EQ curve: the pure half of the graph painter. Pins the cap73
    # height scale, the two filter rails that were regressions once, and that a
    # band LIST of any length sums — which is the reason it was split out.



    # TotalMix on the UF8's strips (Uf8Rme; docs/orc-uf8-plan.md stage 5).
    add_executable(test_uf8_rme tests/test_uf8_rme.cpp src/Uf8Rme.cpp
        src/RmeInput.cpp src/RmeFace.cpp src/RmeOsc.cpp src/RmeState.cpp src/RmeManager.cpp
        src/RmeUf1.cpp src/RmeStrip.cpp src/RmeNames.cpp src/Uf1EqCurve.cpp src/Uf1Spread.cpp
        src/Uf1Text.cpp src/TrackName.cpp src/UF1Protocol.cpp src/Protocol.cpp
        src/LogPath.cpp)
    target_include_directories(test_uf8_rme PRIVATE src "${WDL_DIR}")
    target_link_libraries(test_uf8_rme PRIVATE Threads::Threads)
    add_test(NAME uf8_rme COMMAND test_uf8_rme)


    # Press-to-pick in Settings -> Bindings: which surface key a press selects,
    # selects and runs, or leaves alone. Header only.
    add_executable(test_bindings_pick tests/test_bindings_pick.cpp)
    target_include_directories(test_bindings_pick PRIVATE src)
    add_test(NAME bindings_pick COMMAND test_bindings_pick)

    # The first test of UF1 painting code. It can exist because Uf1Spread takes a
    # View and writes into a Sink instead of reading globals and driving the
    # device, so the frames can be read here rather than looked at on the glass.
    add_executable(test_orc_paint tests/test_orc_paint.cpp
        src/Uf1Text.cpp src/TrackName.cpp
        src/Uf1Spread.cpp src/UF1Protocol.cpp src/Uf1EqCurve.cpp)
    target_include_directories(test_orc_paint PRIVATE src)
    add_test(NAME orc_paint COMMAND test_orc_paint)

    add_executable(test_uf1_eq tests/test_uf1_eq.cpp src/Uf1EqCurve.cpp)
    target_include_directories(test_uf1_eq PRIVATE src "${WDL_DIR}")
    add_test(NAME uf1_eq COMMAND test_uf1_eq)

    add_executable(test_uf1_meter tests/test_uf1_meter.cpp src/Uf1Meter.cpp src/UF1Protocol.cpp)
    target_include_directories(test_uf1_meter PRIVATE src)
    add_test(NAME uf1_meter COMMAND test_uf1_meter)

    add_executable(test_hue tests/test_hue.cpp
        src/HueColor.cpp src/HueClient.cpp src/HueManager.cpp)
    target_include_directories(test_hue PRIVATE src "${WDL_DIR}")
    target_link_libraries(test_hue PRIVATE Threads::Threads)
    if(APPLE)
        target_sources(test_hue PRIVATE src/macos_http.mm)
        target_link_libraries(test_hue PRIVATE "-framework Foundation")
    else()
        target_sources(test_hue PRIVATE src/linux_http.cpp)
        target_link_libraries(test_hue PRIVATE ${CMAKE_DL_LIBS})
    endif()
    add_test(NAME hue COMMAND test_hue)

    # What a stand and a lamp show on a UF8 strip, Rea-Sixty and ORC alike
    # (Uf8ModeViews.h; docs/orc-uf8-plan.md stage 6).
    add_executable(test_uf8_mode_views tests/test_uf8_mode_views.cpp
        src/HueColor.cpp src/HueClient.cpp src/HueManager.cpp
        src/DynaMountClient.cpp src/DynaMountManager.cpp src/TrackName.cpp)
    target_include_directories(test_uf8_mode_views PRIVATE src "${WDL_DIR}")
    target_link_libraries(test_uf8_mode_views PRIVATE Threads::Threads)
    if(APPLE)
        target_sources(test_uf8_mode_views PRIVATE src/macos_http.mm)
        target_link_libraries(test_uf8_mode_views PRIVATE "-framework Foundation")
    else()
        target_sources(test_uf8_mode_views PRIVATE src/linux_http.cpp)
        target_link_libraries(test_uf8_mode_views PRIVATE ${CMAKE_DL_LIBS})
    endif()
    add_test(NAME uf8_mode_views COMMAND test_uf8_mode_views)

    # The mode settings' keys and REAPER's ExtState file, for the Import
    # (ModeSettings; docs/orc-uf8-plan.md section 6).
    add_executable(test_mode_settings tests/test_mode_settings.cpp src/ModeSettings.cpp
        src/HueColor.cpp src/HueClient.cpp src/HueManager.cpp
        src/DynaMountClient.cpp src/DynaMountManager.cpp
        src/ObsManager.cpp src/ObsProto.cpp src/WsClient.cpp src/Sha256.cpp)
    target_include_directories(test_mode_settings PRIVATE src "${WDL_DIR}")
    target_link_libraries(test_mode_settings PRIVATE Threads::Threads)
    if(APPLE)
        target_sources(test_mode_settings PRIVATE src/macos_http.mm)
        target_link_libraries(test_mode_settings PRIVATE "-framework Foundation")
    else()
        target_sources(test_mode_settings PRIVATE src/linux_http.cpp)
        target_link_libraries(test_mode_settings PRIVATE ${CMAKE_DL_LIBS})
    endif()
    add_test(NAME mode_settings COMMAND test_mode_settings)

    # Hue, DynaMount and OBS in step between ORC and Rea-Sixty at the handover
    # (ModeSync.h): the lines, who wins, the stamps. Header-only.
    add_executable(test_mode_sync tests/test_mode_sync.cpp)
    target_include_directories(test_mode_sync PRIVATE src)
    add_test(NAME mode_sync COMMAND test_mode_sync)

    # SHA-256 against the FIPS vectors, the login string against the shape the
    # obs-websocket document spells out, and the message parsers against real
    # frames. All of it pure: no socket is opened by this test.
    add_executable(test_obs tests/test_obs.cpp
        src/Sha256.cpp src/ObsProto.cpp)
    target_include_directories(test_obs PRIVATE src "${WDL_DIR}")
    add_test(NAME obs COMMAND test_obs)

    add_executable(test_ssl_meter tests/test_ssl_meter.cpp src/SslMeterProtocol.cpp)
    target_include_directories(test_ssl_meter PRIVATE src)
    add_test(NAME ssl_meter COMMAND test_ssl_meter)

    # Pulls PluginChunkPatch.cpp in whole (see the file header) — do NOT also
    # list it as a source or every symbol lands twice.
    add_executable(test_ssl_preset_chunk tests/test_ssl_preset_chunk.cpp)
    target_include_directories(test_ssl_preset_chunk PRIVATE
        src "${REAPER_SDK_DIR}/sdk" "${WDL_DIR}")
    add_test(NAME ssl_preset_chunk COMMAND test_ssl_preset_chunk)

    # Socket-reclaim regression for the 2026-08-17 host kill. Drives the real
    # impersonator over loopback, so it is POSIX-only (SO_LINGER/RST + /dev/fd)
    # and needs no REAPER API. Exits 77 = skipped when the ports are taken.
    if(NOT WIN32)
        add_executable(test_sslcore_fd_reclaim tests/test_sslcore_fd_reclaim.cpp
            src/SslCoreImpersonator.cpp src/SslMeterProtocol.cpp src/LogPath.cpp
            src/BuildId.cpp)
        # BuildId.cpp needs the generated commit_count.h, which lands in the
        # build tree, not in src/.
        target_include_directories(test_sslcore_fd_reclaim PRIVATE src
            ${CMAKE_CURRENT_BINARY_DIR}/generated)
        target_link_libraries(test_sslcore_fd_reclaim PRIVATE Threads::Threads)
        add_test(NAME sslcore_fd_reclaim COMMAND test_sslcore_fd_reclaim)
        set_tests_properties(sslcore_fd_reclaim PROPERTIES SKIP_RETURN_CODE 77)
    endif()

    # Includes UserPluginCatalog.cpp directly (see the file header) — do NOT
    # also list it as a source or every symbol lands twice.
    add_executable(test_user_catalog_uf1 tests/test_user_catalog_uf1.cpp
        src/PluginMap.cpp src/LogPath.cpp)
    target_include_directories(test_user_catalog_uf1 PRIVATE
        src "${REAPER_SDK_DIR}/sdk" "${WDL_DIR}")
    add_test(NAME user_catalog_uf1 COMMAND test_user_catalog_uf1)

    # Plug-in identity by key (2026-12-09). Includes UserPluginCatalog.cpp
    # directly, like test_user_catalog_uf1.
    add_executable(test_plugin_key tests/test_plugin_key.cpp
        src/PluginMap.cpp src/LogPath.cpp)
    target_include_directories(test_plugin_key PRIVATE
        src "${REAPER_SDK_DIR}/sdk" "${WDL_DIR}")
    # SWELL defines min/max as macros on Linux; libstdc++'s <random> breaks on them.
    target_compile_definitions(test_plugin_key PRIVATE WDL_NO_DEFINE_MINMAX)
    add_test(NAME plugin_key COMMAND test_plugin_key)

    # FX Learn Undo / Redo (2026-12-23). Includes UserPluginCatalog.cpp
    # directly, like test_plugin_key.
    add_executable(test_catalog_undo tests/test_catalog_undo.cpp
        src/PluginMap.cpp src/LogPath.cpp)
    target_include_directories(test_catalog_undo PRIVATE
        src "${REAPER_SDK_DIR}/sdk" "${WDL_DIR}")
    target_compile_definitions(test_catalog_undo PRIVATE WDL_NO_DEFINE_MINMAX)
    add_test(NAME catalog_undo COMMAND test_catalog_undo)

    add_executable(test_param_groups tests/test_param_groups.cpp)
    target_include_directories(test_param_groups PRIVATE src)
    add_test(NAME param_groups COMMAND test_param_groups)

    add_executable(test_autolearn_matrix tests/test_autolearn_matrix.cpp
        src/AutoLearnEngine.cpp src/PluginMap.cpp src/LogPath.cpp)
    target_include_directories(test_autolearn_matrix PRIVATE
        src "${REAPER_SDK_DIR}/sdk" "${WDL_DIR}")
    add_test(NAME autolearn_matrix COMMAND test_autolearn_matrix)

    add_executable(uf8_color_test tools/uf8_color_test.cpp src/Protocol.cpp)
    target_include_directories(uf8_color_test PRIVATE src)
    target_link_libraries(uf8_color_test PRIVATE reasixty_libusb)

    add_executable(uf8_palette_probe tools/uf8_palette_probe.cpp src/Protocol.cpp)
    target_include_directories(uf8_palette_probe PRIVATE src)
    target_link_libraries(uf8_palette_probe PRIVATE reasixty_libusb)

    add_executable(uf8_hid_probe tools/uf8_hid_probe.cpp)
    target_link_libraries(uf8_hid_probe PRIVATE reasixty_hidapi)

    # SSL 360° Core-impersonation handshake probe (POSIX dev tool).
    add_executable(ssl_core_probe tools/ssl_core_probe.cpp src/SslMeterProtocol.cpp)
    target_include_directories(ssl_core_probe PRIVATE src)

    # Talks to a live TotalMix over Global OSC and prints the state it answers
    # with. The half of the RME path a unit test cannot reach. Sends /sendall
    # and nothing else — it sets no value on the mixer.
    add_executable(rme_osc_probe tools/rme_osc_probe.cpp
        src/RmeOsc.cpp src/RmeState.cpp)
    target_include_directories(rme_osc_probe PRIVATE src)
    if(WIN32)
        target_link_libraries(rme_osc_probe PRIVATE ws2_32)
    endif()
endif()


# ----- tests that also run on Windows --------------------------------------------
# What ORC stands on (docs/orc-windows-plan.md, section 15). ⛔ Only ports the system
# hands out and a scratch folder (tests/TestScratch.h), nothing opens a device.
# ⇨ ORC_WINDOWS: its own workflow (.github/workflows/orc-windows.yml) builds these
# under Windows, so a red ORC does not hold up the extension's DLL.
option(ORC_WINDOWS "Build ORC and its tests under Windows" OFF)
# ⇨ ORC_DAW_BRIDGE: ORC with its DAW bridge (orc/DawBridge.h, kShipped). Off by
# default (Rea-Sixty's own builds never need it); every ORC 2.0 build turns it on:
# tools/orc-release.sh, the ORC Windows workflow, the Linux job (Build).
option(ORC_DAW_BRIDGE "ORC with the DAW bridge (ORC 2.0)" OFF)
if(ORC_DAW_BRIDGE)
    add_compile_definitions(ORC_DAW_BRIDGE=1)
endif()
# ⇨ ORC RUNS EXTENSIONS IN EVERY BUILD (Frank 17.12.2026: "Schalter weg"): no
# ORC_EXTENSIONS switch any more (orc/ExtHost.h).
if(NOT WIN32 OR ORC_WINDOWS)
find_package(Threads REQUIRED)
enable_testing()

# ORC's way of building under Windows, for ORC and for its tests.
function(orc_windows_settings t)
    if(NOT WIN32)
        return()
    endif()
    target_compile_definitions(${t} PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX WDL_NO_DEFINE_MINMAX
        _CRT_SECURE_NO_WARNINGS)
    target_compile_options(${t} PRIVATE /utf-8)
    target_link_libraries(${t} PRIVATE ws2_32)
    target_sources(${t} PRIVATE orc/win/orc.manifest)
    # ⛔ The Mac's 8 MB, for the main thread and every std::thread: sizeof(Config) is
    # ~937 KB and Windows' default is 1 MB (memory windows-stack-overflow-config).
    target_link_options(${t} PRIVATE /STACK:8388608)
    # No Visual C++ Redistributable on the customer's machine.
    set_target_properties(${t} PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded")
endfunction()

# The RME Global OSC codec and the TotalMix state cache. Bytes and values
# from the live dump of 2026-09-19; pins bundles (every TotalMix packet is
# one), the three-valued snapshot echo, and that a role pointing at a
# channel this remote cannot see is a STATE and not a bug.
add_executable(test_rme_osc tests/test_rme_osc.cpp
    src/RmeOsc.cpp src/RmeState.cpp src/RmeManager.cpp src/RmeUf1.cpp src/RmeStrip.cpp
    src/RmeInput.cpp src/RmeNames.cpp
    src/Uf1EqCurve.cpp
    src/LogPath.cpp)
target_include_directories(test_rme_osc PRIVATE src "${WDL_DIR}")
# RmeManager brings its worker thread, and on Windows its socket.
find_package(Threads REQUIRED)
target_link_libraries(test_rme_osc PRIVATE Threads::Threads)
if(WIN32)
    target_link_libraries(test_rme_osc PRIVATE ws2_32)
endif()
add_test(NAME rme_osc COMMAND test_rme_osc)
add_executable(test_orc_keys tests/test_orc_keys.cpp
    src/Bindings.cpp src/KeyMacro.cpp src/LogPath.cpp
    src/Uf1SoftKeys.cpp src/UF1Protocol.cpp src/Uf1Text.cpp src/TrackName.cpp)
target_include_directories(test_orc_keys PRIVATE src "${WDL_DIR}")
target_link_libraries(test_orc_keys PRIVATE Threads::Threads)
add_test(NAME orc_keys COMMAND test_orc_keys)
add_executable(test_orc_handover tests/test_orc_handover.cpp)
target_include_directories(test_orc_handover PRIVATE src)
add_test(NAME orc_handover COMMAND test_orc_handover)
# ORC MoreMe, the headphone mixer in the browser (docs/orc-phones-plan.md,
# stage 1): stoerme's protocol, the lock, the mute, the rounds, the PIN.
add_executable(test_orc_phones tests/test_orc_phones.cpp orc/Phones.cpp orc/Performers.cpp
    src/RmeState.cpp src/RmeOsc.cpp src/RmeManager.cpp src/RmeNames.cpp
    src/RmeUf1.cpp src/RmeStrip.cpp src/Uf1EqCurve.cpp
    src/Sha256.cpp src/LogPath.cpp)
target_include_directories(test_orc_phones PRIVATE src orc "${WDL_DIR}")
target_link_libraries(test_orc_phones PRIVATE Threads::Threads)
add_test(NAME orc_phones COMMAND test_orc_phones)
# Its WebSocket and HTTP codec (stage 2): RFC 6455's own example bytes.
add_executable(test_orc_websocket tests/test_orc_websocket.cpp orc/WebSocket.cpp
    src/Sha256.cpp "${WDL_DIR}/WDL/sha.cpp")
target_include_directories(test_orc_websocket PRIVATE src orc "${WDL_DIR}")
add_test(NAME orc_websocket COMMAND test_orc_websocket)
# What the UF1 does TO TotalMix. Pure: an event and a state in, a list of
# OSC addresses out, no socket and no surface. ⇨ The pair to test_orc_paint.
add_executable(test_rme_input tests/test_rme_input.cpp
    src/RmeInput.cpp src/RmeOsc.cpp src/RmeState.cpp src/RmeManager.cpp
    src/RmeUf1.cpp src/RmeStrip.cpp src/RmeNames.cpp src/Uf1EqCurve.cpp
    src/UF1Protocol.cpp
    src/LogPath.cpp)
target_include_directories(test_rme_input PRIVATE src "${WDL_DIR}")
target_link_libraries(test_rme_input PRIVATE Threads::Threads)
if(WIN32)
    target_link_libraries(test_rme_input PRIVATE ws2_32)
endif()
add_test(NAME rme_input COMMAND test_rme_input)
# The RME side-car's soft keys (RmeSoftKeys) and where its banks come from
# (Bindings.cpp, setSideCarSource): ORC's file, banks 10.. only, never
# written back. Links the real bindings engine, like ORC does.
add_executable(test_rme_softkeys tests/test_rme_softkeys.cpp
    src/RmeSoftKeys.cpp src/Uf1SoftKeys.cpp src/Uf1Spread.cpp src/Uf1Text.cpp
    src/TrackName.cpp src/Uf1EqCurve.cpp src/UF1Protocol.cpp
    src/RmeInput.cpp src/RmeOsc.cpp src/RmeState.cpp src/RmeManager.cpp
    src/RmeUf1.cpp src/RmeStrip.cpp src/RmeNames.cpp
    src/Bindings.cpp src/KeyMacro.cpp src/LogPath.cpp
    src/ObsManager.cpp src/ObsProto.cpp src/WsClient.cpp src/Sha256.cpp)
target_include_directories(test_rme_softkeys PRIVATE src "${WDL_DIR}")
target_link_libraries(test_rme_softkeys PRIVATE Threads::Threads)
if(WIN32)
    target_link_libraries(test_rme_softkeys PRIVATE ws2_32)
endif()
add_test(NAME rme_softkeys COMMAND test_rme_softkeys)
# What TotalMix looks like on the UF1: the side-car painter, shared by the
# extension and ORC. Pins the labels, the layer and the time field.
add_executable(test_rme_face tests/test_rme_face.cpp
    src/RmeFace.cpp src/RmeInput.cpp src/RmeOsc.cpp src/RmeState.cpp
    src/RmeManager.cpp src/RmeUf1.cpp src/RmeStrip.cpp src/RmeNames.cpp
    src/Uf1EqCurve.cpp src/UF1Protocol.cpp src/Uf1Spread.cpp src/Uf1Text.cpp
    src/TrackName.cpp
    src/LogPath.cpp)
target_include_directories(test_rme_face PRIVATE src "${WDL_DIR}")
target_link_libraries(test_rme_face PRIVATE Threads::Threads)
if(WIN32)
    target_link_libraries(test_rme_face PRIVATE ws2_32)
endif()
add_test(NAME rme_face COMMAND test_rme_face)
# The server end to end, a browser and a fake TotalMix on ports the system
# hands the test (stages 2 and 3). Where ORC runs.
if(APPLE OR WIN32)
    add_executable(test_orc_phones_server tests/test_orc_phones_server.cpp
        orc/PhonesServer.cpp orc/Phones.cpp orc/Performers.cpp orc/WebSocket.cpp orc/OrcConfig.cpp
        src/RmeState.cpp src/RmeOsc.cpp src/RmeManager.cpp src/RmeNames.cpp
        src/RmeUf1.cpp src/RmeStrip.cpp src/Uf1EqCurve.cpp
        src/Sha256.cpp src/LogPath.cpp "${WDL_DIR}/WDL/sha.cpp")
    target_include_directories(test_orc_phones_server PRIVATE src orc "${WDL_DIR}")
    target_link_libraries(test_orc_phones_server PRIVATE Threads::Threads)
    add_test(NAME orc_phones_server COMMAND test_orc_phones_server)
endif()

# The server behind Rea-Sixty's web windows (src/webui/LocalPageServer), end to
# end over loopback on a port the system hands the test.
add_executable(test_webui_server tests/test_webui_server.cpp
    src/webui/LocalPageServer.cpp orc/WebSocket.cpp
    src/Sha256.cpp "${WDL_DIR}/WDL/sha.cpp")
target_include_directories(test_webui_server PRIVATE src orc "${WDL_DIR}")
target_link_libraries(test_webui_server PRIVATE Threads::Threads)
add_test(NAME webui_server COMMAND test_webui_server)
# The web settings window's page without REAPER (tools/webui_demo.cpp): the real
# embedded page from the real server, to look at in a browser. Built on request.
add_executable(webui_demo EXCLUDE_FROM_ALL tools/webui_demo.cpp tools/webui_demo_stubs.cpp
    tools/webui_demo_stubs_layers.cpp
    tools/webui_demo_stubs_fxlearn.cpp
    tools/webui_demo_stubs_hud.cpp
    tools/webui_demo_stubs_softkeys.cpp
    src/webui/LocalPageServer.cpp ${REASIXTY_WEBUI_PANES}
    orc/WebSocket.cpp src/LogPath.cpp
    src/Sha256.cpp "${WDL_DIR}/WDL/sha.cpp")
target_include_directories(webui_demo PRIVATE src orc "${WDL_DIR}" "${REAPER_SDK_DIR}/sdk"
    ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_compile_definitions(webui_demo PRIVATE WDL_NO_DEFINE_MINMAX)
target_link_libraries(webui_demo PRIVATE Threads::Threads)
add_dependencies(webui_demo reasixty_webui_gen reasixty_commit_count_gen reasixty_user_manual_gen)
# The panes that are a list of controls, clicked through without REAPER: the real
# models against the same stand-ins (tests/test_webui_panes.cpp says what it holds
# them to).
add_executable(test_webui_panes tests/test_webui_panes.cpp tools/webui_demo_stubs.cpp
    tools/webui_demo_stubs_layers.cpp
    tools/webui_demo_stubs_fxlearn.cpp
    tools/webui_demo_stubs_hud.cpp
    tools/webui_demo_stubs_softkeys.cpp
    ${REASIXTY_WEBUI_PANES} src/LogPath.cpp)
target_include_directories(test_webui_panes PRIVATE src orc "${WDL_DIR}" "${REAPER_SDK_DIR}/sdk"
    ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_compile_definitions(test_webui_panes PRIVATE WDL_NO_DEFINE_MINMAX)
add_dependencies(test_webui_panes reasixty_commit_count_gen reasixty_user_manual_gen)
add_test(NAME webui_panes COMMAND test_webui_panes)

foreach(t test_orc_keys test_orc_handover test_orc_phones test_orc_websocket
          test_rme_osc test_rme_input test_rme_softkeys test_rme_face test_webui_server
          test_webui_panes)
    orc_windows_settings(${t})
endforeach()
if(WIN32)
    orc_windows_settings(test_orc_phones_server)
endif()
target_link_libraries(test_orc_handover PRIVATE Threads::Threads)
foreach(t test_rme_osc test_rme_input test_rme_softkeys test_rme_face)
    target_include_directories(${t} PRIVATE tests)
endforeach()
endif()

# ----- ORC ---------------------------------------------------------------------
# Open Remote Control: the UF1 as a monitor controller for RME TotalMix, with no
# DAW under it. Its own program, in this repo because it lives off the same
# REAPER-free model the extension does — the protocol, the device, the TotalMix
# state, the strip catalogue, the EQ curve. A second repository would mean
# copies of those, and copies that drift apart are the most expensive mistake
# this project has made: the V-Pot row ran on two caches and the EQ curve was
# re-derived as a Gaussian when it was split (both repaired 2026-09-19).
#
# ⛔ THE SOURCE LIST IS THE WALL. main.cpp is not in it and must never be. The
# extension asks REAPER questions on nearly every line; ORC cannot link a single
# one of them. If someone later reaches across, this target stops building, and
# that is deliberate: the boundary is checked by the linker rather than
# remembered by whoever is editing.
#
# macOS, Windows and, since 17.12.2026, Linux (Frank: "orc für Linux ist ein Muss",
# without RME there: orc/OrcConfig.h kRme; plan 19, L1). On 03.11.2026 Linux was
# out because RME has no TotalMix for it.
# The version stands here, not under APPLE; tools/orc-release.sh and
# tools/orc_manual.py read this line.
set(MACOSX_BUNDLE_SHORT_VERSION_STRING 2.0.0)
if(UNIX AND NOT APPLE)
    option(ORC_LINUX "ORC on Linux, without RME (plan 19, L1)" ON)
else()
    set(ORC_LINUX OFF)
endif()
if(APPLE OR WIN32 OR ORC_LINUX)
    if(WIN32)
        set(ORC_HTTP_SOURCE src/win_http.cpp)
    elseif(APPLE)
        set(ORC_HTTP_SOURCE src/macos_http.mm)
    else()
        set(ORC_HTTP_SOURCE src/linux_http.cpp)   # libcurl through dlopen, as Rea-Sixty's
    endif()
    # The shared half of ORC: the extension's own files, no REAPER in any of
    # them. ORC and tools/orc_manual_dump (the manual's data) both build from
    # this one list, so the manual describes exactly the code ORC runs.
    set(ORC_SHARED_SOURCES
        src/UF1Device.cpp
        src/UF1Protocol.cpp
        src/RmeManager.cpp
        src/RmeState.cpp
        src/RmeOsc.cpp
        src/RmeUf1.cpp
        src/RmeStrip.cpp
        src/RmeInput.cpp
        # The side-car painter and its cycle, the extension's own (25.09.2026).
        src/RmeFace.cpp
        src/RmeBuiltins.cpp
        src/RmeSoftKeys.cpp
        src/Uf1Pacer.cpp
        src/Uf1SoftKeys.cpp
        src/RmeNames.cpp
        src/Uf1EqCurve.cpp
        src/Uf1Meter.cpp          # the meter screens, Rea-Sixty's (plan 19, F5 (12))
        src/Uf1Spread.cpp
        src/Uf1Text.cpp
        src/TrackName.cpp
        # For paletteName(): the settings window offers the UF1's colours by
        # name. Palette.cpp asks REAPER nothing.
        src/Palette.cpp
        # The bindings engine itself, not a second one, whose only outward
        # questions are the callbacks in BindingsHost.h. KeyMacro is
        # the parser alone; KeyMacroSend, which needs a window to type at, stays
        # with the extension.
        src/Bindings.cpp
        src/KeyMacro.cpp
        src/LogPath.cpp
        # The UF8 (docs/orc-uf8-plan.md, stage 5): the device and its frames,
        # and TotalMix on its strips. Protocol.cpp and UF8Device.cpp ask
        # REAPER nothing; Uf8Frames / Uf8Fader / Uf8Strips are headers.
        src/Protocol.cpp
        src/UF8Device.cpp
        src/Uf8Rme.cpp
        # The UC1 (ORC DAW Bridge plan, block U, 04.12.2026): the device and its
        # frames, the extension's own; no REAPER in either.
        src/UC1Device.cpp
        src/UC1Protocol.cpp
        orc/Uc1DeviceHooks.cpp
        # Hue, DynaMount and OBS are extensions since ORC 2.0 (Frank 17.12.2026:
        # the C++ managers out of ORC; Rea-Sixty keeps them). What stays: the
        # HTTP and WebSocket clients and SHA-256, which the extensions' network uses.
        ${ORC_HTTP_SOURCE}
        src/WsClient.cpp
        src/Sha256.cpp)
    # ⇨ ORC's DAW BRIDGE (plan .local-docs/orc-daw-bridge-plan.md, stage 2): the
    # model, the protocol and the socket. ORC only, but the settings page, its
    # test and the manual's dump all need them, so they travel as one list.
    set(ORC_DAW_SOURCES orc/DawBridge.cpp orc/DawBuiltins.cpp orc/DawServer.cpp orc/DawMcu.cpp orc/DawHui.cpp orc/DawProfileStore.cpp)
endif()

# ----- Luau, for ORC's extensions ------------------------------------------------
# ⇨ THE SCRIPT LANGUAGE OF ORC'S EXTENSIONS (plan .local-docs/orc-extensions-plan.md,
# stage 0). Luau (MIT, Roblox), built to run code nobody vouched for: no JIT, so no
# allow-jit entitlement in the hardened runtime. Pinned to one release and one
# checksum, like WebView2 and libusb. Only the compiler and the VM, built here as
# one static library: Luau's own CMakeLists would add its CLI, its tests and the
# analysis and codegen libraries, none of which ORC runs (SOURCE_SUBDIR points at a
# folder without a CMakeLists, so FetchContent only downloads).
# ⛔ Same CRT and the same architectures as ORC, or the link fails.
if(APPLE OR WIN32 OR ORC_LINUX)
    include(FetchContent)
    set(ORC_LUAU_VERSION 0.749)
    # DOWNLOAD_EXTRACT_TIMESTAMP is CMake 3.24 and later; Ubuntu 22.04, the Linux
    # build's floor (glibc), has 3.22 (plan 19, L9).
    set(ORC_FETCH_TS "")
    if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.24)
        set(ORC_FETCH_TS DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    endif()
    FetchContent_Declare(orc_luau
        URL "https://github.com/luau-lang/luau/archive/refs/tags/${ORC_LUAU_VERSION}.tar.gz"
        URL_HASH SHA256=ba0305786382ea428a79cf6db3a89fef7ae56e129e188cd7d0d791949c21f031
        ${ORC_FETCH_TS}
        SOURCE_SUBDIR orc-download-only)
    FetchContent_MakeAvailable(orc_luau)
    file(GLOB ORC_LUAU_SOURCES
        "${orc_luau_SOURCE_DIR}/Common/src/*.cpp"
        "${orc_luau_SOURCE_DIR}/Ast/src/*.cpp"
        "${orc_luau_SOURCE_DIR}/Bytecode/src/*.cpp"
        "${orc_luau_SOURCE_DIR}/Compiler/src/*.cpp"
        "${orc_luau_SOURCE_DIR}/VM/src/*.cpp")
    add_library(orc_luau STATIC ${ORC_LUAU_SOURCES})
    target_include_directories(orc_luau PUBLIC
        "${orc_luau_SOURCE_DIR}/Common/include"
        "${orc_luau_SOURCE_DIR}/Ast/include"
        "${orc_luau_SOURCE_DIR}/Bytecode/include"
        "${orc_luau_SOURCE_DIR}/Compiler/include"
        "${orc_luau_SOURCE_DIR}/VM/include")
    if(APPLE)
        set_target_properties(orc_luau PROPERTIES OSX_ARCHITECTURES "arm64;x86_64")
        target_compile_options(orc_luau PRIVATE -mmacosx-version-min=13.0)
    elseif(ORC_LINUX)
        set_target_properties(orc_luau PROPERTIES POSITION_INDEPENDENT_CODE ON)
    else()
        target_compile_definitions(orc_luau PRIVATE _CRT_SECURE_NO_WARNINGS)
        target_compile_options(orc_luau PRIVATE /utf-8)
        set_target_properties(orc_luau PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded")
    endif()
    # ⇨ THE .orcext PACKAGE (orc/ExtPackage.h, plan section 16 M2): a zip, read with
    # the zlib WDL brings along (no new download). Only inflate, deflate and the
    # checksums. Linked through orc_luau: every target with ORC_EXT_SOURCES links that.
    enable_language(C)
    add_library(orc_zlib STATIC
        "${WDL_DIR}/WDL/zlib/adler32.c" "${WDL_DIR}/WDL/zlib/crc32.c" "${WDL_DIR}/WDL/zlib/deflate.c"
        "${WDL_DIR}/WDL/zlib/inffast.c" "${WDL_DIR}/WDL/zlib/inflate.c" "${WDL_DIR}/WDL/zlib/inftrees.c"
        "${WDL_DIR}/WDL/zlib/trees.c" "${WDL_DIR}/WDL/zlib/zutil.c")
    if(APPLE)
        set_target_properties(orc_zlib PROPERTIES OSX_ARCHITECTURES "arm64;x86_64")
        target_compile_options(orc_zlib PRIVATE -mmacosx-version-min=13.0 -w)
    elseif(ORC_LINUX)
        set_target_properties(orc_zlib PROPERTIES POSITION_INDEPENDENT_CODE ON)
        target_compile_options(orc_zlib PRIVATE -w)
    else()
        target_compile_definitions(orc_zlib PRIVATE _CRT_SECURE_NO_WARNINGS)
        set_target_properties(orc_zlib PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded")
    endif()
    target_link_libraries(orc_luau PUBLIC orc_zlib)
    # The host: manifest, JSON between Luau and text, one extension, the folder.
    set(ORC_EXT_SOURCES orc/ExtManifest.cpp orc/ExtJson.cpp orc/ExtRuntime.cpp orc/ExtFace.cpp orc/ExtHost.cpp orc/ExtPermit.cpp orc/ExtNet.cpp orc/ExtOsc.cpp orc/ExtPackage.cpp orc/ExtInstall.cpp orc/ExtCompanion.cpp orc/ExtIndex.cpp orc/ExtMarket.cpp orc/ExtProfile.cpp src/Sha256.cpp)
    # What ExtNet stands on (stage 3): the system's HTTPS client and the WebSocket.
    # ORC has both in ORC_SHARED_SOURCES; a target without those adds these.
    set(ORC_EXT_NET_DEPS src/WsClient.cpp ${ORC_HTTP_SOURCE})
    # What ties them to ORC (stage 2): the face on the UF8 and the builtins. These
    # need ORC's surfaces and the bindings, the host above does not.
    set(ORC_EXT_ORC_SOURCES orc/ExtUf8Face.cpp orc/ExtUf1Face.cpp orc/ExtUf1Overlay.cpp orc/ExtUc1Face.cpp orc/ExtUc1Overlay.cpp orc/ExtActions.cpp)
    # Rea-Sixty's C++ version of what moved (stage 4), for the format comparison in
    # test_ext_moved: the same text in the modes files from either side.
    set(ORC_EXT_MOVED_CPP src/ObsManager.cpp src/ObsProto.cpp src/DynaMountManager.cpp src/DynaMountClient.cpp src/HueManager.cpp src/HueClient.cpp src/HueColor.cpp)
endif()

# ⇨ THE EXTENSIONS ORC BRINGS ALONG (.local-docs/orc-extensions-plan.md section 15):
# orc/extensions/<id> into the package, where ExtHost::setBundled finds them (Mac
# Resources/extensions, Windows next to ORC.exe).
set(ORC_EXT_BUNDLE_MAC "")
set(ORC_EXT_BUNDLE_WIN "")
set(ORC_EXT_BUNDLE_LINUX "")
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/orc/extensions")
    set(ORC_EXT_BUNDLE_MAC COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/orc/extensions" "$<TARGET_BUNDLE_CONTENT_DIR:orc>/Resources/extensions")
    set(ORC_EXT_BUNDLE_WIN COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/orc/extensions" "$<TARGET_FILE_DIR:orc>/extensions")
    set(ORC_EXT_BUNDLE_LINUX COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/orc/extensions" "$<TARGET_FILE_DIR:orc>/resources/extensions")
    # The copy runs when ORC links: an edited script relinks it (configure again
    # for a new file).
    file(GLOB_RECURSE ORC_EXT_BUNDLE_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/orc/extensions/*")
endif()

if(APPLE)
    add_executable(orc
        orc/main.cpp
        # Stage 7: the tick that used to be main()'s body, and the Mac side.
        # ⛔ Surface has the device and the mixer and no AppKit; OrcApp and
        # OrcWebWindow have AppKit and neither of the other two.
        orc/Surface.cpp
        orc/Uf8Surface.cpp
        orc/Uf8Faces.cpp
        orc/Uc1Surface.cpp
        orc/OrcModes.cpp
        orc/OrcConfig.cpp
        orc/OrcMenu.cpp
        orc/DawUf1.cpp
        orc/DawUc1.cpp
        orc/OrcApp.mm
        # Media keys and the system volume (OrcMedia.h, docs/orc-media-keys-plan.md).
        orc/OrcMediaMac.mm
        orc/OrcLogo.cpp
        # ORC MoreMe, the headphone mixer in the browser (docs/orc-phones-plan.md):
        # the mixer's logic, the WebSocket codec, the server and its page.
        orc/Phones.cpp
        orc/Performers.cpp
        orc/WebSocket.cpp
        orc/PhonesServer.cpp
        # The settings as a page in ORC's window (docs/orc-settings-web-plan.md).
        orc/OrcSettingsModel.cpp
        orc/SettingsServer.cpp
        orc/OrcProfile.cpp
        orc/OrcWebWindow.mm
        "${WDL_DIR}/WDL/sha.cpp"
        "${CMAKE_BINARY_DIR}/ORC.icns"
        ${ORC_SHARED_SOURCES}
        ${ORC_DAW_SOURCES}
        # The bridge's MIDI ports (DawMidi.h): CoreMIDI on the Mac, and whether
        # the profile's DAW still runs.
        orc/DawMidiMac.cpp
        orc/DawAppsMac.mm
        # ORC's extensions (ExtHost.h), with Luau (orc_luau above).
        ${ORC_EXT_SOURCES} ${ORC_EXT_ORC_SOURCES})
    target_link_libraries(orc PRIVATE orc_luau)
    # ⇨ THE ICON, RENDERED FROM THE WORDMARK (orc/OrcLogo.cpp, Frank 29.09.2026:
    # "einfach ORC als Buchstaben"). orc_icon draws every size macOS wants,
    # iconutil packs them, and the bundle carries the result in Resources.
    # One drawing: the menu bar item draws the same letters at run time.
    # ⛔ Copied into the bundle by the POST_BUILD step below, right before the
    # signature, not through MACOSX_PACKAGE_LOCATION: CMake copied that after
    # the POST_BUILD signing, and the signature then missed the file (29.09.).
    set_source_files_properties("${CMAKE_BINARY_DIR}/ORC.icns" PROPERTIES
        GENERATED TRUE HEADER_FILE_ONLY TRUE)
    # ⛔ NO DEAR IMGUI (Frank, 25.09.2026). The first stage-7 build vendored it and
    # drew its own window; it looked like a tool rather than a Mac program, and
    # vendor/ is in .gitignore (WDL and the REAPER SDK arrive by FetchContent), so
    # those files would have lived on one machine and CI could never have built
    # this target. The status item and the window are AppKit, the settings a web
    # page in that window (docs/orc-settings-web-plan.md). No Swift: that would be
    # a second toolchain in a build that has none, and .mm files already compile.
    set_source_files_properties(
        orc/OrcApp.mm
        orc/OrcWebWindow.mm
        orc/OrcMediaMac.mm
        orc/DawAppsMac.mm
        PROPERTIES COMPILE_FLAGS "-fobjc-arc")
    # WDL only for its JSON parser, which RmeManager reads rme.json with. No
    # REAPER header comes in with it: WDL is a standalone utility library.
    target_include_directories(orc PRIVATE src vendor/WDL)
    target_compile_definitions(orc PRIVATE ORC_VERSION="${MACOSX_BUNDLE_SHORT_VERSION_STRING}")
    # ⛔ THE STACK GUARD, FOR ORC TOO. MSVC has no such flag, and ORC's code is the
    # same on both, so the Mac build catches what would crash under Windows.
    if(HAVE_WFRAME_LARGER_THAN)
        target_compile_options(orc PRIVATE -Wframe-larger-than=262144)
        if(HAVE_WERROR_FRAME_BARE)
            target_compile_options(orc PRIVATE -Werror=frame-larger-than)
        elseif(HAVE_WERROR_FRAME_ARG)
            target_compile_options(orc PRIVATE -Werror=frame-larger-than=262144)
        endif()
    endif()

    # ⇨ ONE APP FOR BOTH MACS, FROM MACOS 13 (release plan step 2, Frank
    # 29.09.2026). arm64 and x86_64 in one binary. 13 because the launch-at-
    # login switch needs SMAppService, which Apple ships from macOS 13.0
    # (SMAppService.h, API_AVAILABLE(macos(13.0))). Per target, not global: the
    # extension keeps its own per-architecture builds and ReaPack assets.
    set_target_properties(orc PROPERTIES OSX_ARCHITECTURES "arm64;x86_64")
    target_compile_options(orc PRIVATE -mmacosx-version-min=13.0)
    target_link_options(orc PRIVATE -mmacosx-version-min=13.0)

    # ⇨ ITS OWN LIBUSB, BUILT FOR BOTH ARCHITECTURES. Homebrew's libusb is the
    # machine's own architecture only, so a universal ORC cannot link it. The
    # official libusb release, pinned to one version and one checksum, built
    # with both -arch flags. That exact tarball is also the LGPL-2.1 source the
    # release has to offer (docs/third-party-notices-plan.md).
    # Checksum: matches GitHub's digest for the release asset, and the tarball's
    # GPG signature verifies against libusb's KEYS (Tormod Volden), 29.09.2026.
    include(ExternalProject)
    set(ORC_LIBUSB_VERSION 1.0.30)
    set(ORC_LIBUSB_SHA256 fea36f34f9156400209595e300840767ab1a385ede1dc7ee893015aea9c6dbaf)
    set(ORC_LIBUSB_PREFIX "${CMAKE_BINARY_DIR}/orc-libusb")
    set(ORC_LIBUSB_FLAGS "-arch arm64 -arch x86_64 -mmacosx-version-min=13.0 -O2")
    ExternalProject_Add(orc_libusb
        URL "https://github.com/libusb/libusb/releases/download/v${ORC_LIBUSB_VERSION}/libusb-${ORC_LIBUSB_VERSION}.tar.bz2"
        URL_HASH SHA256=${ORC_LIBUSB_SHA256}
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        PREFIX "${ORC_LIBUSB_PREFIX}"
        INSTALL_DIR "${ORC_LIBUSB_PREFIX}/install"
        CONFIGURE_COMMAND <SOURCE_DIR>/configure --prefix=<INSTALL_DIR>
            --disable-dependency-tracking --disable-static
            "CFLAGS=${ORC_LIBUSB_FLAGS}" "LDFLAGS=${ORC_LIBUSB_FLAGS}"
        BUILD_COMMAND make
        # The app finds it in its own Frameworks folder, so the name it carries
        # is @rpath/... from the start and ORC's link records exactly that.
        INSTALL_COMMAND make install
            COMMAND install_name_tool -id "@rpath/libusb-1.0.0.dylib"
                <INSTALL_DIR>/lib/libusb-1.0.0.dylib
        BUILD_BYPRODUCTS "${ORC_LIBUSB_PREFIX}/install/lib/libusb-1.0.0.dylib")
    set(ORC_LIBUSB_DYLIB "${ORC_LIBUSB_PREFIX}/install/lib/libusb-1.0.0.dylib")
    add_dependencies(orc orc_libusb)
    target_include_directories(orc PRIVATE "${ORC_LIBUSB_PREFIX}/install/include/libusb-1.0")
    target_link_libraries(orc PRIVATE "${ORC_LIBUSB_DYLIB}" Threads::Threads
        "-framework AppKit" "-framework ServiceManagement" "-framework CoreImage" "-framework WebKit"
        "-framework UniformTypeIdentifiers" "-framework CoreAudio" "-framework AudioToolbox"
        "-framework CoreMIDI")
    # ⇨ A BUNDLE, because a status item needs one. An unbundled binary can put
    # an item in the menu bar, but it has no Info.plist to carry LSUIElement, no
    # name for the system to show and nothing to sign or notarise later.
    set(MACOSX_BUNDLE_EXECUTABLE_NAME ORC)
    # The identifier stays (Frank 28.09.2026), and so does the name ORC
    # (29.09.). ⛔ Changing it later makes macOS treat ORC as a new app: the
    # login item, its permissions and ~/Library/Application Support/ORC, which
    # Rea-Sixty reads, would all come apart.
    set(MACOSX_BUNDLE_GUI_IDENTIFIER ch.stoersender.orc)
    # ORC starts at 1.0 (Frank 29.09.2026). The build number goes up with every
    # release, whatever the version string does.
    set(MACOSX_BUNDLE_BUNDLE_VERSION 20)
    # ⇨ .orcext OPENS IN ORC (plan section 16, M8): a double-click shows the
    # package on the Extensions page.
    set(ORC_DOCUMENT_TYPES "")
    if(TRUE)
        set(ORC_DOCUMENT_TYPES "<key>CFBundleDocumentTypes</key>
    <array><dict>
        <key>CFBundleTypeName</key>     <string>ORC Extension</string>
        <key>CFBundleTypeRole</key>     <string>Viewer</string>
        <key>LSHandlerRank</key>        <string>Owner</string>
        <key>LSItemContentTypes</key>   <array><string>ch.stoersender.orc.extension</string></array>
    </dict></array>
    <key>UTExportedTypeDeclarations</key>
    <array><dict>
        <key>UTTypeIdentifier</key>     <string>ch.stoersender.orc.extension</string>
        <key>UTTypeDescription</key>    <string>ORC Extension</string>
        <key>UTTypeConformsTo</key>     <array><string>public.data</string></array>
        <key>UTTypeTagSpecification</key>
        <dict><key>public.filename-extension</key><array><string>orcext</string></array></dict>
    </dict></array>")
    endif()
    configure_file(orc/Info.plist.in "${CMAKE_BINARY_DIR}/OrcInfo.plist" @ONLY)
    set_target_properties(orc PROPERTIES
        OUTPUT_NAME ORC
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_BINARY_DIR}/OrcInfo.plist"
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
        # The app's own Frameworks folder, where its libusb lives (below).
        BUILD_RPATH "@executable_path/../Frameworks")

    # ⇨ LIBUSB INSIDE THE APP (release plan step 1, 29.09.2026): a customer
    # has no Homebrew. The universal libusb built above goes where a Mac app
    # keeps its libraries, ORC.app/Contents/Frameworks, found through @rpath.
    # Signed ad hoc, the library first and then the app, innermost first; the
    # Developer ID signature comes with the release script (step 4).
    add_custom_command(TARGET orc POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory
            "$<TARGET_BUNDLE_CONTENT_DIR:orc>/Frameworks"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${ORC_LIBUSB_DYLIB}"
            "$<TARGET_BUNDLE_CONTENT_DIR:orc>/Frameworks/libusb-1.0.0.dylib"
        COMMAND ${CMAKE_COMMAND} -E make_directory
            "$<TARGET_BUNDLE_CONTENT_DIR:orc>/Resources"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_BINARY_DIR}/ORC.icns"
            "$<TARGET_BUNDLE_CONTENT_DIR:orc>/Resources/ORC.icns"
        # MoreMe's page and its mark, served from here (orc/PhonesServer.cpp).
        COMMAND ${CMAKE_COMMAND} -E make_directory
            "$<TARGET_BUNDLE_CONTENT_DIR:orc>/Resources/moreme"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/orc/moreme/moreme.html"
            "${CMAKE_CURRENT_SOURCE_DIR}/orc/moreme/desk.html"
            "${CMAKE_CURRENT_SOURCE_DIR}/orc/moreme/moreme-logo.svg"
            "$<TARGET_BUNDLE_CONTENT_DIR:orc>/Resources/moreme/"
        # The settings page and its font.
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/orc/settings"
            "$<TARGET_BUNDLE_CONTENT_DIR:orc>/Resources/settings"
        # The extensions ORC brings along (Hue, DynaMount, OBS), only with them.
        ${ORC_EXT_BUNDLE_MAC}
        COMMAND codesign --force --sign -
            "$<TARGET_BUNDLE_CONTENT_DIR:orc>/Frameworks/libusb-1.0.0.dylib"
        COMMAND codesign --force --sign - "$<TARGET_BUNDLE_DIR:orc>"
        COMMENT "Bundling libusb, the icon and MoreMe's page into ORC.app, then signing"
        VERBATIM)
    # ⛔ The step above runs only when ORC links. A change to the page alone
    # would otherwise stay out of the bundle: relink when either file changes.
    set_property(TARGET orc APPEND PROPERTY LINK_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/orc/moreme/moreme.html"
        "${CMAKE_CURRENT_SOURCE_DIR}/orc/moreme/desk.html"
        "${CMAKE_CURRENT_SOURCE_DIR}/orc/moreme/moreme-logo.svg"
        "${CMAKE_CURRENT_SOURCE_DIR}/orc/settings/settings.html"
        ${ORC_EXT_BUNDLE_FILES})

    add_executable(orc_icon tools/orc_icon.cpp orc/OrcLogo.cpp)
    target_include_directories(orc_icon PRIVATE orc)
    target_link_libraries(orc_icon PRIVATE "-framework CoreGraphics"
        "-framework ImageIO" "-framework CoreFoundation")
    add_custom_command(
        OUTPUT "${CMAKE_BINARY_DIR}/ORC.icns"
        COMMAND ${CMAKE_COMMAND} -E rm -rf "${CMAKE_BINARY_DIR}/ORC.iconset"
        COMMAND orc_icon "${CMAKE_BINARY_DIR}/ORC.iconset"
        COMMAND iconutil -c icns "${CMAKE_BINARY_DIR}/ORC.iconset"
            -o "${CMAKE_BINARY_DIR}/ORC.icns"
        DEPENDS orc_icon
        COMMENT "Rendering ORC.icns from the wordmark"
        VERBATIM)

    # ⇨ THE MANUAL'S DATA (docs/orc-manual-plan.md). Prints, as JSON, what the
    # code ORC runs knows about itself: the actions, the factory banks, the
    # STRIP pages with ranges and push defaults. tools/orc_manual.py builds the
    # manual from it. The host's architecture only; it never ships.
    # The settings end to end: the model against files in a scratch HOME, the
    # server over a real socket. Nothing starts a link or a worker (no OSC, no
    # USB): MoreMe only on ports the test was given, at a fake TotalMix.
    set(ORC_SETTINGS_TEST_SOURCES
        orc/OrcSettingsModel.cpp orc/SettingsServer.cpp orc/OrcModes.cpp orc/OrcConfig.cpp
        orc/OrcProfile.cpp orc/PhonesServer.cpp orc/Phones.cpp orc/Performers.cpp orc/WebSocket.cpp
        "${WDL_DIR}/WDL/sha.cpp" ${ORC_SHARED_SOURCES} ${ORC_DAW_SOURCES}
        orc/DawMidiNone.cpp    # the page asks the MIDI ports; a test has none
        ${ORC_EXT_SOURCES} orc/ExtActions.cpp)   # and the extensions' page asks the host
    add_executable(test_orc_settings tests/test_orc_settings.cpp ${ORC_SETTINGS_TEST_SOURCES})
    # A page to look at in a browser or offscreen: the same server on a scratch HOME.
    add_executable(orc_settings_demo tools/orc_settings_demo.cpp ${ORC_SETTINGS_TEST_SOURCES})
    foreach(t test_orc_settings orc_settings_demo)
        target_link_libraries(${t} PRIVATE orc_luau)
        add_dependencies(${t} orc_libusb)
        target_include_directories(${t} PRIVATE src orc vendor/WDL "${WDL_DIR}"
            "${ORC_LIBUSB_PREFIX}/install/include/libusb-1.0")
        target_compile_options(${t} PRIVATE -mmacosx-version-min=13.0)
        target_link_options(${t} PRIVATE -mmacosx-version-min=13.0)
        target_link_libraries(${t} PRIVATE "${ORC_LIBUSB_DYLIB}" Threads::Threads
            "-framework Foundation" "-framework CoreFoundation")
        set_target_properties(${t} PROPERTIES BUILD_RPATH "${ORC_LIBUSB_PREFIX}/install/lib")
    endforeach()
    target_compile_definitions(test_orc_settings PRIVATE
        ORC_SETTINGS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/orc/settings"
        ORC_EXAMPLE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/orc/examples/ch.stoersender.example")
    add_test(NAME orc_settings COMMAND test_orc_settings)

    # ORC's UF8 faces, each mode without a device (ORC DAW Bridge plan, stage 1).
    add_executable(test_uf8_faces tests/test_uf8_faces.cpp orc/Uf8Faces.cpp ${ORC_SHARED_SOURCES} ${ORC_DAW_SOURCES})
    add_dependencies(test_uf8_faces orc_libusb)
    target_include_directories(test_uf8_faces PRIVATE src orc vendor/WDL "${WDL_DIR}"
        "${ORC_LIBUSB_PREFIX}/install/include/libusb-1.0")
    target_compile_options(test_uf8_faces PRIVATE -mmacosx-version-min=13.0)
    target_link_options(test_uf8_faces PRIVATE -mmacosx-version-min=13.0)
    target_link_libraries(test_uf8_faces PRIVATE "${ORC_LIBUSB_DYLIB}" Threads::Threads
        "-framework Foundation" "-framework CoreFoundation")
    set_target_properties(test_uf8_faces PROPERTIES BUILD_RPATH "${ORC_LIBUSB_PREFIX}/install/lib")
    add_test(NAME uf8_faces COMMAND test_uf8_faces)

    # ORC's extensions, stage 1: manifest, Luau with its limits, the host. A
    # scratch folder only, no device, no network.
    add_executable(test_ext_host tests/test_ext_host.cpp ${ORC_EXT_SOURCES} ${ORC_EXT_NET_DEPS})
    target_include_directories(test_ext_host PRIVATE src orc vendor/WDL "${WDL_DIR}" tests)
    target_compile_options(test_ext_host PRIVATE -mmacosx-version-min=13.0)
    target_link_options(test_ext_host PRIVATE -mmacosx-version-min=13.0)
    target_link_libraries(test_ext_host PRIVATE orc_luau Threads::Threads "-framework Foundation")
    add_test(NAME ext_host COMMAND test_ext_host)
    # Stage 4: the extensions ORC brings along (OBS, DynaMount, Hue), installed from
    # the source's orc/extensions and run against servers on 127.0.0.1; and their
    # pure modules in Luau (tests/ext/*.luau, through ext_sim --test, below).
    add_executable(test_ext_moved tests/test_ext_moved.cpp ${ORC_EXT_SOURCES} ${ORC_EXT_NET_DEPS} ${ORC_EXT_MOVED_CPP})
    target_include_directories(test_ext_moved PRIVATE src orc vendor/WDL "${WDL_DIR}" tests)
    target_compile_options(test_ext_moved PRIVATE -mmacosx-version-min=13.0)
    target_link_options(test_ext_moved PRIVATE -mmacosx-version-min=13.0)
    target_compile_definitions(test_ext_moved PRIVATE ORC_BUNDLED_EXT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/orc/extensions")
    target_link_libraries(test_ext_moved PRIVATE orc_luau Threads::Threads "-framework Foundation")
    add_test(NAME ext_moved COMMAND test_ext_moved)
    # Stage 3: the network under orc.http/tcp/udp/ws, against servers on 127.0.0.1.
    add_executable(test_ext_net tests/test_ext_net.cpp orc/ExtNet.cpp orc/ExtOsc.cpp orc/ExtPermit.cpp src/Sha256.cpp ${ORC_EXT_NET_DEPS})
    target_include_directories(test_ext_net PRIVATE src orc vendor/WDL "${WDL_DIR}" tests)
    target_compile_options(test_ext_net PRIVATE -mmacosx-version-min=13.0)
    target_link_options(test_ext_net PRIVATE -mmacosx-version-min=13.0)
    target_link_libraries(test_ext_net PRIVATE Threads::Threads "-framework Foundation")
    add_test(NAME ext_net COMMAND test_ext_net)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME ext_net_https COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/ext_https.py"
            $<TARGET_FILE:test_ext_net> "${CMAKE_CURRENT_BINARY_DIR}/ext_https_scratch")
        set_tests_properties(ext_net_https PROPERTIES SKIP_RETURN_CODE 77)
    endif()
    add_executable(test_ext_permissions tests/test_ext_permissions.cpp orc/ExtPermit.cpp orc/ExtManifest.cpp src/Sha256.cpp)
    target_include_directories(test_ext_permissions PRIVATE src orc vendor/WDL "${WDL_DIR}" tests)
    target_compile_options(test_ext_permissions PRIVATE -mmacosx-version-min=13.0)
    target_link_options(test_ext_permissions PRIVATE -mmacosx-version-min=13.0)
    add_test(NAME ext_permissions COMMAND test_ext_permissions)
    # Stage 5 M2: the .orcext package (orc/ExtPackage.h), and orcext, the authors'
    # tool that packs and checks one (also what the index's check runs).
    set(ORC_EXT_PACKAGE_SOURCES orc/ExtPackage.cpp orc/ExtManifest.cpp orc/ExtPermit.cpp src/Sha256.cpp)
    add_executable(test_ext_package tests/test_ext_package.cpp ${ORC_EXT_PACKAGE_SOURCES})
    add_executable(orcext tools/orcext.cpp ${ORC_EXT_PACKAGE_SOURCES})
    foreach(t test_ext_package orcext)
        target_include_directories(${t} PRIVATE src orc vendor/WDL "${WDL_DIR}" tests)
        target_compile_options(${t} PRIVATE -mmacosx-version-min=13.0)
        target_link_options(${t} PRIVATE -mmacosx-version-min=13.0)
        target_link_libraries(${t} PRIVATE orc_zlib)
    endforeach()
    add_test(NAME ext_package COMMAND test_ext_package "${CMAKE_CURRENT_BINARY_DIR}/ext_package_scratch")
    # Stage 5 M4: install, update and remove, put aside and carried out at start.
    add_executable(test_ext_install tests/test_ext_install.cpp ${ORC_EXT_SOURCES} ${ORC_EXT_NET_DEPS})
    target_include_directories(test_ext_install PRIVATE src orc vendor/WDL "${WDL_DIR}" tests)
    target_compile_options(test_ext_install PRIVATE -mmacosx-version-min=13.0)
    target_link_options(test_ext_install PRIVATE -mmacosx-version-min=13.0)
    target_link_libraries(test_ext_install PRIVATE orc_luau Threads::Threads "-framework Foundation")
    add_test(NAME ext_install COMMAND test_ext_install "${CMAKE_CURRENT_BINARY_DIR}/ext_install_scratch")
    # Stage 5 M3: the sources' indexes and installing from them, against a GitHub on 127.0.0.1.
    add_executable(test_ext_market tests/test_ext_market.cpp ${ORC_EXT_SOURCES} ${ORC_EXT_NET_DEPS})
    target_include_directories(test_ext_market PRIVATE src orc vendor/WDL "${WDL_DIR}" tests)
    target_compile_options(test_ext_market PRIVATE -mmacosx-version-min=13.0)
    target_link_options(test_ext_market PRIVATE -mmacosx-version-min=13.0)
    target_link_libraries(test_ext_market PRIVATE orc_luau Threads::Threads "-framework Foundation")
    add_test(NAME ext_market COMMAND test_ext_market "${CMAKE_CURRENT_BINARY_DIR}/ext_market_scratch")

    # Stage 2: an extension on a UF8 in software. ext_sim is the authors' tool
    # (tools/ext_sim.cpp); its run of the example extension is a test, and
    # test_ext_face drives the face, the actions and the settings directly.
    set(ORC_EXT_SIM_SOURCES ${ORC_EXT_SOURCES} ${ORC_EXT_NET_DEPS} orc/ExtUf8Face.cpp orc/DawBridge.cpp src/TrackName.cpp src/Palette.cpp src/Protocol.cpp)
    add_executable(ext_sim tools/ext_sim.cpp ${ORC_EXT_SIM_SOURCES})
    add_executable(test_ext_face tests/test_ext_face.cpp ${ORC_EXT_SIM_SOURCES})
    foreach(t ext_sim test_ext_face)
        target_include_directories(${t} PRIVATE src orc vendor/WDL "${WDL_DIR}" tests)
        target_compile_options(${t} PRIVATE -mmacosx-version-min=13.0)
        target_link_options(${t} PRIVATE -mmacosx-version-min=13.0)
        target_link_libraries(${t} PRIVATE orc_luau Threads::Threads "-framework Foundation")
        target_compile_definitions(${t} PRIVATE ORC_VERSION="${MACOSX_BUNDLE_SHORT_VERSION_STRING}"
            ORC_EXAMPLE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/orc/examples/ch.stoersender.example")
    endforeach()
    # The authors' tools ship with every ORC release (plan 19, A3): one file for
    # both kinds of Mac, as ORC itself.
    set_target_properties(orcext ext_sim PROPERTIES OSX_ARCHITECTURES "arm64;x86_64")
    add_test(NAME ext_face COMMAND test_ext_face)
    add_test(NAME ext_example COMMAND ext_sim
        "${CMAKE_CURRENT_SOURCE_DIR}/orc/examples/ch.stoersender.example"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/ext_example.sim")
    # The DAW example (plan 19, F7): an overlay on ext_sim's DAW, orc.daw, ext lines.
    add_test(NAME ext_stickypot COMMAND ext_sim
        "${CMAKE_CURRENT_SOURCE_DIR}/orc/examples/ch.stoersender.stickypot"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/ext_stickypot.sim")
    add_test(NAME ext_overlays COMMAND ext_sim
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/ext_fixtures/ch.test.overlays"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/ext_overlays.sim")
    add_test(NAME ext_meter COMMAND ext_sim
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/ext_fixtures/ch.test.meter"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/ext_meter.sim")
    # The template authors and their agents start from (plan 19, A1).
    add_test(NAME ext_template COMMAND ext_sim
        "${CMAKE_CURRENT_SOURCE_DIR}/orc/extension-template"
        "${CMAKE_CURRENT_SOURCE_DIR}/orc/extension-template/tests/basic.sim")
    # The pure modules of the extensions ORC brings along, in Luau (stage 4).
    foreach(pair "obs_proto:ch.stoersender.obs" "dyna:ch.stoersender.dynamount" "hue:ch.stoersender.hue")
        string(REPLACE ":" ";" pv "${pair}")
        list(GET pv 0 tname)
        list(GET pv 1 tdir)
        add_test(NAME ext_luau_${tname} COMMAND ext_sim --test
            "${CMAKE_CURRENT_SOURCE_DIR}/orc/extensions/${tdir}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/ext/${tname}.luau")
    endforeach()
    # Stage 2b: an extension's UF1 face, into recorded frames. It paints with
    # TotalMix' own pieces (RmeFace), so it links what test_uf8_faces links.
    add_executable(test_ext_surfaces tests/test_ext_surfaces.cpp orc/ExtUf1Face.cpp orc/ExtUf1Overlay.cpp orc/ExtUc1Face.cpp orc/ExtUc1Overlay.cpp ${ORC_EXT_SOURCES} ${ORC_SHARED_SOURCES} ${ORC_DAW_SOURCES})
    add_dependencies(test_ext_surfaces orc_libusb)
    target_include_directories(test_ext_surfaces PRIVATE src orc vendor/WDL "${WDL_DIR}" tests
        "${ORC_LIBUSB_PREFIX}/install/include/libusb-1.0")
    target_compile_options(test_ext_surfaces PRIVATE -mmacosx-version-min=13.0)
    target_link_options(test_ext_surfaces PRIVATE -mmacosx-version-min=13.0)
    target_link_libraries(test_ext_surfaces PRIVATE orc_luau "${ORC_LIBUSB_DYLIB}" Threads::Threads
        "-framework Foundation" "-framework CoreFoundation")
    set_target_properties(test_ext_surfaces PROPERTIES BUILD_RPATH "${ORC_LIBUSB_PREFIX}/install/lib")
    add_test(NAME ext_surfaces COMMAND test_ext_surfaces)

    # The DAW bridge without a DAW or a device: slots, owners, the socket, the
    # face on a UF8 in software (ORC DAW Bridge plan, stage 2).
    add_executable(test_daw_bridge tests/test_daw_bridge.cpp orc/Uf8Faces.cpp orc/DawUf1.cpp orc/DawUc1.cpp ${ORC_SHARED_SOURCES} ${ORC_DAW_SOURCES})
    add_dependencies(test_daw_bridge orc_libusb)
    target_include_directories(test_daw_bridge PRIVATE src orc vendor/WDL "${WDL_DIR}"
        "${ORC_LIBUSB_PREFIX}/install/include/libusb-1.0")
    target_compile_options(test_daw_bridge PRIVATE -mmacosx-version-min=13.0)
    target_link_options(test_daw_bridge PRIVATE -mmacosx-version-min=13.0)
    target_link_libraries(test_daw_bridge PRIVATE "${ORC_LIBUSB_DYLIB}" Threads::Threads
        "-framework Foundation" "-framework CoreFoundation")
    set_target_properties(test_daw_bridge PROPERTIES BUILD_RPATH "${ORC_LIBUSB_PREFIX}/install/lib")
    add_test(NAME daw_bridge COMMAND test_daw_bridge)
    # MCU as the fork wrote it (src/McuLayer.h, m3lotunes, branch mcu-layer):
    # the parser, the shadow, the key tables. Header only.
    add_executable(test_mcu_layer tests/test_mcu_layer.cpp)
    target_include_directories(test_mcu_layer PRIVATE src)
    add_test(NAME mcu_layer COMMAND test_mcu_layer)
    # MIDI 1.0 bytes and UMP, as the Windows MIDI ports use them (orc/DawUmp.h).
    add_executable(test_daw_ump tests/test_daw_ump.cpp)
    target_include_directories(test_daw_ump PRIVATE orc)
    add_test(NAME daw_ump COMMAND test_daw_ump)
    # HUI as theageman and Cakewalk's SDK describe it (src/HuiLayer.h).
    add_executable(test_hui_layer tests/test_hui_layer.cpp)
    target_include_directories(test_hui_layer PRIVATE src)
    add_test(NAME hui_layer COMMAND test_hui_layer)
    # Measurement M2 (DAW Bridge plan): what a Mackie Control host sends to a
    # surface. A virtual CoreMIDI port that only listens, or answers the
    # handshake with --answer. Never sends a fader or a key.
    add_executable(mcu_port_probe tools/mcu_port_probe.cpp)
    target_include_directories(mcu_port_probe PRIVATE src)
    target_link_libraries(mcu_port_probe PRIVATE "-framework CoreMIDI" "-framework CoreFoundation")
    # A DAW that is not one, for a look at the bridge on the real ORC. Header only
    # on ORC's side (OrcSock.h, DawJson.h).
    add_executable(daw_sim tools/daw_sim.cpp)
    target_include_directories(daw_sim PRIVATE orc)
    target_compile_options(daw_sim PRIVATE -mmacosx-version-min=13.0)
    target_link_options(daw_sim PRIVATE -mmacosx-version-min=13.0)
    # Stage 6 (block L): checks a client against the protocol, on the bridge's own
    # server and model. Its test runs daw_sim against it (tests/daw_check.sh).
    add_executable(daw_check tools/daw_check.cpp ${ORC_SHARED_SOURCES} ${ORC_DAW_SOURCES})
    add_dependencies(daw_check orc_libusb)
    target_include_directories(daw_check PRIVATE src orc vendor/WDL "${WDL_DIR}"
        "${ORC_LIBUSB_PREFIX}/install/include/libusb-1.0")
    target_compile_options(daw_check PRIVATE -mmacosx-version-min=13.0)
    target_link_options(daw_check PRIVATE -mmacosx-version-min=13.0)
    target_link_libraries(daw_check PRIVATE "${ORC_LIBUSB_DYLIB}" Threads::Threads
        "-framework Foundation" "-framework CoreFoundation")
    set_target_properties(daw_check PROPERTIES BUILD_RPATH "${ORC_LIBUSB_PREFIX}/install/lib")
    add_test(NAME daw_check COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/tests/daw_check.sh"
        $<TARGET_FILE:daw_check> $<TARGET_FILE:daw_sim>)

    # The UC1 on TotalMix: the approved table against RmeStrip's catalogue.
    add_executable(test_uc1_rme tests/test_uc1_rme.cpp ${ORC_SHARED_SOURCES})
    add_dependencies(test_uc1_rme orc_libusb)
    target_include_directories(test_uc1_rme PRIVATE src orc vendor/WDL "${WDL_DIR}"
        "${ORC_LIBUSB_PREFIX}/install/include/libusb-1.0")
    target_compile_options(test_uc1_rme PRIVATE -mmacosx-version-min=13.0)
    target_link_options(test_uc1_rme PRIVATE -mmacosx-version-min=13.0)
    target_link_libraries(test_uc1_rme PRIVATE "${ORC_LIBUSB_DYLIB}" Threads::Threads
        "-framework Foundation" "-framework CoreFoundation")
    set_target_properties(test_uc1_rme PROPERTIES BUILD_RPATH "${ORC_LIBUSB_PREFIX}/install/lib")
    add_test(NAME uc1_rme COMMAND test_uc1_rme)

    add_executable(orc_manual_dump tools/orc_manual_dump.cpp ${ORC_SHARED_SOURCES} ${ORC_DAW_SOURCES})
    add_dependencies(orc_manual_dump orc_libusb)
    target_include_directories(orc_manual_dump PRIVATE src orc vendor/WDL
        "${ORC_LIBUSB_PREFIX}/install/include/libusb-1.0")
    target_compile_options(orc_manual_dump PRIVATE -mmacosx-version-min=13.0)
    target_link_options(orc_manual_dump PRIVATE -mmacosx-version-min=13.0)
    target_link_libraries(orc_manual_dump PRIVATE "${ORC_LIBUSB_DYLIB}" Threads::Threads
        "-framework Foundation")
    set_target_properties(orc_manual_dump PROPERTIES
        BUILD_RPATH "${ORC_LIBUSB_PREFIX}/install/lib")
endif()

# ORC under Windows (docs/orc-windows-plan.md). libusb as the extension has it, no
# hidapi: ORC has no UC1.
if(WIN32 AND ORC_WINDOWS)
    set(ORC_WIN_LIBUSB_DLL "${LIBUSB_ROOT}/${LIBUSB_MSVC}/MS64/dll/libusb-1.0.dll")
    function(orc_windows_program t)
        orc_windows_settings(${t})
        target_include_directories(${t} PRIVATE src orc vendor/WDL "${WDL_DIR}")
        target_link_libraries(${t} PRIVATE reasixty_libusb Threads::Threads
            winhttp setupapi iphlpapi bcrypt winmm)
        add_custom_command(TARGET ${t} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${ORC_WIN_LIBUSB_DLL}"
                "$<TARGET_FILE_DIR:${t}>/libusb-1.0.dll")
    endfunction()

    set(ORC_SETTINGS_TEST_SOURCES
        orc/OrcSettingsModel.cpp orc/SettingsServer.cpp orc/OrcModes.cpp orc/OrcConfig.cpp
        orc/OrcProfile.cpp orc/PhonesServer.cpp orc/Phones.cpp orc/Performers.cpp orc/WebSocket.cpp src/WinUsbDriver.cpp
        "${WDL_DIR}/WDL/sha.cpp" ${ORC_SHARED_SOURCES} ${ORC_DAW_SOURCES}
        orc/DawMidiNone.cpp    # the page asks the MIDI ports; a test has none
        ${ORC_EXT_SOURCES} orc/ExtActions.cpp)   # and the extensions' page asks the host
    add_executable(test_orc_settings tests/test_orc_settings.cpp ${ORC_SETTINGS_TEST_SOURCES})
    orc_windows_program(test_orc_settings)
    target_link_libraries(test_orc_settings PRIVATE orc_luau)
    add_dependencies(test_orc_settings reasixty_winusb_inf_gen)
    target_include_directories(test_orc_settings PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
    target_compile_definitions(test_orc_settings PRIVATE
        ORC_SETTINGS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/orc/settings"
        ORC_EXAMPLE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/orc/examples/ch.stoersender.example")
    add_test(NAME orc_settings COMMAND test_orc_settings)

    add_executable(test_uf8_faces tests/test_uf8_faces.cpp orc/Uf8Faces.cpp ${ORC_SHARED_SOURCES} ${ORC_DAW_SOURCES})
    orc_windows_program(test_uf8_faces)
    add_test(NAME uf8_faces COMMAND test_uf8_faces)
    add_executable(test_ext_host tests/test_ext_host.cpp ${ORC_EXT_SOURCES} ${ORC_EXT_NET_DEPS})
    orc_windows_settings(test_ext_host)
    target_include_directories(test_ext_host PRIVATE src orc vendor/WDL "${WDL_DIR}" tests)
    target_link_libraries(test_ext_host PRIVATE orc_luau Threads::Threads winhttp)
    add_test(NAME ext_host COMMAND test_ext_host)
    add_executable(test_ext_moved tests/test_ext_moved.cpp ${ORC_EXT_SOURCES} ${ORC_EXT_NET_DEPS} ${ORC_EXT_MOVED_CPP})
    orc_windows_settings(test_ext_moved)
    target_include_directories(test_ext_moved PRIVATE src orc vendor/WDL "${WDL_DIR}" tests)
    target_compile_definitions(test_ext_moved PRIVATE ORC_BUNDLED_EXT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/orc/extensions")
    target_link_libraries(test_ext_moved PRIVATE orc_luau Threads::Threads winhttp ws2_32)
    add_test(NAME ext_moved COMMAND test_ext_moved)
    add_executable(test_ext_permissions tests/test_ext_permissions.cpp orc/ExtPermit.cpp orc/ExtManifest.cpp src/Sha256.cpp)
    orc_windows_settings(test_ext_permissions)
    target_include_directories(test_ext_permissions PRIVATE src orc vendor/WDL "${WDL_DIR}" tests)
    add_test(NAME ext_permissions COMMAND test_ext_permissions)
    set(ORC_EXT_PACKAGE_SOURCES orc/ExtPackage.cpp orc/ExtManifest.cpp orc/ExtPermit.cpp src/Sha256.cpp)
    add_executable(test_ext_package tests/test_ext_package.cpp ${ORC_EXT_PACKAGE_SOURCES})
    add_executable(orcext tools/orcext.cpp ${ORC_EXT_PACKAGE_SOURCES})
    foreach(t test_ext_package orcext)
        orc_windows_settings(${t})
        target_include_directories(${t} PRIVATE src orc vendor/WDL "${WDL_DIR}" tests)
        target_link_libraries(${t} PRIVATE orc_zlib)
    endforeach()
    add_test(NAME ext_package COMMAND test_ext_package "${CMAKE_CURRENT_BINARY_DIR}/ext_package_scratch")
    add_executable(test_ext_install tests/test_ext_install.cpp ${ORC_EXT_SOURCES} ${ORC_EXT_NET_DEPS})
    orc_windows_settings(test_ext_install)
    target_include_directories(test_ext_install PRIVATE src orc vendor/WDL "${WDL_DIR}" tests)
    target_link_libraries(test_ext_install PRIVATE orc_luau Threads::Threads winhttp)
    add_test(NAME ext_install COMMAND test_ext_install "${CMAKE_CURRENT_BINARY_DIR}/ext_install_scratch")
    add_executable(test_ext_market tests/test_ext_market.cpp ${ORC_EXT_SOURCES} ${ORC_EXT_NET_DEPS})
    orc_windows_settings(test_ext_market)
    target_include_directories(test_ext_market PRIVATE src orc vendor/WDL "${WDL_DIR}" tests)
    target_link_libraries(test_ext_market PRIVATE orc_luau Threads::Threads winhttp ws2_32)
    add_test(NAME ext_market COMMAND test_ext_market "${CMAKE_CURRENT_BINARY_DIR}/ext_market_scratch")
    add_executable(test_ext_net tests/test_ext_net.cpp orc/ExtNet.cpp orc/ExtOsc.cpp orc/ExtPermit.cpp src/Sha256.cpp ${ORC_EXT_NET_DEPS})
    orc_windows_settings(test_ext_net)
    target_include_directories(test_ext_net PRIVATE src orc vendor/WDL "${WDL_DIR}" tests)
    target_link_libraries(test_ext_net PRIVATE Threads::Threads winhttp)
    add_test(NAME ext_net COMMAND test_ext_net)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME ext_net_https COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/ext_https.py"
            $<TARGET_FILE:test_ext_net> "${CMAKE_CURRENT_BINARY_DIR}/ext_https_scratch")
        set_tests_properties(ext_net_https PROPERTIES SKIP_RETURN_CODE 77)
    endif()
    set(ORC_EXT_SIM_SOURCES ${ORC_EXT_SOURCES} ${ORC_EXT_NET_DEPS} orc/ExtUf8Face.cpp orc/DawBridge.cpp src/TrackName.cpp src/Palette.cpp src/Protocol.cpp)
    add_executable(ext_sim tools/ext_sim.cpp ${ORC_EXT_SIM_SOURCES})
    add_executable(test_ext_face tests/test_ext_face.cpp ${ORC_EXT_SIM_SOURCES})
    foreach(t ext_sim test_ext_face)
        orc_windows_settings(${t})
        target_include_directories(${t} PRIVATE src orc vendor/WDL "${WDL_DIR}" tests)
        target_link_libraries(${t} PRIVATE orc_luau Threads::Threads winhttp)
        target_compile_definitions(${t} PRIVATE ORC_VERSION="${MACOSX_BUNDLE_SHORT_VERSION_STRING}"
            ORC_EXAMPLE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/orc/examples/ch.stoersender.example")
    endforeach()
    add_test(NAME ext_face COMMAND test_ext_face)
    add_test(NAME ext_example COMMAND ext_sim
        "${CMAKE_CURRENT_SOURCE_DIR}/orc/examples/ch.stoersender.example"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/ext_example.sim")
    # The DAW example (plan 19, F7): an overlay on ext_sim's DAW, orc.daw, ext lines.
    add_test(NAME ext_stickypot COMMAND ext_sim
        "${CMAKE_CURRENT_SOURCE_DIR}/orc/examples/ch.stoersender.stickypot"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/ext_stickypot.sim")
    add_test(NAME ext_overlays COMMAND ext_sim
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/ext_fixtures/ch.test.overlays"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/ext_overlays.sim")
    add_test(NAME ext_meter COMMAND ext_sim
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/ext_fixtures/ch.test.meter"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/ext_meter.sim")
    # The template authors and their agents start from (plan 19, A1).
    add_test(NAME ext_template COMMAND ext_sim
        "${CMAKE_CURRENT_SOURCE_DIR}/orc/extension-template"
        "${CMAKE_CURRENT_SOURCE_DIR}/orc/extension-template/tests/basic.sim")
    # The pure modules of the extensions ORC brings along, in Luau (stage 4).
    foreach(pair "obs_proto:ch.stoersender.obs" "dyna:ch.stoersender.dynamount" "hue:ch.stoersender.hue")
        string(REPLACE ":" ";" pv "${pair}")
        list(GET pv 0 tname)
        list(GET pv 1 tdir)
        add_test(NAME ext_luau_${tname} COMMAND ext_sim --test
            "${CMAKE_CURRENT_SOURCE_DIR}/orc/extensions/${tdir}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/ext/${tname}.luau")
    endforeach()
    add_executable(test_ext_surfaces tests/test_ext_surfaces.cpp orc/ExtUf1Face.cpp orc/ExtUf1Overlay.cpp orc/ExtUc1Face.cpp orc/ExtUc1Overlay.cpp ${ORC_EXT_SOURCES} ${ORC_SHARED_SOURCES} ${ORC_DAW_SOURCES})
    orc_windows_program(test_ext_surfaces)
    target_include_directories(test_ext_surfaces PRIVATE tests)
    target_link_libraries(test_ext_surfaces PRIVATE orc_luau)
    add_test(NAME ext_surfaces COMMAND test_ext_surfaces)

    add_executable(test_daw_bridge tests/test_daw_bridge.cpp orc/Uf8Faces.cpp orc/DawUf1.cpp orc/DawUc1.cpp ${ORC_SHARED_SOURCES} ${ORC_DAW_SOURCES})
    orc_windows_program(test_daw_bridge)
    add_test(NAME daw_bridge COMMAND test_daw_bridge)
    add_executable(daw_sim tools/daw_sim.cpp)
    target_include_directories(daw_sim PRIVATE orc)
    target_link_libraries(daw_sim PRIVATE ws2_32)
    add_executable(daw_check tools/daw_check.cpp ${ORC_SHARED_SOURCES} ${ORC_DAW_SOURCES})
    orc_windows_program(daw_check)
    add_executable(test_mcu_layer tests/test_mcu_layer.cpp)
    target_include_directories(test_mcu_layer PRIVATE src)
    add_test(NAME mcu_layer COMMAND test_mcu_layer)
    add_executable(test_daw_ump tests/test_daw_ump.cpp)
    target_include_directories(test_daw_ump PRIVATE orc)
    add_test(NAME daw_ump COMMAND test_daw_ump)
    # HUI as theageman and Cakewalk's SDK describe it (src/HuiLayer.h).
    add_executable(test_hui_layer tests/test_hui_layer.cpp)
    target_include_directories(test_hui_layer PRIVATE src)
    add_test(NAME hui_layer COMMAND test_hui_layer)
    add_executable(test_uc1_rme tests/test_uc1_rme.cpp ${ORC_SHARED_SOURCES})
    orc_windows_program(test_uc1_rme)
    add_test(NAME uc1_rme COMMAND test_uc1_rme)

    # WebView2's SDK with the static loader (no extra DLL), the QR code for the menu.
    # Pinned to one version and one checksum each. BSD-style and MIT, in the notices.
    include(FetchContent)
    set(ORC_WEBVIEW2_VERSION 1.0.4314.35)
    FetchContent_Declare(orc_webview2
        URL "https://www.nuget.org/api/v2/package/Microsoft.Web.WebView2/${ORC_WEBVIEW2_VERSION}"
        URL_HASH SHA256=90778deb1b77e36292828b4b5833c9255c27533f40e0ddd55891ae718944edc4
        DOWNLOAD_NAME webview2.zip
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(orc_webview2)
    # ⇨ Windows MIDI Services for the DAW bridge's ports (DAW Bridge plan, block H):
    # Microsoft's API, locked since In-box Preview 15 and not yet part of Windows,
    # so ORC brings the DLL and its .pri (MIT, go-live terms in the plan). C++/WinRT
    # makes the headers from its .winmd and the Windows SDK.
    set(ORC_MIDI2_VERSION 0.99.107-preview.15)
    FetchContent_Declare(orc_midi2
        URL "https://github.com/microsoft/MIDI/releases/download/inbox-preview-15/Windows.Devices.Midi2.${ORC_MIDI2_VERSION}.nupkg"
        URL_HASH SHA256=267a321f3d07ab4c6702684c674cf001f4198a91cc73d5d061dd03f160ff5c3f
        DOWNLOAD_NAME midi2.zip
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    set(ORC_CPPWINRT_VERSION 3.0.260520.1)
    FetchContent_Declare(orc_cppwinrt
        URL "https://www.nuget.org/api/v2/package/Microsoft.Windows.CppWinRT/${ORC_CPPWINRT_VERSION}"
        URL_HASH SHA512=97521af8ac53a7969f02273a5fa6611680f9e247b9e90fc479c5a9528b0ed7d8ee0a775202f84bc25d107367d128b939920db973ac15ddde61c253a8509b6fca
        DOWNLOAD_NAME cppwinrt.zip
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(orc_midi2 orc_cppwinrt)
    set(ORC_WINRT_DIR "${CMAKE_BINARY_DIR}/orc-winrt")
    set(ORC_MIDI2_NATIVE "${orc_midi2_SOURCE_DIR}/runtimes/win-x64/native")
    if(NOT EXISTS "${ORC_WINRT_DIR}/winrt/Windows.Devices.Midi2.h")
        if(CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION)
            set(ORC_WINRT_SDK "${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}")
        else()
            set(ORC_WINRT_SDK sdk)
        endif()
        execute_process(
            COMMAND "${orc_cppwinrt_SOURCE_DIR}/bin/cppwinrt.exe"
                -input "${ORC_WINRT_SDK}"
                -input "${orc_midi2_SOURCE_DIR}/ref/native/Windows.Devices.Midi2.winmd"
                -output "${ORC_WINRT_DIR}"
            RESULT_VARIABLE ORC_WINRT_RESULT)
        if(NOT ORC_WINRT_RESULT EQUAL 0)
            message(FATAL_ERROR "cppwinrt failed (${ORC_WINRT_RESULT}) for SDK ${ORC_WINRT_SDK}")
        endif()
    endif()
    set(ORC_QR_DIR "${CMAKE_BINARY_DIR}/orc-qr")
    file(DOWNLOAD "https://raw.githubusercontent.com/nayuki/QR-Code-generator/v1.8.0/cpp/qrcodegen.cpp"
        "${ORC_QR_DIR}/qrcodegen.cpp"
        EXPECTED_HASH SHA256=1f3b3fcdac6954c32cf583ccd02ec9b5901f756a38c461acedc70be4a77d3757)
    file(DOWNLOAD "https://raw.githubusercontent.com/nayuki/QR-Code-generator/v1.8.0/cpp/qrcodegen.hpp"
        "${ORC_QR_DIR}/qrcodegen.hpp"
        EXPECTED_HASH SHA256=b779c3b156cf7a57ce789d6fee4fc991ccc2913774d26c909d22bb8f26b2a793)

    enable_language(RC)
    set(ORC_WIN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/orc/win")
    string(REPLACE "." "," ORC_RC_VERSION "${MACOSX_BUNDLE_SHORT_VERSION_STRING},0")
    configure_file(orc/win/ORC.rc.in "${CMAKE_BINARY_DIR}/ORC.rc" @ONLY)

    add_executable(orc WIN32
        orc/main.cpp
        orc/Surface.cpp
        orc/Uf8Surface.cpp
        orc/Uf8Faces.cpp
        orc/Uc1Surface.cpp
        orc/OrcModes.cpp
        orc/OrcConfig.cpp
        orc/OrcMenu.cpp
        orc/DawUf1.cpp
        orc/DawUc1.cpp
        orc/OrcTray.cpp
        orc/OrcMediaWin.cpp
        orc/OrcWebWindow.cpp
        src/WinUsbDriver.cpp
        "${ORC_QR_DIR}/qrcodegen.cpp"
        "${CMAKE_BINARY_DIR}/ORC.rc"
        orc/Phones.cpp
        orc/Performers.cpp
        orc/WebSocket.cpp
        orc/PhonesServer.cpp
        orc/OrcSettingsModel.cpp
        orc/SettingsServer.cpp
        orc/OrcProfile.cpp
        "${WDL_DIR}/WDL/sha.cpp"
        ${ORC_SHARED_SOURCES}
        ${ORC_DAW_SOURCES}
        # The ports through Windows MIDI Services, from Windows 11 25H2 (plan block H).
        orc/DawMidiWin.cpp
        ${ORC_EXT_SOURCES} ${ORC_EXT_ORC_SOURCES})
    orc_windows_program(orc)
    # ⛔ Before the SDK's own cppwinrt folder: its base.h is another C++/WinRT version.
    target_include_directories(orc BEFORE PRIVATE "${ORC_WINRT_DIR}")
    target_link_libraries(orc PRIVATE windowsapp)
    # The whole C++/WinRT projection in one file is over the COFF section limit.
    set_source_files_properties(orc/DawMidiWin.cpp PROPERTIES COMPILE_OPTIONS /bigobj)
    # Microsoft's API beside ORC.exe; Windows' own copy wins where Windows has one.
    add_custom_command(TARGET orc POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${ORC_MIDI2_NATIVE}/Windows.Devices.Midi2.dll" "${ORC_MIDI2_NATIVE}/Windows.Devices.Midi2.pri"
            "$<TARGET_FILE_DIR:orc>")
    # Measurement M11: ORC's MIDI ports as MIDI 1.0 ports (tools/daw_midi_probe.cpp).
    add_executable(daw_midi_probe tools/daw_midi_probe.cpp orc/DawMidiWin.cpp ${ORC_SHARED_SOURCES} ${ORC_DAW_SOURCES})
    orc_windows_program(daw_midi_probe)
    target_include_directories(daw_midi_probe BEFORE PRIVATE "${ORC_WINRT_DIR}")
    target_link_libraries(daw_midi_probe PRIVATE windowsapp)
    target_link_libraries(orc PRIVATE orc_luau)
    target_compile_definitions(orc PRIVATE ORC_VERSION="${MACOSX_BUNDLE_SHORT_VERSION_STRING}")
    target_include_directories(orc PRIVATE "${ORC_QR_DIR}" "${orc_webview2_SOURCE_DIR}/build/native/include")
    target_link_libraries(orc PRIVATE "${orc_webview2_SOURCE_DIR}/build/native/x64/WebView2LoaderStatic.lib"
        version shlwapi ole32)
    # The driver's INF, embedded like in the extension.
    add_dependencies(orc reasixty_winusb_inf_gen)
    target_include_directories(orc PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
    # main(), not WinMain: no console, the same first line as on the Mac.
    target_link_options(orc PRIVATE /ENTRY:mainCRTStartup)
    set_target_properties(orc PROPERTIES OUTPUT_NAME ORC)
    # The pages beside the program, as orc::resourcesDir() expects them.
    add_custom_command(TARGET orc POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/orc/moreme" "$<TARGET_FILE_DIR:orc>/moreme"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/orc/settings" "$<TARGET_FILE_DIR:orc>/settings"
        ${ORC_EXT_BUNDLE_WIN})

    add_custom_target(orc_windows_all DEPENDS orc test_orc_settings test_uf8_faces test_ext_host test_ext_moved test_ext_permissions test_ext_package orcext test_ext_install test_ext_market test_ext_net ext_sim test_ext_face test_ext_surfaces test_daw_bridge daw_sim daw_check daw_midi_probe test_mcu_layer test_daw_ump test_hui_layer test_uc1_rme test_orc_keys test_orc_handover
        test_orc_phones test_orc_websocket test_orc_phones_server
        test_rme_osc test_rme_input test_rme_softkeys test_rme_face)
endif()

# ⇨ ORC ON LINUX (Frank 17.12.2026: "orc für Linux ist ein Muss. Rme kann bei Linux
# vorerst weg bleiben."; plan .local-docs/orc-extensions-plan.md, section 19, L1-L9).
# The UF8, UF1 and UC1, the DAW Bridge with ALSA MIDI ports, the extensions; no
# TotalMix and no MoreMe (orc/OrcConfig.h kRme). The settings in the browser
# (orc/OrcLinux.cpp). The program and its `resources` folder side by side, as the
# tarball has them (dist/linux/orc-linux-package.sh).
if(ORC_LINUX)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(ORC_ALSA REQUIRED IMPORTED_TARGET alsa)
    function(orc_linux_program t)
        target_include_directories(${t} PRIVATE src orc vendor/WDL "${WDL_DIR}" tests)
        target_link_libraries(${t} PRIVATE reasixty_libusb Threads::Threads ${CMAKE_DL_LIBS})
    endfunction()

    add_executable(orc
        orc/main.cpp
        orc/Surface.cpp
        orc/Uf8Surface.cpp
        orc/Uf8Faces.cpp
        orc/Uc1Surface.cpp
        orc/OrcModes.cpp
        orc/OrcConfig.cpp
        orc/OrcMenu.cpp
        orc/DawUf1.cpp
        orc/DawUc1.cpp
        orc/OrcLinux.cpp
        orc/OrcMediaLinux.cpp
        orc/Phones.cpp
        orc/Performers.cpp
        orc/WebSocket.cpp
        orc/PhonesServer.cpp
        orc/OrcSettingsModel.cpp
        orc/SettingsServer.cpp
        orc/OrcProfile.cpp
        "${WDL_DIR}/WDL/sha.cpp"
        src/linux_keys.cpp
        ${ORC_SHARED_SOURCES}
        ${ORC_DAW_SOURCES}
        orc/DawMidiAlsa.cpp
        ${ORC_EXT_SOURCES} ${ORC_EXT_ORC_SOURCES})
    orc_linux_program(orc)
    target_link_libraries(orc PRIVATE orc_luau PkgConfig::ORC_ALSA)
    target_compile_definitions(orc PRIVATE ORC_VERSION="${MACOSX_BUNDLE_SHORT_VERSION_STRING}")
    # The program finds its pages and libusb beside it, wherever the tarball went:
    # the same bundled libusb as Rea-Sixty's (the bundling step above), RUNPATH $ORIGIN.
    set_target_properties(orc PROPERTIES BUILD_WITH_INSTALL_RPATH TRUE INSTALL_RPATH "$ORIGIN")
    add_custom_command(TARGET orc POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${_reasixty_libusb_path}" "$<TARGET_FILE_DIR:orc>/${_reasixty_libusb_soname}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:orc>/resources"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/orc/settings" "$<TARGET_FILE_DIR:orc>/resources/settings"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/orc/moreme" "$<TARGET_FILE_DIR:orc>/resources/moreme"
        ${ORC_EXT_BUNDLE_LINUX}
        COMMENT "ORC's pages beside the program (resources/)"
        VERBATIM)
    set_property(TARGET orc APPEND PROPERTY LINK_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/orc/settings/settings.html" ${ORC_EXT_BUNDLE_FILES})

    set(ORC_SETTINGS_TEST_SOURCES
        orc/OrcSettingsModel.cpp orc/SettingsServer.cpp orc/OrcModes.cpp orc/OrcConfig.cpp
        orc/OrcProfile.cpp orc/PhonesServer.cpp orc/Phones.cpp orc/Performers.cpp orc/WebSocket.cpp
        "${WDL_DIR}/WDL/sha.cpp" ${ORC_SHARED_SOURCES} ${ORC_DAW_SOURCES}
        orc/DawMidiNone.cpp    # the page asks the MIDI ports; a test has none
        ${ORC_EXT_SOURCES} orc/ExtActions.cpp)
    add_executable(test_orc_settings tests/test_orc_settings.cpp ${ORC_SETTINGS_TEST_SOURCES})
    orc_linux_program(test_orc_settings)
    target_link_libraries(test_orc_settings PRIVATE orc_luau)
    target_include_directories(test_orc_settings PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
    target_compile_definitions(test_orc_settings PRIVATE
        ORC_SETTINGS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/orc/settings"
        ORC_EXAMPLE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/orc/examples/ch.stoersender.example")
    add_test(NAME orc_settings COMMAND test_orc_settings)

    add_executable(test_uf8_faces tests/test_uf8_faces.cpp orc/Uf8Faces.cpp ${ORC_SHARED_SOURCES} ${ORC_DAW_SOURCES})
    orc_linux_program(test_uf8_faces)
    add_test(NAME uf8_faces COMMAND test_uf8_faces)
    add_executable(test_ext_host tests/test_ext_host.cpp ${ORC_EXT_SOURCES} ${ORC_EXT_NET_DEPS})
    add_executable(test_ext_moved tests/test_ext_moved.cpp ${ORC_EXT_SOURCES} ${ORC_EXT_NET_DEPS} ${ORC_EXT_MOVED_CPP})
    add_executable(test_ext_install tests/test_ext_install.cpp ${ORC_EXT_SOURCES} ${ORC_EXT_NET_DEPS})
    add_executable(test_ext_market tests/test_ext_market.cpp ${ORC_EXT_SOURCES} ${ORC_EXT_NET_DEPS})
    foreach(t test_ext_host test_ext_moved test_ext_install test_ext_market)
        orc_linux_program(${t})
        target_link_libraries(${t} PRIVATE orc_luau)
    endforeach()
    target_compile_definitions(test_ext_moved PRIVATE ORC_BUNDLED_EXT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/orc/extensions")
    add_test(NAME ext_host COMMAND test_ext_host)
    add_test(NAME ext_moved COMMAND test_ext_moved)
    add_test(NAME ext_install COMMAND test_ext_install "${CMAKE_CURRENT_BINARY_DIR}/ext_install_scratch")
    add_test(NAME ext_market COMMAND test_ext_market "${CMAKE_CURRENT_BINARY_DIR}/ext_market_scratch")
    add_executable(test_ext_permissions tests/test_ext_permissions.cpp orc/ExtPermit.cpp orc/ExtManifest.cpp src/Sha256.cpp)
    orc_linux_program(test_ext_permissions)
    add_test(NAME ext_permissions COMMAND test_ext_permissions)
    set(ORC_EXT_PACKAGE_SOURCES orc/ExtPackage.cpp orc/ExtManifest.cpp orc/ExtPermit.cpp src/Sha256.cpp)
    add_executable(test_ext_package tests/test_ext_package.cpp ${ORC_EXT_PACKAGE_SOURCES})
    add_executable(orcext tools/orcext.cpp ${ORC_EXT_PACKAGE_SOURCES})
    foreach(t test_ext_package orcext)
        orc_linux_program(${t})
        target_link_libraries(${t} PRIVATE orc_zlib)
    endforeach()
    add_test(NAME ext_package COMMAND test_ext_package "${CMAKE_CURRENT_BINARY_DIR}/ext_package_scratch")
    add_executable(test_ext_net tests/test_ext_net.cpp orc/ExtNet.cpp orc/ExtOsc.cpp orc/ExtPermit.cpp src/Sha256.cpp ${ORC_EXT_NET_DEPS})
    orc_linux_program(test_ext_net)
    add_test(NAME ext_net COMMAND test_ext_net)
    set(ORC_EXT_SIM_SOURCES ${ORC_EXT_SOURCES} ${ORC_EXT_NET_DEPS} orc/ExtUf8Face.cpp orc/DawBridge.cpp src/TrackName.cpp src/Palette.cpp src/Protocol.cpp)
    add_executable(ext_sim tools/ext_sim.cpp ${ORC_EXT_SIM_SOURCES})
    add_executable(test_ext_face tests/test_ext_face.cpp ${ORC_EXT_SIM_SOURCES})
    foreach(t ext_sim test_ext_face)
        orc_linux_program(${t})
        target_link_libraries(${t} PRIVATE orc_luau)
        target_compile_definitions(${t} PRIVATE ORC_VERSION="${MACOSX_BUNDLE_SHORT_VERSION_STRING}"
            ORC_EXAMPLE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/orc/examples/ch.stoersender.example")
    endforeach()
    add_test(NAME ext_face COMMAND test_ext_face)
    add_test(NAME ext_example COMMAND ext_sim
        "${CMAKE_CURRENT_SOURCE_DIR}/orc/examples/ch.stoersender.example"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/ext_example.sim")
    add_test(NAME ext_stickypot COMMAND ext_sim
        "${CMAKE_CURRENT_SOURCE_DIR}/orc/examples/ch.stoersender.stickypot"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/ext_stickypot.sim")
    add_test(NAME ext_overlays COMMAND ext_sim
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/ext_fixtures/ch.test.overlays"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/ext_overlays.sim")
    add_test(NAME ext_meter COMMAND ext_sim
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/ext_fixtures/ch.test.meter"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/ext_meter.sim")
    # The template authors and their agents start from (plan 19, A1).
    add_test(NAME ext_template COMMAND ext_sim
        "${CMAKE_CURRENT_SOURCE_DIR}/orc/extension-template"
        "${CMAKE_CURRENT_SOURCE_DIR}/orc/extension-template/tests/basic.sim")
    foreach(pair "obs_proto:ch.stoersender.obs" "dyna:ch.stoersender.dynamount" "hue:ch.stoersender.hue")
        string(REPLACE ":" ";" pv "${pair}")
        list(GET pv 0 tname)
        list(GET pv 1 tdir)
        add_test(NAME ext_luau_${tname} COMMAND ext_sim --test
            "${CMAKE_CURRENT_SOURCE_DIR}/orc/extensions/${tdir}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/ext/${tname}.luau")
    endforeach()
    add_executable(test_ext_surfaces tests/test_ext_surfaces.cpp orc/ExtUf1Face.cpp orc/ExtUf1Overlay.cpp orc/ExtUc1Face.cpp orc/ExtUc1Overlay.cpp ${ORC_EXT_SOURCES} ${ORC_SHARED_SOURCES} ${ORC_DAW_SOURCES})
    orc_linux_program(test_ext_surfaces)
    target_link_libraries(test_ext_surfaces PRIVATE orc_luau)
    add_test(NAME ext_surfaces COMMAND test_ext_surfaces)
    add_executable(test_daw_bridge tests/test_daw_bridge.cpp orc/Uf8Faces.cpp orc/DawUf1.cpp orc/DawUc1.cpp ${ORC_SHARED_SOURCES} ${ORC_DAW_SOURCES})
    orc_linux_program(test_daw_bridge)
    add_test(NAME daw_bridge COMMAND test_daw_bridge)
    add_executable(daw_sim tools/daw_sim.cpp)
    target_include_directories(daw_sim PRIVATE orc)
    add_executable(daw_check tools/daw_check.cpp ${ORC_SHARED_SOURCES} ${ORC_DAW_SOURCES})
    orc_linux_program(daw_check)
    add_executable(test_mcu_layer tests/test_mcu_layer.cpp)
    target_include_directories(test_mcu_layer PRIVATE src)
    add_test(NAME mcu_layer COMMAND test_mcu_layer)
    add_executable(test_daw_ump tests/test_daw_ump.cpp)
    target_include_directories(test_daw_ump PRIVATE orc)
    add_test(NAME daw_ump COMMAND test_daw_ump)
    add_executable(test_hui_layer tests/test_hui_layer.cpp)
    target_include_directories(test_hui_layer PRIVATE src)
    add_test(NAME hui_layer COMMAND test_hui_layer)
endif()
