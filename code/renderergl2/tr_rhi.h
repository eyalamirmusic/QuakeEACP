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
** The implementation is the eacp one, renderergl2/eacp/tr_rhi_eacp.c and
** its C++ half (the GL one was removed with the SDL build).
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
**   GLSL_SetUniform* update the cache, which is copied out at draw time.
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

// put the device into the state the backend caches assume
void		RHI_SetDefaultState( void );

// gfxmeminfo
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

// What a compressed image (a DDS's blocks, compressed format `format`: faces
// of numMips levels each, one after the other) is created as: `format`, its
// blocks kept as they are, sampled as the file has them (a chain the backend
// cannot build, so the caller drops IMGFLAG_MIPMAP if wantMips and the file's
// chain is short, as upstream does); GL_RGBA8, the blocks decoded as they are
// uploaded (RHI_CompressedTextureSubImage2D into the RGBA8 texture), so a
// short chain is completed as an RGBA8 image's is (RHI_GenerateMipmaps); or
// 0, neither. wantMips: the image is mipmapped and the file's chain short.
GLenum		RHI_CompressedImageFormat( GLenum format, const void *data, int width, int height,
				int numMips, int faces, qboolean wantMips );

// copy a rectangle of the current framebuffer into a texture
void		RHI_CopyFramebufferToTexture( GLuint texture, GLenum target, int level,
				int dstX, int dstY, int srcX, int srcY, int width, int height );

// sampler state
void		RHI_SetTextureFilter( GLuint texture, GLenum target, int minFilter, int magFilter );
void		RHI_SetTextureWrap( GLuint texture, GLenum target, int wrapMode );		// s and t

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

void		RHI_BindBuffer( int type, GLuint buffer );				// RHI_BUFFER_*
void		RHI_OrphanBuffer( int type, int size );					// discard contents
void		RHI_UpdateBuffer( int type, int offset, int size, const void *data );

// draw triangles from the bound index buffer; indexSize is 2 or 4
void		RHI_DrawIndexed( int numIndexes, int firstIndex, int indexSize );

/*
====================================================================

PROGRAMS

A program is a slot the backend resolves at draw time (the eacp RHI picks
its EDSL shader by the shaderProgram_t's address); uniforms live in the
shaderProgram_t's CPU cache (GLSL_SetUniform*), which the backend reads then.

====================================================================
*/

// register program (program->name must be set). Returns 0 on failure.
int			RHI_CreateProgram( shaderProgram_t *program, int attribs );
void		RHI_DeleteProgram( shaderProgram_t *program );

// make program current; returns 1 if the binding changed
int			RHI_BindProgram( GLuint program );
void		RHI_BindNullProgram( void );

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

// The sample count a multisampled target asked for `requested` can have: GL
// takes any count up to RHI_GetMaxSamples, a backend may take fewer (WebGPU:
// 1 and 4). 0 for none.
int			RHI_GetSupportedSamples( int requested );

/*
====================================================================

READBACK AND QUERIES

Rows come back bottom-up and tightly packed.

====================================================================
*/

void		RHI_ReadPixels( int x, int y, int width, int height, GLenum format, GLenum type, void *data );

// Whether RHI_ReadPixels reads the GPU from where it is called (not in the
// Web's animation frame, where it gives zeros).
qboolean	RHI_SupportsReadback( void );

void		RHI_CreateQueries( int count, GLuint *queries );
void		RHI_DeleteQueries( int count, GLuint *queries );
void		RHI_BeginOcclusionQuery( GLuint query );
void		RHI_EndOcclusionQuery( void );
GLuint		RHI_GetQueryResult( GLuint query );

// The flares' visibility test, all of one view's at once: whether the depth
// buffer at each window point (GL window coordinates, xy[2 * i], xy[2 * i + 1])
// holds depths[i] or more, i.e. a probe at that depth would pass a LEQUAL test.
// A backend that answers with occlusion queries does it here and returns
// qtrue; qfalse means the caller reads the depth back itself (GL).
qboolean	RHI_TestDepths( int count, const int *xy, const float *depths, qboolean *visible );

// The same test kept on the GPU, for a backend that can neither read depth
// back nor count samples (WebGPU), or when r_flareGpuTest asks, with
// RB_TestFlare's fade: each flare slot (0 .. MAX_FLARES - 1) keeps its last
// answer and the fade's progress since that answer changed, advanced by
// steps[i] (r_flareFade times the seconds since the slot's last test) and
// started at startStep by a change; resets[i] starts a slot as a finished
// fade out. Flares drawn between RHI_SetFlareSlot(slot) and
// RHI_SetFlareSlot(-1) are scaled by their slot's intensity. qfalse when the
// backend cannot (tr_flares.c then uses RHI_TestDepths or the readback).
qboolean	RHI_TestFlaresOnGpu( int count, const int *slots, const int *xy, const float *depths,
				const float *steps, const qboolean *resets, float startStep );
void		RHI_SetFlareSlot( int slot );

#endif // TR_RHI_H
