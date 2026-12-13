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

# Pinned: develop at 43de65c4 (#471), the eacp 5c and 5d were built and
# accepted against (5d needs eacp::GPU::halfToFloat, 5c OcclusionQueries and
# storage buffers). An existing build cache keeps its old value: reconfigure
# with -DEACP_GIT_TAG=<this> (or a fresh build dir) to move it.
set(EACP_GIT_TAG "43de65c456081b2bb758958736de41b3b4209ac7" CACHE STRING
    "The eacp branch, tag or commit to build against")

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
