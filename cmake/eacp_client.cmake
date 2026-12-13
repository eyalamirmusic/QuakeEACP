# ioquake3-eacp: the client on eacp (window, loop, input, GPU) and MakeASound
# (audio devices), built beside the SDL ioquake3 while the port is under way
# (QEACP_PLATFORM EACP or BOTH).
#
# Phase 0: a stub that opens an eacp window, clears it and quits when it is
# closed. It does not link the engine yet. When it does, the renderer is linked
# statically into this executable - never loaded as a DLL - because eacp is
# static C++ libraries with process-wide singletons (GPU::Device::shared()) that
# a renderer DLL would carry a second copy of. USE_RENDERER_DLOPEN stays a
# property of the SDL client only.
#
# The C++ in code/eacp/ sees the engine only through code/eacp/eacp_bridge.h
# (extern "C", narrow); no engine header is included into C++.

if(NOT BUILD_EACP_CLIENT)
    return()
endif()

include(utils/set_output_dirs)

set(EACP_CLIENT_BINARY ${CLIENT_NAME}-eacp)

set(EACP_CLIENT_SOURCES
    ${SOURCE_DIR}/eacp/Main.cpp
    ${SOURCE_DIR}/eacp/App.h
    ${SOURCE_DIR}/eacp/View.h
    ${SOURCE_DIR}/eacp/eacp_bridge.h
)

add_executable(${EACP_CLIENT_BINARY} ${EACP_CLIENT_SOURCES})

target_include_directories(${EACP_CLIENT_BINARY} PRIVATE ${SOURCE_DIR}/eacp)
target_link_libraries(${EACP_CLIENT_BINARY} PRIVATE eacp-gpu MakeASound)

if(WIN32)
    # Windows 10 and up, as eacp (a D3D12 library) is compiled for; and keep
    # <windows.h> from defining min/max or pulling in the rest of Win32 in the
    # same translation units as eacp's headers.
    target_compile_definitions(${EACP_CLIENT_BINARY} PRIVATE
        WINVER=0x0A00
        _WIN32_WINNT=0x0A00
        NOMINMAX
        WIN32_LEAN_AND_MEAN)
endif()

if(APPLE)
    set_target_properties(${EACP_CLIENT_BINARY} PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_BUNDLE_NAME ${EACP_CLIENT_BINARY}
        MACOSX_BUNDLE_GUI_IDENTIFIER ${MACOS_BUNDLE_ID}-eacp)
endif()

# eacp's own per-target defaults (warning level, Release LTO, bundle plist) and
# its GUI-subsystem helper (WIN32_EXECUTABLE + /ENTRY:mainCRTStartup, so a
# plain int main() runs without a console).
set_default_target_setting(${EACP_CLIENT_BINARY})
eacp_set_gui_subsystem(${EACP_CLIENT_BINARY})

set_output_dirs(${EACP_CLIENT_BINARY})

# Run-time DLLs next to the exe, as CLIENT_DEPLOY_LIBRARIES does for SDL2.dll:
# whatever shared libraries eacp or MakeASound bring in. Empty today (both are
# static); the command is skipped then.
if(WIN32)
    add_custom_command(TARGET ${EACP_CLIENT_BINARY} POST_BUILD
        COMMAND "$<$<BOOL:$<TARGET_RUNTIME_DLLS:${EACP_CLIENT_BINARY}>>:${CMAKE_COMMAND};-E;copy_if_different;$<TARGET_RUNTIME_DLLS:${EACP_CLIENT_BINARY}>;$<TARGET_FILE_DIR:${EACP_CLIENT_BINARY}>>"
        COMMAND_EXPAND_LISTS)
endif()
