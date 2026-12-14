# Emscripten (the Web): what the platform turns off. The page, the link
# options and the files the page needs are cmake/eacp_web.cmake's, once the
# client target exists.

if(NOT EMSCRIPTEN)
    return()
endif()

set(CMAKE_EXECUTABLE_SUFFIX ".js")

# A page loads no dynamic libraries and opens no socket of its own: QVMs only,
# no dedicated server, and none of what needs a network beyond fetch() -
# multiplayer (net_enabled 0, code/qcommon/net_ip.c), VoIP, Mumble and the
# HTTP/curl downloads.
set(BUILD_SERVER OFF CACHE INTERNAL "")
set(BUILD_GAME_LIBRARIES OFF CACHE INTERNAL "")
set(USE_HTTP OFF CACHE INTERNAL "")
set(USE_VOIP OFF CACHE INTERNAL "")
set(USE_MUMBLE OFF CACHE INTERNAL "")

# Disable LTO since the libraries Emscripten provides aren't LTO enabled
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION FALSE)
