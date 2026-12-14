# The software mixer's (client/snd_dma.c) sound device layer on MakeASound:
# code/eacp/snd_makeasound.cpp on MakeASound's DeviceManager. ioquake3-eacp
# always uses it; ioq3ded has no sound and never links MakeASound.
#
# Defines qeacp_snd_makeasound_library(), which cmake/eacp_client.cmake links
# through.

include_guard(GLOBAL)

# The MakeASound device layer as a static library of its own, created on the
# first call; its name goes to <out_var>.
#
# A library of its own rather than a source of the client, so MakeASound's
# (and eacp-core's) usage requirements - compile options such as
# /Zc:preprocessor, which MASM cannot parse - reach only that C++ file and not
# the engine's C and assembly; the client gets MakeASound at link time only.
# Call it after eacp and MakeASound have been added.
function(qeacp_snd_makeasound_library out_var)
    set(lib ${CLIENT_NAME}_snd_makeasound)
    set(${out_var} ${lib} PARENT_SCOPE)
    if(TARGET ${lib})
        return()
    endif()

    add_library(${lib} STATIC
        ${SOURCE_DIR}/eacp/snd_makeasound.cpp
        ${SOURCE_DIR}/eacp/snd_makeasound.h)
    target_link_libraries(${lib} PRIVATE MakeASound)

    if(USE_VOIP)
        target_compile_definitions(${lib} PRIVATE USE_VOIP)
    endif()
    if(USE_MUMBLE)
        target_compile_definitions(${lib} PRIVATE USE_MUMBLE)
    endif()

    # ioq3's warning flags are for its C (compilers/msvc.cmake); hold the one
    # C++ file to the same bar.
    if(MSVC)
        target_compile_options(${lib} PRIVATE /W4)
        target_compile_definitions(${lib} PRIVATE NOMINMAX)
    else()
        target_compile_options(${lib} PRIVATE -Wextra)
    endif()
endfunction()
