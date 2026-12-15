# ioquake3-eacp in the browser (Emscripten): the page, the link options and
# the site a static host serves. Included from cmake/eacp_client.cmake once
# the client target exists; the platform's switches (no server, no native
# game libraries, no HTTP/VoIP/Mumble) are cmake/platforms/emscripten.cmake's.
#
# The engine runs on eacp's WebGPU host, on the page's thread, its frame
# stepped from the GPUView's requestAnimationFrame (code/eacp/View.cpp) with
# com_maxfps 0, so it needs neither Asyncify nor JSPI. Under QEACP_WEB_THREADS
# (the top CMakeLists.txt) it is an eacp THREADS executable: MakeASound's
# device callback then runs on an AudioWorklet thread, and the page has to be
# cross-origin isolated. The page (code/eacp/web/) chooses the game data
# before the engine is loaded, unlocks the audio and the pointer with its
# click to play, and keeps the player's files in the browser's storage
# (code/eacp/web/Storage.js).

if(NOT EMSCRIPTEN)
    return()
endif()

set(QEACP_WEB_DIR ${SOURCE_DIR}/eacp/web)

target_sources(${EACP_CLIENT_BINARY} PRIVATE
    ${SOURCE_DIR}/eacp/Web.h
    ${SOURCE_DIR}/eacp/Web.cpp)

# eacp's link options for a page: a growable memory, a runtime that exits
# with Apps::quit, the uncaught-exception hook and the IDBFS mount on
# ~/.local/share (eacp's Docs/Web.md). Its generic <app>.html stays in the
# build tree, for Launch.mjs; the site gets ours (below).
#
# THREADS links -pthread (eacp-web-threads) and marks the target
# EACP_WEB_THREADS, which is what MakeASound reads to link its AudioWorklet
# backend into it (-sAUDIO_WORKLET, -sWASM_WORKERS; its Lib/Devices.cmake).
if(QEACP_WEB_THREADS)
    set(_qeacp_web_threads THREADS)
else()
    set(_qeacp_web_threads "")
endif()
eacp_web_executable(${EACP_CLIENT_BINARY} NO_GALLERY ${_qeacp_web_threads}
    DESCRIPTION "Quake III Arena (ioquake3) on eacp's WebGPU host")
unset(_qeacp_web_threads)

# After eacp's, so these win where they overlap (its stack is 1 MB). ioq3's
# renderer and botlib put large arrays on the stack, as on the desktops (8 MB
# there); the hunk (com_hunkmegs), the zone and the paks in the in-memory file
# system share wasm32's 4 GB.
#
# Storage.js is a --pre-js: before main() it mounts ~/.config and
# ~/.local/state beside eacp's ~/.local/share, puts the player's own game data
# (when the page chose it) into the in-memory file system, and holds main()
# back until both are in.
target_link_options(${EACP_CLIENT_BINARY} PRIVATE
    -sSTACK_SIZE=8MB
    -sINITIAL_MEMORY=256MB
    -sMAXIMUM_MEMORY=4GB
    "SHELL:--pre-js \"${QEACP_WEB_DIR}/Storage.js\"")
set_property(TARGET ${EACP_CLIENT_BINARY} APPEND PROPERTY
    LINK_DEPENDS "${QEACP_WEB_DIR}/Storage.js")

# The site: <build>/site holds exactly what a static host serves - our
# index.html (the click to play, the game data choice, the progress bar, the
# WebGPU check), GameData.js (the choice and the player's files, before the
# engine runs), ioquake3-eacp.js and ioquake3-eacp.wasm. No game data: the
# demo is fetched from archive.org at run time and the full game is the
# player's own.
#
# And coi-serviceworker.js, written here with QEACP_WEB_THREADS in it: in a
# threads build it makes the page cross-origin isolated on a host that
# cannot send COOP/COEP itself (GitHub Pages); in a one-thread build it does
# nothing but unregister a worker an earlier threads build left.
set(QEACP_WEB_SITE_DIR ${CMAKE_BINARY_DIR}/site CACHE INTERNAL "")
if(QEACP_WEB_THREADS)
    set(QEACP_WEB_THREADS_JS true)
else()
    set(QEACP_WEB_THREADS_JS false)
endif()
configure_file(${QEACP_WEB_DIR}/coi-serviceworker.js.in
    ${CMAKE_CURRENT_BINARY_DIR}/coi-serviceworker.js @ONLY)
unset(QEACP_WEB_THREADS_JS)
set(_qeacp_web_page_files
    ${QEACP_WEB_DIR}/index.html
    ${QEACP_WEB_DIR}/GameData.js
    ${CMAKE_CURRENT_BINARY_DIR}/coi-serviceworker.js)

add_custom_command(TARGET ${EACP_CLIENT_BINARY} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${QEACP_WEB_SITE_DIR}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${_qeacp_web_page_files}
        "$<TARGET_FILE:${EACP_CLIENT_BINARY}>"
        "$<TARGET_FILE_DIR:${EACP_CLIENT_BINARY}>/$<TARGET_FILE_BASE_NAME:${EACP_CLIENT_BINARY}>.wasm"
        "${QEACP_WEB_SITE_DIR}"
    COMMENT "Laying out the web site in ${QEACP_WEB_SITE_DIR}"
    VERBATIM)

foreach(_qeacp_web_file IN LISTS _qeacp_web_page_files)
    set_property(TARGET ${EACP_CLIENT_BINARY} APPEND PROPERTY LINK_DEPENDS "${_qeacp_web_file}")
endforeach()

unset(_qeacp_web_file)
unset(_qeacp_web_page_files)
