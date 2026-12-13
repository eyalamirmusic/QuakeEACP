# ioquake3-eacp: the client on eacp (window, loop, input, GPU) and MakeASound
# (audio devices), built beside the SDL ioquake3 while the port is under way
# (QEACP_PLATFORM EACP or BOTH).
#
# Phase 4: the whole engine - client, server, botlib, qcommon, the Sys layer -
# on the eacp host in code/eacp/, with no SDL, no OpenGL and no OpenAL. Every
# engine-side difference is behind QEACP_HOST, defined for this target only, so
# the SDL ioquake3 is built from the same files unchanged.
#
#   - the loop: eacp's (Main.cpp, View.cpp); sys_main.c's main() becomes
#     QEACP_Init/QEACP_Frame (eacp_bridge.h)
#   - input: in_eacp.c + Input.cpp, in place of sdl/sdl_input.c
#   - the renderer (QEACP_RENDERER): renderergl2 on its eacp RHI (GL2, the
#     default; Phase 5a, cmake/renderer_gl2_eacp.cmake), or the null renderer
#     tr_null.c (NULL). Whatever renderer this exe gets, it is linked into it -
#     never loaded as a DLL - because eacp is static C++ libraries with
#     process-wide singletons (GPU::Device::shared()) that a renderer DLL would
#     carry a second copy of. USE_RENDERER_DLOPEN is the SDL client's only.
#   - sound: the software mixer on MakeASound (code/eacp/snd_makeasound.cpp,
#     the static library cmake/sound_makeasound.cmake shares with the SDL
#     client); no OpenAL
#   - game modules: native DLLs through LoadLibrary/dlopen (sys_loadlib.h), and
#     QVMs, as before
#
# The C++ in code/eacp/ sees the engine only through code/eacp/eacp_bridge.h
# (extern "C", narrow); no engine header is included into C++ apart from the
# key enum the bridge itself pulls in.

if(NOT BUILD_EACP_CLIENT)
    return()
endif()

include(utils/set_output_dirs)
include(shared_sources)

set(EACP_CLIENT_BINARY ${CLIENT_NAME}-eacp)

# client.cmake's list less sdl/sdl_input.c and sdl/sdl_snd.c, and less OpenAL
# (qal.c; USE_OPENAL is never defined here, whatever the SDL client is built
# with). Spelt out rather than taken from client.cmake, which
# returns before defining it when only the eacp client is built.
set(EACP_ENGINE_CLIENT_SOURCES
    ${SOURCE_DIR}/client/cl_cgame.c
    ${SOURCE_DIR}/client/cl_cin.c
    ${SOURCE_DIR}/client/cl_console.c
    ${SOURCE_DIR}/client/cl_input.c
    ${SOURCE_DIR}/client/cl_keys.c
    ${SOURCE_DIR}/client/cl_main.c
    ${SOURCE_DIR}/client/cl_net_chan.c
    ${SOURCE_DIR}/client/cl_parse.c
    ${SOURCE_DIR}/client/cl_scrn.c
    ${SOURCE_DIR}/client/cl_ui.c
    ${SOURCE_DIR}/client/cl_avi.c
    ${SOURCE_DIR}/client/snd_altivec.c
    ${SOURCE_DIR}/client/snd_adpcm.c
    ${SOURCE_DIR}/client/snd_dma.c
    ${SOURCE_DIR}/client/snd_mem.c
    ${SOURCE_DIR}/client/snd_mix.c
    ${SOURCE_DIR}/client/snd_wavelet.c
    ${SOURCE_DIR}/client/snd_main.c
    ${SOURCE_DIR}/client/snd_codec.c
    ${SOURCE_DIR}/client/snd_codec_wav.c
    ${SOURCE_DIR}/client/snd_codec_ogg.c
    ${SOURCE_DIR}/client/snd_codec_opus.c
    # Built without USE_OPENAL: S_AL_Init's stub, which snd_main.c calls
    ${SOURCE_DIR}/client/snd_openal.c
    ${CLIENT_PLATFORM_SOURCES}
)

if(USE_MUMBLE)
    list(APPEND EACP_ENGINE_CLIENT_SOURCES ${SOURCE_DIR}/client/libmumblelink.c)
endif()

# The Win32 resource script embeds ioq3's own manifest, which the eacp app does
# not want in place of the linker's (and eacp's) defaults.
set(EACP_SYSTEM_SOURCES ${SYSTEM_SOURCES})
list(FILTER EACP_SYSTEM_SOURCES EXCLUDE REGEX "\\.rc$")

set(QEACP_RENDERER GL2 CACHE STRING "ioquake3-eacp's renderer: GL2 (renderergl2 on eacp) or NULL (draws nothing)")
set_property(CACHE QEACP_RENDERER PROPERTY STRINGS GL2 NULL)
if(NOT QEACP_RENDERER MATCHES "^(GL2|NULL)$")
    message(FATAL_ERROR "QEACP_RENDERER must be GL2 or NULL (got '${QEACP_RENDERER}')")
endif()

# The engine side of the platform layer, in C
set(EACP_ENGINE_HOST_SOURCES
    ${SOURCE_DIR}/eacp/in_eacp.c
    # the game data setup's installer unpacking (GameData.h), on ioq3's zlib
    ${SOURCE_DIR}/eacp/gamedata_extract.c
)
if(QEACP_RENDERER STREQUAL "NULL")
    list(APPEND EACP_ENGINE_HOST_SOURCES ${SOURCE_DIR}/eacp/tr_null.c)
else()
    include(renderer_gl2_eacp)
endif()

# The mixer's device layer: SNDDMA_* on MakeASound, in C++ but outside the
# engine object library and the app, in a static library of its own
qeacp_snd_makeasound_library(EACP_SOUND_LIBRARY)

# The eacp app, in C++
set(EACP_APP_SOURCES
    ${SOURCE_DIR}/eacp/Main.cpp
    ${SOURCE_DIR}/eacp/App.h
    ${SOURCE_DIR}/eacp/View.h
    ${SOURCE_DIR}/eacp/View.cpp
    ${SOURCE_DIR}/eacp/Input.h
    ${SOURCE_DIR}/eacp/Input.cpp
    ${SOURCE_DIR}/eacp/Host.h
    ${SOURCE_DIR}/eacp/Host.cpp
    ${SOURCE_DIR}/eacp/FallbackTimer.h
    ${SOURCE_DIR}/eacp/FallbackTimer.cpp
    ${SOURCE_DIR}/eacp/GameData.h
    ${SOURCE_DIR}/eacp/GameData.cpp
    ${SOURCE_DIR}/eacp/eacp_bridge.h
)

set(EACP_ENGINE_SOURCES
    ${SERVER_SOURCES}
    ${EACP_ENGINE_CLIENT_SOURCES}
    ${COMMON_SOURCES}
    ${BOTLIB_SOURCES}
    ${EACP_SYSTEM_SOURCES}
    ${ASM_SOURCES}
    ${CLIENT_LIBRARY_SOURCES}
    ${EACP_ENGINE_HOST_SOURCES}
)
list(REMOVE_DUPLICATES EACP_ENGINE_SOURCES)

# The engine is an object library of its own, so that what eacp's targets
# propagate to their users (C++ options such as /Zc:preprocessor, include
# paths, definitions) reaches only the C++ app and never the engine's C or the
# MASM sources; and so that QEACP_HOST and ioq3's definitions stay on the
# engine's side of the bridge.
set(EACP_ENGINE_TARGET ${EACP_CLIENT_BINARY}-engine)
add_library(${EACP_ENGINE_TARGET} OBJECT ${EACP_ENGINE_SOURCES})

add_executable(${EACP_CLIENT_BINARY} ${EACP_APP_SOURCES} $<TARGET_OBJECTS:${EACP_ENGINE_TARGET}>)

if(QEACP_RENDERER STREQUAL "GL2")
    target_sources(${EACP_CLIENT_BINARY} PRIVATE
        ${QEACP_RENDERER_GL2_CXX}
        $<TARGET_OBJECTS:${QEACP_RENDERER_GL2_TARGET}>)
    target_include_directories(${EACP_CLIENT_BINARY} PRIVATE ${SOURCE_DIR}/renderergl2/eacp)
    target_compile_definitions(${EACP_CLIENT_BINARY} PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:QEACP_RENDERER_GL2=1>)
    target_link_libraries(${EACP_CLIENT_BINARY} PRIVATE ${QEACP_RENDERER_GL2_LIBRARIES})
endif()

# What the SDL client is built with, less SDL and OpenAL
set(EACP_CLIENT_DEFINITIONS ${CLIENT_DEFINITIONS})
list(REMOVE_ITEM EACP_CLIENT_DEFINITIONS
    USE_INTERNAL_SDL_HEADERS
    USE_OPENAL
    USE_OPENAL_DLOPEN
    USE_INTERNAL_OPENAL_HEADERS
    USE_RENDERER_DLOPEN)
list(APPEND EACP_CLIENT_DEFINITIONS QEACP_HOST BOTLIB)

if(BUILD_STANDALONE)
    list(APPEND EACP_CLIENT_DEFINITIONS STANDALONE)
endif()
if(USE_HTTP)
    list(APPEND EACP_CLIENT_DEFINITIONS USE_HTTP)
endif()
if(USE_VOIP)
    list(APPEND EACP_CLIENT_DEFINITIONS USE_VOIP)
endif()
if(USE_MUMBLE)
    list(APPEND EACP_CLIENT_DEFINITIONS USE_MUMBLE)
endif()
list(REMOVE_DUPLICATES EACP_CLIENT_DEFINITIONS)

set(EACP_CLIENT_INCLUDE_DIRS ${CLIENT_INCLUDE_DIRS})
if(SDL2_INCLUDE_DIRS)
    list(REMOVE_ITEM EACP_CLIENT_INCLUDE_DIRS ${SDL2_INCLUDE_DIRS})
endif()
if(OPENAL_INCLUDE_DIR)
    list(REMOVE_ITEM EACP_CLIENT_INCLUDE_DIRS ${OPENAL_INCLUDE_DIR})
endif()

set(EACP_CLIENT_LIBRARIES ${CLIENT_LIBRARIES})
if(SDL2_LIBRARIES)
    list(REMOVE_ITEM EACP_CLIENT_LIBRARIES ${SDL2_LIBRARIES})
endif()
if(OPENAL_LIBRARY)
    list(REMOVE_ITEM EACP_CLIENT_LIBRARIES ${OPENAL_LIBRARY})
endif()

target_include_directories(${EACP_ENGINE_TARGET} PRIVATE
    ${EACP_CLIENT_INCLUDE_DIRS}
    ${SOURCE_DIR}/eacp)
target_compile_definitions(${EACP_ENGINE_TARGET} PRIVATE ${EACP_CLIENT_DEFINITIONS})
target_compile_options(${EACP_ENGINE_TARGET} PRIVATE ${CLIENT_COMPILE_OPTIONS})

if(QEACP_RENDERER STREQUAL "GL2")
    # what the SDL client's static renderer is built with: the client's
    # definitions beside the renderer's own
    target_compile_definitions(${QEACP_RENDERER_GL2_TARGET} PRIVATE ${EACP_CLIENT_DEFINITIONS})
    target_compile_options(${QEACP_RENDERER_GL2_TARGET} PRIVATE ${CLIENT_COMPILE_OPTIONS})
endif()

target_include_directories(${EACP_CLIENT_BINARY} PRIVATE ${SOURCE_DIR}/eacp)
target_link_libraries(${EACP_CLIENT_BINARY} PRIVATE
    ${COMMON_LIBRARIES}
    ${EACP_CLIENT_LIBRARIES}
    ${EACP_SOUND_LIBRARY}
    eacp-gpu
    # HTTP for the game data setup's demo download (GameData.h): NSURLSession,
    # WinHTTP, or libcurl on Linux
    eacp-network
    MakeASound)
# ioq3's manifest is left out with the .rc above, so the linker makes one
set(EACP_CLIENT_LINK_OPTIONS ${CLIENT_LINK_OPTIONS})
list(REMOVE_ITEM EACP_CLIENT_LINK_OPTIONS "/MANIFEST:NO")
target_link_options(${EACP_CLIENT_BINARY} PRIVATE ${EACP_CLIENT_LINK_OPTIONS})

if(WIN32)
    # The eacp C++ only: Windows 10 and up, as eacp (a D3D12 library) is
    # compiled for, and keep <windows.h> from defining min/max or pulling in the
    # rest of Win32 in the same translation units as eacp's headers. The
    # engine's C is built as it is for the SDL client (sys_win32.c needs the
    # parts WIN32_LEAN_AND_MEAN leaves out).
    target_compile_definitions(${EACP_CLIENT_BINARY} PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:WINVER=0x0A00>
        $<$<COMPILE_LANGUAGE:CXX>:_WIN32_WINNT=0x0A00>
        $<$<COMPILE_LANGUAGE:CXX>:NOMINMAX>
        $<$<COMPILE_LANGUAGE:CXX>:WIN32_LEAN_AND_MEAN>)
endif()

if(APPLE)
    set_target_properties(${EACP_CLIENT_BINARY} PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_BUNDLE_NAME ${EACP_CLIENT_BINARY}
        MACOSX_BUNDLE_GUI_IDENTIFIER ${MACOS_BUNDLE_ID}-eacp)
endif()

# eacp's per-target defaults, applied by hand rather than through
# set_default_target_setting: its warning flags (/W4, or -Wall -Wextra
# -Wpedantic) are for eacp's C++, and the engine's C already gets ioq3's own.
if(MSVC)
    target_compile_options(${EACP_CLIENT_BINARY} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/W4>)
elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(${EACP_CLIENT_BINARY} PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:-Wall> $<$<COMPILE_LANGUAGE:CXX>:-Wextra>)
endif()
if(APPLE)
    # eacp's Info.plist template in place of cmake/Info.plist.in (the SDL
    # app's), filled from the same identity as ioquake3.app: version, icon,
    # copyright. The icon goes into Contents/Resources as a bundle resource.
    eacp_bundle_plist_template(_qeacp_plist)
    get_filename_component(_qeacp_icon_name ${MACOS_ICON_PATH} NAME)
    target_sources(${EACP_CLIENT_BINARY} PRIVATE ${MACOS_ICON_PATH})
    set_source_files_properties(${MACOS_ICON_PATH} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    set_target_properties(${EACP_CLIENT_BINARY} PROPERTIES
        MACOSX_BUNDLE_INFO_PLIST "${_qeacp_plist}"
        MACOSX_BUNDLE_ICON_FILE ${_qeacp_icon_name}
        MACOSX_BUNDLE_SHORT_VERSION_STRING ${PRODUCT_VERSION}
        MACOSX_BUNDLE_BUNDLE_VERSION ${PRODUCT_VERSION}
        MACOSX_BUNDLE_LONG_VERSION_STRING ${PRODUCT_VERSION}
        MACOSX_BUNDLE_COPYRIGHT ${COPYRIGHT})
    unset(_qeacp_icon_name)
    unset(_qeacp_plist)
endif()

# GUI subsystem (WIN32_EXECUTABLE + /ENTRY:mainCRTStartup, so a plain
# int main() runs without a console).
eacp_set_gui_subsystem(${EACP_CLIENT_BINARY})

set_output_dirs(${EACP_CLIENT_BINARY})

# Run-time DLLs next to the exe, as CLIENT_DEPLOY_LIBRARIES does for SDL2.dll:
# whatever shared libraries eacp or MakeASound bring in. Empty today (both are
# static); the command is skipped then. SDL2.dll is not among them.
if(WIN32)
    add_custom_command(TARGET ${EACP_CLIENT_BINARY} POST_BUILD
        COMMAND "$<$<BOOL:$<TARGET_RUNTIME_DLLS:${EACP_CLIENT_BINARY}>>:${CMAKE_COMMAND};-E;copy_if_different;$<TARGET_RUNTIME_DLLS:${EACP_CLIENT_BINARY}>;$<TARGET_FILE_DIR:${EACP_CLIENT_BINARY}>>"
        COMMAND_EXPAND_LISTS)
endif()
