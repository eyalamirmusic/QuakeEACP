# Sound device layer for the SDL client (ioquake3): QEACP_SOUND picks what the
# software mixer (client/snd_dma.c) plays through.
#
#   MakeASound (default)  code/eacp/snd_makeasound.cpp on MakeASound's
#                         DeviceManager; no SDL audio is initialised
#   SDL                   the stock code/sdl/sdl_snd.c
#
# The eacp client (ioquake3-eacp) always uses MakeASound. ioq3ded has no sound
# and never links MakeASound.
#
# Included from the top-level CMakeLists.txt after BUILD_SDL_CLIENT is known and
# before eacp/MakeASound are added (they are added for the SDL client too when
# it uses MakeASound). Sets QEACP_SDL_SOUND_MAKEASOUND, read by cmake/client.cmake.

set(QEACP_SOUND MakeASound CACHE STRING "Sound device layer of the SDL client: MakeASound or SDL")
set_property(CACHE QEACP_SOUND PROPERTY STRINGS MakeASound SDL)
if(NOT QEACP_SOUND MATCHES "^(MakeASound|SDL)$")
    message(FATAL_ERROR "QEACP_SOUND must be MakeASound or SDL (got '${QEACP_SOUND}')")
endif()

set(QEACP_SDL_SOUND_MAKEASOUND OFF)
if(BUILD_SDL_CLIENT AND QEACP_SOUND STREQUAL "MakeASound")
    if(EMSCRIPTEN)
        # The web build keeps SDL audio until the eacp web client exists.
        message(STATUS "QEACP_SOUND: Emscripten builds use SDL audio for now")
    elseif(CMAKE_SIZEOF_VOID_P EQUAL 4)
        # MakeASound depends on eacp-core, which requires a 64-bit toolchain.
        message(STATUS "QEACP_SOUND: 32-bit target, using SDL audio")
    else()
        set(QEACP_SDL_SOUND_MAKEASOUND ON)
    endif()
endif()

if(BUILD_SDL_CLIENT)
    if(QEACP_SDL_SOUND_MAKEASOUND)
        message(STATUS "SDL client sound: MakeASound")
    else()
        message(STATUS "SDL client sound: SDL")
    endif()
endif()
