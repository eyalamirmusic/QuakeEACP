# renderergl2 on eacp, for ioquake3-eacp (Phase 5a): the renderer's C with
# its eacp RHI (code/renderergl2/eacp/) in place of the GL one, linked into the
# eacp client - never a DLL, for the reason eacp_client.cmake gives.
#
# This is renderergl2's only build: there is no GL renderer, no GLSL and no GL
# header. The programs are the eacp RHI's EDSL shaders; the GL enums the
# renderer's C still uses as its vocabulary are in renderercommon/tr_gltypes.h.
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

set(QEACP_RENDERER_GL2_TARGET ${CLIENT_NAME}-eacp-renderer)
add_library(${QEACP_RENDERER_GL2_TARGET} OBJECT
    ${QEACP_RENDERER_GL2_C_SOURCES}
    ${RENDERER_COMMON_SOURCES}
    ${RENDERER_LIBRARY_SOURCES})

set(_qeacp_renderer_definitions ${RENDERER_DEFINITIONS})
list(REMOVE_DUPLICATES _qeacp_renderer_definitions)

target_include_directories(${QEACP_RENDERER_GL2_TARGET} PRIVATE
    ${RENDERER_INCLUDE_DIRS}
    ${SOURCE_DIR}/eacp
    ${SOURCE_DIR}/renderergl2)
target_compile_definitions(${QEACP_RENDERER_GL2_TARGET} PRIVATE ${_qeacp_renderer_definitions})
target_compile_options(${QEACP_RENDERER_GL2_TARGET} PRIVATE ${RENDERER_COMPILE_OPTIONS})

# jpeg, freetype (USE_FREETYPE) and the common libraries; no SDL, no OpenGL
set(QEACP_RENDERER_GL2_LIBRARIES ${RENDERER_LIBRARIES})
