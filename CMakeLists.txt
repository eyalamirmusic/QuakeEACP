# 3.31: eacp and MakeASound both require it (and it makes CMP0177, normalized
# install() DESTINATION paths, NEW by default).
cmake_minimum_required(VERSION 3.31)

list(APPEND CMAKE_MODULE_PATH ${CMAKE_SOURCE_DIR}/cmake)
include(identity)

# macOS: cache defaults, set before project() so that every target - ioq3's and
# eacp's alike - is built for the same slices and OS. A local build is native
# only; CI (which sets $CI) keeps the universal binary it has always shipped.
# Override with -DCMAKE_OSX_ARCHITECTURES=... as usual.
if(DEFINED ENV{CI})
    set(_QEACP_DEFAULT_OSX_ARCHITECTURES "arm64;x86_64")
else()
    set(_QEACP_DEFAULT_OSX_ARCHITECTURES "")
endif()
set(CMAKE_OSX_ARCHITECTURES "${_QEACP_DEFAULT_OSX_ARCHITECTURES}" CACHE STRING
    "macOS architectures to build (empty: the host's)")
set(CMAKE_OSX_DEPLOYMENT_TARGET 11.0 CACHE STRING "Minimum macOS version")
unset(_QEACP_DEFAULT_OSX_ARCHITECTURES)

project(${PROJECT_NAME} VERSION ${PROJECT_VERSION} LANGUAGES C CXX)

option(BUILD_SERVER "Build dedicated server" ON)
option(BUILD_CLIENT "Build client" ON)
option(BUILD_RENDERER_GL1 "Build GL1 renderer" ON)
option(BUILD_RENDERER_GL2 "Build GL2 renderer" ON)
option(BUILD_GAME_LIBRARIES "Build game module libraries" ON)
option(BUILD_GAME_QVMS "Build game module qvms" ON)
option(BUILD_STANDALONE "Build binaries for standalone games" OFF)

option(USE_RENDERER_DLOPEN "Dynamically load the renderer(s)" ON)
# Off by default: the software mixer on SDL or MakeASound is the port's sound
# path; snd_openal.c/qal.c are removed in a later phase.
option(USE_OPENAL "OpenAL audio" OFF)
option(USE_OPENAL_DLOPEN "Dynamically load OpenAL" ON)
option(USE_HTTP "HTTP download support" ON)
option(USE_CODEC_VORBIS "Ogg Vorbis support" ON)
option(USE_CODEC_OPUS "Ogg Opus support" ON)
option(USE_VOIP "Voice chat" ON)
option(USE_MUMBLE "Mumble support" ON)
option(USE_FREETYPE "Freetype font rendering" OFF)

option(USE_INTERNAL_LIBS "Use internally packaged libraries" ON)
option(USE_INTERNAL_SDL "Use internal SDL binary (if available)" ${USE_INTERNAL_LIBS})
option(USE_INTERNAL_ZLIB "Use internal copy of zlib" ${USE_INTERNAL_LIBS})
option(USE_INTERNAL_JPEG "Use internal copy of libjpeg" ${USE_INTERNAL_LIBS})
option(USE_INTERNAL_OGG "Use internal copy of ogg" ${USE_INTERNAL_LIBS})
option(USE_INTERNAL_VORBIS "Use internal copy of vorbis" ${USE_INTERNAL_LIBS})
option(USE_INTERNAL_OPUS "Use internal copy of opus" ${USE_INTERNAL_LIBS})

# Which client executables to build: SDL is today's ioquake3 (SDL2 + OpenGL +
# OpenAL), EACP the port's ioquake3-eacp (eacp + MakeASound), BOTH builds the
# two side by side while the port is under way.
set(QEACP_PLATFORM BOTH CACHE STRING "Client platform layer: SDL, EACP or BOTH")
set_property(CACHE QEACP_PLATFORM PROPERTY STRINGS SDL EACP BOTH)
if(NOT QEACP_PLATFORM MATCHES "^(SDL|EACP|BOTH)$")
    message(FATAL_ERROR "QEACP_PLATFORM must be SDL, EACP or BOTH (got '${QEACP_PLATFORM}')")
endif()

if(EMSCRIPTEN AND NOT QEACP_PLATFORM STREQUAL "SDL")
    # The web build of the eacp client is a later phase.
    message(STATUS "QEACP_PLATFORM: Emscripten builds the SDL client only for now")
    set(QEACP_PLATFORM SDL CACHE STRING "Client platform layer: SDL, EACP or BOTH" FORCE)
elseif(CMAKE_SIZEOF_VOID_P EQUAL 4 AND NOT QEACP_PLATFORM STREQUAL "SDL")
    # eacp requires a 64-bit toolchain.
    message(STATUS "QEACP_PLATFORM: 32-bit target, building the SDL client only")
    set(QEACP_PLATFORM SDL CACHE STRING "Client platform layer: SDL, EACP or BOTH" FORCE)
endif()

set(BUILD_SDL_CLIENT OFF)
set(BUILD_EACP_CLIENT OFF)
if(BUILD_CLIENT AND QEACP_PLATFORM MATCHES "^(SDL|BOTH)$")
    set(BUILD_SDL_CLIENT ON)
endif()
if(BUILD_CLIENT AND QEACP_PLATFORM MATCHES "^(EACP|BOTH)$")
    set(BUILD_EACP_CLIENT ON)
endif()

# The SDL client's sound device layer (QEACP_SOUND): sets QEACP_SDL_SOUND_MAKEASOUND.
include(sound_makeasound)

# Release build by default, set externally if you want something else
if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# One MSVC runtime for everything in the process, pinned before any dependency
# is added: /MD (/MDd in Debug), which is what ioq3 always got implicitly.
# eacp and MakeASound must not pick a different one - mixing /MT and /MD fails
# at link time.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# eacp and MakeASound, through CPM. Added here - before ioq3's own global
# settings (LTO, compiler flags and definitions, platform tweaks) - so that
# none of those reach them: a subdirectory inherits only what its parent has
# set by the time it is added. See BUILD.md for local checkouts. The SDL client
# needs them too when its sound goes through MakeASound (QEACP_SOUND).
if(BUILD_EACP_CLIENT OR QEACP_SDL_SOUND_MAKEASOUND)
    include(Eacp)
    include(MakeASound)

    # CPM.cmake's own cmake_minimum_required(3.14) runs in this scope and
    # leaves CMAKE_MINIMUM_REQUIRED_VERSION at 3.14 (the QVM tools build reads
    # it); policies are unaffected, include() scopes those. Put it back.
    cmake_minimum_required(VERSION 3.31)
endif()

# Try to enable LTO by default (for ioq3's own targets: eacp and MakeASound
# were added above and decide their own)
include(CheckIPOSupported)
check_ipo_supported(RESULT IPO_SUPPORTED)
if(IPO_SUPPORTED)
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION TRUE)
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_DEBUG FALSE)
endif()

if(NOT PRODUCT_VERSION)
    set(PRODUCT_VERSION "${CMAKE_PROJECT_VERSION}")

    if(EXISTS "${CMAKE_SOURCE_DIR}/.git")
        execute_process(
            COMMAND git describe --tags --exact-match
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
            OUTPUT_VARIABLE GIT_TAG
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET)

        if(NOT GIT_TAG STREQUAL "${PRODUCT_VERSION}")
            execute_process(
                COMMAND git show -s --pretty=format:%h
                WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
                OUTPUT_VARIABLE GIT_REV
                OUTPUT_STRIP_TRAILING_WHITESPACE
                ERROR_QUIET)

            if(GIT_REV)
                set(PRODUCT_VERSION "${PRODUCT_VERSION}_g${GIT_REV}")
            endif()
        endif()
    endif()
endif()

add_compile_definitions(PRODUCT_VERSION="${PRODUCT_VERSION}")

# For CI to read from
file(GENERATE OUTPUT ${CMAKE_BINARY_DIR}/version.txt CONTENT ${PRODUCT_VERSION})

if(DEFINED ENV{SOURCE_DATE_EPOCH})
    string(TIMESTAMP PRODUCT_DATE "%b %d %Y" UTC)
    add_compile_definitions(PRODUCT_DATE="${PRODUCT_DATE}")
endif()

set(SOURCE_DIR ${CMAKE_SOURCE_DIR}/code)

include(compilers/all)
include(platforms/all)
include(libraries/all)

include(server)
include(renderer_gl1)
include(renderer_gl2)
include(client)
include(eacp_client)
include(basegame)
include(missionpack)
include(eacp_client_qvms)

include(post_configure)
include(installer)
