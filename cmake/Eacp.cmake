# eacp - window, app loop, input, threads and GPU for ioquake3-eacp.
#
# https://github.com/eyalamirmusic/eacp, added through CPM as a subproject of
# ioq3 (ioq3 stays the top-level project: its CMake uses CMAKE_SOURCE_DIR
# throughout). The WebView module is not needed and is off.
#
# Configure with -DCPM_eacp_SOURCE=<path> to build a local checkout instead of
# fetching. -DEACP_GIT_TAG=<branch|tag|commit> picks what is fetched.
#
# Included from the top-level CMakeLists.txt *before* ioq3's own global settings
# (LTO, /W4 and friends, compile definitions), so none of them reach eacp.

if(TARGET eacp-core)
    return()
endif()

include(CPM)

# Pinned: develop at fafe2e7b (#640), past ee3615de (#615), which moved the file
# pickers and openExternalURL out of App.h into FilePicker.h and AppShell.h
# (GameData.cpp includes both). Before it, 04e703ba (#519), past bde6b0cc
# (#521): asyncDownload and
# asyncRequest fill in and honour the caller's DownloadProgress, so the demo
# download's progress bar and its cancel go through GameData's own block.
# Before it, 639255d5 (#502). Past 43de65c4 (#471), the eacp 5c and 5d
# were built and accepted against (5d needs eacp::GPU::halfToFloat, 5c
# OcclusionQueries and storage buffers), it has TextureDescriptor::clearColor/
# clearDepth/clearStencil as D3D12's optimised clear value (#501: no #820 on a
# pass's load-action clear) and GPUView-Windows holding a resize asked for
# inside an open frame until the frame ends (#502: no #904 when the engine
# resizes the window from View::render).
# A pin change here moves existing build dirs on their next configure; an
# -DEACP_GIT_TAG=<other> is kept until -UEACP_GIT_TAG (utils/pinned_git_tag).
include(utils/pinned_git_tag)
pinned_git_tag(EACP_GIT_TAG "fafe2e7ba4266e1ca3c977f9d5bb460de8e0509e"
    "The eacp branch, tag or commit to build against"
    EARLIER develop 43de65c456081b2bb758958736de41b3b4209ac7
        639255d5ca5491c8e59e8182a6aa0e4bb0cac7a1)

CPMAddPackage(
    NAME eacp
    GITHUB_REPOSITORY eyalamirmusic/eacp
    GIT_TAG ${EACP_GIT_TAG}
    # Only what ioquake3-eacp links is built, not every target eacp defines.
    EXCLUDE_FROM_ALL YES
    OPTIONS
        "EACP_BUILD_WEBVIEW OFF")

if(NOT TARGET eacp-gpu)
    message(FATAL_ERROR "eacp was added but defines no eacp-gpu target (no GPU backend for this platform?)")
endif()
