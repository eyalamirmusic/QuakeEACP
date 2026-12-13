/*
===========================================================================
Copyright (C) 1999-2005 Id Software, Inc.

This file is part of Quake III Arena source code.

Quake III Arena source code is free software; you can redistribute it
and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation; either version 2 of the License,
or (at your option) any later version.

Quake III Arena source code is distributed in the hope that it will be
useful, but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with Quake III Arena source code; if not, write to the Free Software
Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301  USA
===========================================================================
*/
/*
** tr_rhi.h -- the render hardware interface of renderergl2.
**
** Every GPU call made by renderergl2 goes through the functions below.
** The GL implementation is tr_rhi_gl.c (state, frame, textures, geometry,
** targets, readback, init), tr_glsl_gl.c (programs and uniforms),
** tr_rhi_gl_dsa.c (the EXT_direct_state_access emulation and the bind
** caches) and tr_extensions.c (extension loading into glRefConfig).
**
** The interface is modelled on what gl2 does, not on a generic RHI:
**
** - Objects are still named by the GLuint handles stored in image_t,
**   vao_t, FBO_t and shaderProgram_t. Another backend treats them as
**   opaque handles into its own tables.
** - Formats, texture targets, filter modes and blit masks use GL's enum
**   values as the vocabulary (image_t.internalFormat already stores them);
**   another backend maps them to its own formats.
** - Pipeline state is set piecewise (RHI_SetState, RHI_SetCull,
**   RHI_SetPolygonOffset, RHI_SetColorMask, RHI_SetDepthRange,
**   RHI_SetDepthClamp) exactly where gl2 sets it today. A backend with
**   pipeline objects records these into a pipeline key and resolves the
**   key at the next draw (plan.md section 4).
** - Uniforms keep their CPU-side cache in shaderProgram_t.uniformBuffer;
**   GLSL_SetUniform* update the cache and then call RHI_ProgramUniform*,
**   which in GL flush immediately and in a pipeline backend are no-ops,
**   the cache being copied out at draw time.
** - Render targets are bound with RHI_BindFramebuffer and cleared with
**   RHI_Clear where gl2 does it; a pass-based backend opens a pass on bind
**   and turns a clear right after it into the pass's load op.
** - Textures and their sampler state are set separately
**   (RHI_TextureImage2D/SubImage2D vs RHI_SetTexture{Filter,Wrap,...}).
*/

#ifndef TR_RHI_H
#define TR_RHI_H

#include "tr_rhi_window.h"

/*
====================================================================

INIT AND CAPABILITIES

RHI_InitCapabilities fills glRefConfig (and the GL limits in glConfig);
the rest of the renderer reads capabilities only from there.

====================================================================
*/

// after GLimp_Init: load extensions, fill glRefConfig and the driver limits
void		RHI_InitCapabilities( void );

// major version of the OpenGL ES context, 0 on desktop GL
int			RHI_GLESMajorVersion( void );

// put the device into the state the backend caches assume
void		RHI_SetDefaultState( void );

// 0 if no error is pending, otherwise the backend's error code
int			RHI_GetError( void );

// report a pending error (GL_CheckErrors)
void		RHI_CheckErrors( char *file, int line );

// gfxinfo / gfxmeminfo helpers
void		RHI_PrintExtensions( void );
qboolean	RHI_HasCompiledVertexArrays( void );
void		RHI_PrintMemInfo( void );

/*
====================================================================

FRAME, CLEARS, VIEWPORT, SCISSOR

====================================================================
*/

#define RHI_CLEAR_COLOR		0x1
#define RHI_CLEAR_DEPTH		0x2
#define RHI_CLEAR_STENCIL	0x4

void		RHI_SetClearColor( float r, float g, float b, float a );
void		RHI_Clear( int clearBits );		// RHI_CLEAR_*
void		RHI_SetViewport( int x, int y, int width, int height );
void		RHI_SetScissor( int x, int y, int width, int height );

// select the default framebuffer's draw buffer; buffer is a GL buffer
// name (GL_BACK, GL_FRONT, GL_BACK_LEFT, GL_BACK_RIGHT), as stored in
// drawBufferCommand_t
void		RHI_SetDrawBuffer( int buffer );

// block until the GPU is idle (r_finish, cinematics, RB_ShowImages)
void		RHI_Finish( void );

/*
====================================================================

PIPELINE STATE

====================================================================
*/

// GLS_* bits (blend, depth func/test/mask, polygon mode); ATEST_* bits are
// shader state in gl2 and ignored here
void		RHI_SetState( unsigned long stateBits );

// CT_* cull type, with glState.faceCulling as the cache
void		RHI_SetCull( int cullType );

// polygon offset for decal stages (factor/units come from r_offset*)
void		RHI_SetPolygonOffset( qboolean enable );

void		RHI_SetColorMask( qboolean r, qboolean g, qboolean b, qboolean a );
void		RHI_SetDepthRange( double zNear, double zFar );
void		RHI_SetDepthClamp( qboolean enable );

// r_measureOverdraw: stencil test that counts fragments
void		RHI_SetOverdrawStencil( qboolean enable );

/*
====================================================================

TEXTURES AND SAMPLERS

target is GL_TEXTURE_2D, GL_TEXTURE_CUBE_MAP or a cube face; formats are
GL internal/pixel formats.

====================================================================
*/

void		RHI_CreateTexture( GLuint *texture );
void		RHI_DeleteTexture( GLuint *texture );

void		RHI_TextureImage2D( GLuint texture, GLenum target, int level, GLint internalFormat,
				int width, int height, GLenum dataFormat, GLenum dataType, const void *data );
void		RHI_TextureSubImage2D( GLuint texture, GLenum target, int level, int x, int y,
				int width, int height, GLenum dataFormat, GLenum dataType, const void *data );
void		RHI_CompressedTextureSubImage2D( GLuint texture, GLenum target, int level, int x, int y,
				int width, int height, GLenum format, int size, const void *data );
void		RHI_GenerateMipmaps( GLuint texture, GLenum target );

// copy a rectangle of the current framebuffer into a texture
void		RHI_CopyFramebufferToTexture( GLuint texture, GLenum target, int level,
				int dstX, int dstY, int srcX, int srcY, int width, int height );

// sampler state
void		RHI_SetTextureFilter( GLuint texture, GLenum target, int minFilter, int magFilter );
void		RHI_SetTextureWrap( GLuint texture, GLenum target, int wrapMode );		// s and t
void		RHI_SetTextureWrapR( GLuint texture, GLenum target, int wrapMode );		// r (cube maps)
void		RHI_SetTextureAnisotropy( GLuint texture, GLenum target, int anisotropy );
void		RHI_SetTextureDepthLuminance( GLuint texture, GLenum target );	// pre-GL3 depth sampling fix
void		RHI_SetTextureCompare( GLuint texture, GLenum target );		// shadow sampler, LEQUAL

// bind a texture to a TB_* slot; returns 1 if the binding changed
int			RHI_BindTexture( int tmu, GLenum target, GLuint texture );
void		RHI_BindNullTextures( void );

/*
====================================================================

GEOMETRY

A vao_t holds one vertex and one index buffer plus the attribute layout
(vao->attribs). Buffer updates go to the buffers of the bound vao, or to
the buffer last bound with RHI_BindBuffer.

====================================================================
*/

#define RHI_BUFFER_VERTEX	0
#define RHI_BUFFER_INDEX	1

// create the vao's buffers (and vertex array object) with initial data
void		RHI_CreateVao( vao_t *vao, const void *vertexes, int vertexesSize,
				const void *indexes, int indexesSize, vaoUsage_t usage );
void		RHI_DeleteVao( vao_t *vao );

// make vao current (R_BindVao / R_BindNullVao do the caching)
void		RHI_BindVao( vao_t *vao );
void		RHI_BindNullVao( void );

// apply vao->attribs (Vao_SetVertexPointers)
void		RHI_SetVertexLayout( vao_t *vao );

// point one attribute at the bound vertex buffer, offset by extraOffset
// bytes (vertex animation frames)
void		RHI_SetVertexAttrib( int attribIndex, const vaoAttrib_t *vAtb, int extraOffset );
void		RHI_EnableVertexAttrib( int attribIndex, qboolean enable );

void		RHI_BindBuffer( int type, GLuint buffer );				// RHI_BUFFER_*
void		RHI_OrphanBuffer( int type, int size );					// discard contents
void		RHI_UpdateBuffer( int type, int offset, int size, const void *data );

// draw triangles from the bound index buffer; indexSize is 2 or 4
void		RHI_DrawIndexed( int numIndexes, int firstIndex, int indexSize );

/*
====================================================================

PROGRAMS AND UNIFORMS (tr_glsl_gl.c)

====================================================================
*/

// compile and link program from vertex/fragment source (fpCode may be
// NULL); program->name must be set. Returns 0 on failure.
int			RHI_CreateProgram( shaderProgram_t *program, int attribs, const char *vpCode, const char *fpCode );
void		RHI_DeleteProgram( shaderProgram_t *program );
int			RHI_GetUniformLocation( shaderProgram_t *program, const char *name );
void		RHI_ShowProgramUniforms( shaderProgram_t *program );

// make program current; returns 1 if the binding changed
int			RHI_BindProgram( GLuint program );
void		RHI_BindNullProgram( void );

// flush one uniform from the CPU cache; location is program->uniforms[n]
void		RHI_ProgramUniform1i( shaderProgram_t *program, int location, int value );
void		RHI_ProgramUniform1f( shaderProgram_t *program, int location, float value );
void		RHI_ProgramUniform2f( shaderProgram_t *program, int location, float v0, float v1 );
void		RHI_ProgramUniform3f( shaderProgram_t *program, int location, float v0, float v1, float v2 );
void		RHI_ProgramUniform4f( shaderProgram_t *program, int location, float v0, float v1, float v2, float v3 );
void		RHI_ProgramUniform1fv( shaderProgram_t *program, int location, int count, const float *v );
void		RHI_ProgramUniformMatrix4fv( shaderProgram_t *program, int location, int count, const float *m );

/*
====================================================================

RENDER TARGETS

====================================================================
*/

void		RHI_CreateFramebuffer( FBO_t *fbo );
void		RHI_DeleteFramebuffer( FBO_t *fbo );
qboolean	RHI_CheckFramebuffer( const FBO_t *fbo );

// add a renderbuffer of format (color at index, depth, stencil or packed)
void		RHI_FramebufferCreateBuffer( FBO_t *fbo, int format, int index, int multisample );

// attach image (cube face cubemapside if it is a cube map) at attachment
void		RHI_FramebufferAttachImage( FBO_t *fbo, image_t *image, GLenum attachment, GLuint cubemapside );

// bind fbo (NULL is the window); FBO_Bind does the caching
void		RHI_BindFramebuffer( FBO_t *fbo );

// copy box src -> box dst (x0,y0,x1,y1, bottom-left origin) with resolve/scale;
// buffers is a mask of GL_{COLOR,DEPTH}_BUFFER_BIT, filter GL_NEAREST/GL_LINEAR.
// Leaves the window bound.
void		RHI_BlitFramebuffer( const FBO_t *src, ivec4_t srcBox, const FBO_t *dst, ivec4_t dstBox, int buffers, int filter );

int			RHI_GetMaxSamples( void );

/*
====================================================================

READBACK AND QUERIES

Rows come back bottom-up, padded to RHI_GetPackAlignment().

====================================================================
*/

int			RHI_GetPackAlignment( void );
void		RHI_ReadPixels( int x, int y, int width, int height, GLenum format, GLenum type, void *data );

void		RHI_CreateQueries( int count, GLuint *queries );
void		RHI_DeleteQueries( int count, GLuint *queries );
void		RHI_BeginOcclusionQuery( GLuint query );
void		RHI_EndOcclusionQuery( void );
qboolean	RHI_QueryResultAvailable( GLuint query );
GLuint		RHI_GetQueryResult( GLuint query );

// The flares' visibility test, all of one view's at once: whether the depth
// buffer at each window point (GL window coordinates, xy[2 * i], xy[2 * i + 1])
// holds depths[i] or more, i.e. a probe at that depth would pass a LEQUAL test.
// A backend that answers with occlusion queries does it here and returns
// qtrue; qfalse means the caller reads the depth back itself (GL).
qboolean	RHI_TestDepths( int count, const int *xy, const float *depths, qboolean *visible );

/*
====================================================================

DEBUG DRAWING

GL-only helpers for debug visualisation. A backend without them leaves
RHI_DEBUG_DRAW undefined and the callers compile them out: the build of
such a backend defines RHI_NO_DEBUG_DRAW (the eacp one does).

====================================================================
*/

#ifndef RHI_NO_DEBUG_DRAW
#define RHI_DEBUG_DRAW
#endif

#ifdef RHI_DEBUG_DRAW
// r_showNormals: draw numVerts/2 lines from a temporary buffer, preserving
// the current program, vao, array buffer and depth mask
void		RHI_DebugDrawLines( const float *lineVertices, int numVerts );
#endif

#endif // TR_RHI_H
