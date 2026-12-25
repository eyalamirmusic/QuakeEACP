# MakeASound - the audio device library behind ioquake3-eacp's sound.
#
# https://github.com/eyalamirmusic/MakeASound (MIT), on miniaudio. ioq3 uses its
# device I/O only - DeviceManager, output for the mixer's ring and input for
# VoIP capture - so everything else it can build is off: no MSampler, no Ogg
# Vorbis, no plugin formats, hosting, validator, apps or tests, and the null
# MIDI backend (no Core MIDI / WinMM / ALSA dependency for a game that plays no
# MIDI). What comes out is the MakeASound target.
#
# It depends on eacp-core: CPM keys packages by name, and MakeASound asks for
# "eacp" exactly as cmake/Eacp.cmake added it, so the same checkout is reused
# rather than a second copy fetched. cmake/Eacp.cmake has to have run first.
#
# Configure with -DCPM_MakeASound_SOURCE=<path> to build a local checkout.

if(TARGET MakeASound)
    return()
endif()

if(NOT TARGET eacp-core)
    message(FATAL_ERROR "cmake/MakeASound.cmake: include(Eacp) has to run first")
endif()

include(CPM)

# Pinned: develop at a99bc606 (#192), which builds against the eacp pinned in
# cmake/Eacp.cmake. Before it, 609d466c (#170), which adds the Web's AudioWorklet
# backend: an eacp THREADS executable (the Web build under QEACP_WEB_THREADS)
# plays through an AudioWorklet, off the page's thread, with miniaudio's
# ScriptProcessor as its fallback. Before it, 34a0241d, the MakeASound every
# platform was first built and accepted against.
# A pin change here moves existing build dirs on their next configure; an
# -DMAKEASOUND_GIT_TAG=<other> is kept until -UMAKEASOUND_GIT_TAG
# (utils/pinned_git_tag).
include(utils/pinned_git_tag)
pinned_git_tag(MAKEASOUND_GIT_TAG "a99bc6062b4a37b092c086042b1785cbca0d2da0"
    "The MakeASound branch, tag or commit to build against"
    EARLIER develop 34a0241dccaa6507002433c1beba5389428d6158)

CPMAddPackage(
    NAME MakeASound
    GITHUB_REPOSITORY eyalamirmusic/MakeASound
    GIT_TAG ${MAKEASOUND_GIT_TAG}
    # Only what ioquake3-eacp links is built, not every target MakeASound defines.
    EXCLUDE_FROM_ALL YES
    OPTIONS
        "MAKEASOUND_BUILD_DEVICES ON"
        "MAKEASOUND_BUILD_MSAMPLER OFF"
        "MAKEASOUND_BUILD_OGG_VORBIS OFF"
        "MAKEASOUND_BUILD_ALL OFF"
        "MAKEASOUND_BUILD_PLUGIN OFF"
        "MAKEASOUND_BUILD_HOSTING OFF"
        "MAKEASOUND_BUILD_VALIDATOR OFF"
        "MAKEASOUND_MIDI_BACKEND Null")

if(NOT TARGET MakeASound)
    message(FATAL_ERROR "MakeASound was added but defines no MakeASound target")
endif()
