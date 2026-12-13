# renderergl2 on eacp, for ioquake3-eacp (Phase 5a): the renderer's C with
# its eacp RHI (code/renderergl2/eacp/) in place of the GL one, linked into the
# eacp client - never a DLL, for the reason eacp_client.cmake gives.
#
# Self-contained on purpose: renderer_gl2.cmake builds the SDL client's
# renderer DLL and is skipped when there is no SDL client, while this is
# needed whenever there is an eacp one. The GLSL is still stringified (into a
# directory of its own) because tr_glsl.c assembles every program's text and
# keys its permutations off it, though the eacp RHI compiles none of it.
#
# Defines, for the caller (eacp_client.cmake):
#   QEACP_RENDERER_GL2_TARGET   object library with the renderer's C
#   QEACP_RENDERER_GL2_CXX      the C++ half, for the app target
#   QEACP_RENDERER_GL2_LIBRARIES

include_guard(GLOBAL)

include(renderer_common)

set(QEACP_RENDERER_GL2_C_SOURCES
    ${SOURCE_DIR}/renderergl2/tr_animation.c
    ${SOURCE_DIR}/renderergl2/tr_backend.c
    ${SOURCE_DIR}/renderergl2/tr_bsp.c
    ${SOURCE_DIR}/renderergl2/tr_cmds.c
    ${SOURCE_DIR}/renderergl2/tr_curve.c
    ${SOURCE_DIR}/renderergl2/tr_extramath.c
    ${SOURCE_DIR}/renderergl2/tr_fbo.c
    ${SOURCE_DIR}/renderergl2/tr_flares.c
    ${SOURCE_DIR}/renderergl2/tr_glsl.c
    ${SOURCE_DIR}/renderergl2/tr_image.c
    ${SOURCE_DIR}/renderergl2/tr_image_dds.c
    ${SOURCE_DIR}/renderergl2/tr_init.c
    ${SOURCE_DIR}/renderergl2/tr_light.c
    ${SOURCE_DIR}/renderergl2/tr_main.c
    ${SOURCE_DIR}/renderergl2/tr_marks.c
    ${SOURCE_DIR}/renderergl2/tr_mesh.c
    ${SOURCE_DIR}/renderergl2/tr_model.c
    ${SOURCE_DIR}/renderergl2/tr_model_iqm.c
    ${SOURCE_DIR}/renderergl2/tr_postprocess.c
    ${SOURCE_DIR}/renderergl2/tr_scene.c
    ${SOURCE_DIR}/renderergl2/tr_shade.c
    ${SOURCE_DIR}/renderergl2/tr_shade_calc.c
    ${SOURCE_DIR}/renderergl2/tr_shader.c
    ${SOURCE_DIR}/renderergl2/tr_shadows.c
    ${SOURCE_DIR}/renderergl2/tr_sky.c
    ${SOURCE_DIR}/renderergl2/tr_surface.c
    ${SOURCE_DIR}/renderergl2/tr_vbo.c
    ${SOURCE_DIR}/renderergl2/tr_world.c
    # the eacp RHI's C half and the window (what tr_rhi_gl*.c, tr_glsl_gl.c,
    # tr_extensions.c and sdl_glimp.c/sdl_gamma.c are to the SDL build)
    ${SOURCE_DIR}/renderergl2/eacp/tr_rhi_eacp.c
    ${SOURCE_DIR}/renderergl2/eacp/tr_glimp_eacp.c
    ${SOURCE_DIR}/renderergl2/eacp/tr_eacp_bridge.h
)

set(QEACP_RENDERER_GL2_CXX
    ${SOURCE_DIR}/renderergl2/eacp/tr_rhi_eacp.cpp
    ${SOURCE_DIR}/renderergl2/eacp/EacpShaders.h
    ${SOURCE_DIR}/renderergl2/eacp/EacpShaderStages.h
    ${SOURCE_DIR}/renderergl2/eacp/EacpPostShaders.h
    ${SOURCE_DIR}/renderergl2/eacp/EacpEffectShaders.h
    ${SOURCE_DIR}/renderergl2/eacp/EacpShaderAnimation.h
    ${SOURCE_DIR}/renderergl2/eacp/RendererEacp.h
    ${SOURCE_DIR}/renderergl2/eacp/tr_eacp_bridge.h
)

file(GLOB _qeacp_glsl ${SOURCE_DIR}/renderergl2/glsl/*.glsl)
set(_qeacp_shaders_dir ${CMAKE_BINARY_DIR}/shaders-eacp.dir)
file(MAKE_DIRECTORY ${_qeacp_shaders_dir})

set(_qeacp_shader_c_sources)
foreach(_shader IN LISTS _qeacp_glsl)
    get_filename_component(_name ${_shader} NAME_WE)
    set(_out ${_qeacp_shaders_dir}/${_name}.c)

    add_custom_command(
        OUTPUT ${_out}
        COMMAND ${CMAKE_COMMAND}
            -DINPUT_FILE=${_shader}
            -DOUTPUT_FILE=${_out}
            -DSHADER_NAME=${_name}
            -P ${CMAKE_SOURCE_DIR}/cmake/utils/stringify_shader.cmake
        DEPENDS ${_shader}
        COMMENT "Stringify shader shaders-eacp.dir/${_name}.c")

    list(APPEND _qeacp_shader_c_sources ${_out})
endforeach()

# GL's types and enums, which the renderer's C is written in (qgl.h includes
# SDL_opengl.h): header-only, from the SDL headers in the tree, whatever the
# SDL client is built against.
file(GLOB _qeacp_sdl_include ${SOURCE_DIR}/thirdparty/SDL2-*/include)
list(GET _qeacp_sdl_include 0 _qeacp_sdl_include)

set(QEACP_RENDERER_GL2_TARGET ${CLIENT_NAME}-eacp-renderer)
add_library(${QEACP_RENDERER_GL2_TARGET} OBJECT
    ${QEACP_RENDERER_GL2_C_SOURCES}
    ${RENDERER_COMMON_SOURCES}
    ${_qeacp_shader_c_sources}
    ${RENDERER_LIBRARY_SOURCES})

set(_qeacp_renderer_definitions ${RENDERER_DEFINITIONS})
list(REMOVE_ITEM _qeacp_renderer_definitions USE_RENDERER_DLOPEN)
list(APPEND _qeacp_renderer_definitions USE_INTERNAL_SDL_HEADERS RHI_NO_DEBUG_DRAW)
list(REMOVE_DUPLICATES _qeacp_renderer_definitions)

set(_qeacp_renderer_includes ${RENDERER_INCLUDE_DIRS})
if(SDL2_INCLUDE_DIRS)
    list(REMOVE_ITEM _qeacp_renderer_includes ${SDL2_INCLUDE_DIRS})
endif()

target_include_directories(${QEACP_RENDERER_GL2_TARGET} PRIVATE
    ${_qeacp_renderer_includes}
    ${_qeacp_sdl_include}
    ${SOURCE_DIR}/eacp
    ${SOURCE_DIR}/renderergl2)
target_compile_definitions(${QEACP_RENDERER_GL2_TARGET} PRIVATE ${_qeacp_renderer_definitions})
target_compile_options(${QEACP_RENDERER_GL2_TARGET} PRIVATE ${RENDERER_COMPILE_OPTIONS})

# What the GL renderers link, less SDL and OpenGL: when the SDL client is built
# too (QEACP_PLATFORM=BOTH), RENDERER_LIBRARIES carries SDL2 (sdl.cmake) and,
# on macOS, the OpenGL framework (macos.cmake). Left in, the eacp exe needed
# @executable_path/libSDL2-2.0.0.dylib, which its .app does not have.
set(QEACP_RENDERER_GL2_LIBRARIES ${RENDERER_LIBRARIES})
if(SDL2_LIBRARIES)
    list(REMOVE_ITEM QEACP_RENDERER_GL2_LIBRARIES ${SDL2_LIBRARIES})
endif()
list(REMOVE_ITEM QEACP_RENDERER_GL2_LIBRARIES "-framework OpenGL")
