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

option(BUILD_SERVER "Build dedicated server (ioq3ded)" ON)
# The client is ioquake3-eacp (eacp + MakeASound, cmake/eacp_client.cmake). The
# SDL2/OpenGL client ioquake3 and its GL renderer libraries are no longer built.
option(BUILD_CLIENT "Build the client (ioquake3-eacp)" ON)
option(BUILD_GAME_LIBRARIES "Build game module libraries" ON)
option(BUILD_GAME_QVMS "Build game module qvms" ON)
option(BUILD_STANDALONE "Build binaries for standalone games" OFF)

option(USE_HTTP "HTTP download support" ON)
option(USE_CODEC_VORBIS "Ogg Vorbis support" ON)
option(USE_CODEC_OPUS "Ogg Opus support" ON)
option(USE_VOIP "Voice chat" ON)
option(USE_MUMBLE "Mumble support" ON)
option(USE_FREETYPE "Freetype font rendering" OFF)

option(USE_INTERNAL_LIBS "Use internally packaged libraries" ON)
option(USE_INTERNAL_ZLIB "Use internal copy of zlib" ${USE_INTERNAL_LIBS})
option(USE_INTERNAL_JPEG "Use internal copy of libjpeg" ${USE_INTERNAL_LIBS})
option(USE_INTERNAL_OGG "Use internal copy of ogg" ${USE_INTERNAL_LIBS})
option(USE_INTERNAL_VORBIS "Use internal copy of vorbis" ${USE_INTERNAL_LIBS})
option(USE_INTERNAL_OPUS "Use internal copy of opus" ${USE_INTERNAL_LIBS})

if(EMSCRIPTEN)
    # The Web: ioquake3-eacp on eacp's WebGPU host, wasm32
    # (cmake/platforms/emscripten.cmake, cmake/eacp_web.cmake, code/eacp/web/).
    # The engine runs on the page's thread; with QEACP_WEB_THREADS the sound
    # device's callback runs on an AudioWorklet thread of its own.
    #
    # Every object in a web link - eacp's, MakeASound's and ioq3's - has to be
    # compiled with the same exception model, wasm's own, so it is set here,
    # before any dependency or target exists.
    add_compile_options(-fwasm-exceptions)
    add_link_options(-fwasm-exceptions)

    # QEACP_WEB_THREADS: the client is an eacp THREADS executable (-pthread,
    # shared memory), so MakeASound plays through its AudioWorklet backend -
    # the mixer's ring read on the audio thread, as on the desktops - rather
    # than miniaudio's ScriptProcessor on the page's thread. Such a page loads
    # only cross-origin isolated (COOP same-origin, COEP require-corp; the site
    # brings a service worker that sets them where the host cannot,
    # code/eacp/web/coi-serviceworker.js). OFF is the one-thread build, which
    # any static host serves as it is.
    #
    # A shared-memory link takes only objects compiled with atomics and bulk
    # memory: eacp's and MakeASound's trees are (EACP_WEB_ATOMICS), and ioq3's
    # own get them here.
    option(QEACP_WEB_THREADS "Web: threads, and the sound on an AudioWorklet (needs COOP/COEP)" ON)
    if(QEACP_WEB_THREADS)
        set(EACP_WEB_ATOMICS ON CACHE BOOL "Compile the web build with atomics, for THREADS apps" FORCE)
        add_compile_options(-matomics -mbulk-memory)

        # The engine starts no thread of its own (the AudioWorklet is a Wasm
        # Worker, not a pthread), so no pool of pthread workers is started
        # with the page.
        set(EACP_WEB_PTHREAD_POOL_SIZE 0 CACHE STRING
            "Workers a THREADS web executable starts with (-sPTHREAD_POOL_SIZE)")
    endif()

    # Nothing here uses C++20 modules, and the scan for them runs without the
    # include paths Emscripten's ports (--use-port=emdawnwebgpu) add at compile
    # time, so it fails on eacp's WebGPU headers.
    set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

    # The engine's wasm is megabytes: kept beside the .js rather than embedded
    # in it, so the browser compiles it while it streams (the page is served
    # over http, never opened from file://).
    set(EACP_WEB_SINGLE_FILE OFF CACHE BOOL "Embed each web app's wasm in its .js, for file://")
endif()

# wasm32 is the one 32-bit target: what browsers run (eacp lets it through
# its own 64-bit check the same way).
if(CMAKE_SIZEOF_VOID_P EQUAL 4 AND NOT EMSCRIPTEN)
    message(FATAL_ERROR "32-bit targets are not supported: the targets are "
        "Windows x64, macOS x86_64/arm64, Linux x86_64/aarch64 and the Web "
        "(Emscripten, wasm32).")
endif()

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
# set by the time it is added. See BUILD.md for local checkouts.
if(BUILD_CLIENT)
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
include(eacp_client)
include(basegame)
include(missionpack)
include(eacp_client_qvms)

include(post_configure)
include(installer)
