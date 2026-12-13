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
** tr_rhi_eacp.c -- the eacp implementation of tr_rhi.h, C half (Phase 5a)
**
** The engine side of the eacp backend: everything here sees tr_local.h and
** speaks GL's vocabulary, and everything it hands on goes through
** tr_eacp_bridge.h to tr_rhi_eacp.cpp, which owns the GPU objects.
**
** What 5a covers - the 2D path (console, menus, fonts, cinematics):
**
**   - textures: RGBA8 only, converted here from the GL source/internal
**     format pair; mip levels as the engine uploads them (it builds them on
**     the CPU: glRefConfig.framebufferObject is off). Compressed and cube
**     textures are not, and stay undefined.
**   - buffers: a CPU copy of every vao's vertex and index buffer. A draw
**     gathers the vertices its indices reach into qeacpVertex_t and streams
**     them - cheap for 2D, and correct for any vao layout; 5b puts static
**     geometry on the GPU once.
**   - programs: the generic and texturecolor families, recognised by
**     address in tr.genericShader[] / tr.textureColorShader. Their uniforms
**     are read at draw time straight out of the program's own uniform cache
**     (shaderProgram_t::uniformBuffer), which is why every uniform name gets
**     a location: the cache then holds every value the engine set.
**     Unlit, unanimated lightall (what CollapseStagesToGLSL makes of a
**     script shader's colormap stages: the console, menu backgrounds) is
**     drawn as generic, which is what it computes. Draws with any other
**     program are counted and skipped.
**   - no FBOs, no HDR, no post-processing, no occlusion queries: the
**     capabilities say so, and the renderer takes its non-FBO paths.
*/
#include <stdlib.h>

#include "../tr_local.h"
#include "tr_eacp_bridge.h"

// The bridge's copies of the GLS_* bits must be tr_local.h's.
#define QEACP_CHECK( name, cond ) typedef char qeacp_check_##name[( cond ) ? 1 : -1]
QEACP_CHECK( srcblend, QEACP_GLS_SRCBLEND_BITS == GLS_SRCBLEND_BITS );
QEACP_CHECK( dstblend, QEACP_GLS_DSTBLEND_BITS == GLS_DSTBLEND_BITS );
QEACP_CHECK( depthmask, QEACP_GLS_DEPTHMASK_TRUE == GLS_DEPTHMASK_TRUE );
QEACP_CHECK( polymode, QEACP_GLS_POLYMODE_LINE == GLS_POLYMODE_LINE );
QEACP_CHECK( depthtest, QEACP_GLS_DEPTHTEST_DISABLE == GLS_DEPTHTEST_DISABLE );
QEACP_CHECK( depthequal, QEACP_GLS_DEPTHFUNC_EQUAL == GLS_DEPTHFUNC_EQUAL );
QEACP_CHECK( depthgreater, QEACP_GLS_DEPTHFUNC_GREATER == GLS_DEPTHFUNC_GREATER );

/*
====================================================================

STATE

====================================================================
*/

#define QEACP_MAX_TEXTURES	8192
#define QEACP_MAX_BUFFERS	( MAX_VAOS * 2 + 2 )
#define QEACP_MAX_PROGRAMS	4096
#define QEACP_MAX_TMUS		16

typedef struct {
	qboolean	used;
	qboolean	defined;		// QEacpR_TextureDefine has run for this size
	int			width, height;	// level 0, as allocated
	int			levels;
	GLint		internalFormat;
	qboolean	cube;
	qboolean	linear;
	qboolean	repeat;
} eacpTexture_t;

typedef struct {
	byte		*data;
	int			size;
} eacpBuffer_t;

static struct {
	eacpTexture_t	textures[QEACP_MAX_TEXTURES];
	int				textureHint;

	eacpBuffer_t	buffers[QEACP_MAX_BUFFERS];
	int				bufferHint;
	GLuint			boundBuffer[2];		// RHI_BUFFER_VERTEX / RHI_BUFFER_INDEX
	vao_t			*vao;

	shaderProgram_t	*programs[QEACP_MAX_PROGRAMS];
	int				programHint;
	GLuint			program;

	GLuint			boundTextures[QEACP_MAX_TMUS];

	float			clearColor[4];
	int				cull;				// QEACP_CULL_*
	qboolean		polygonOffset;
	int				colorMask;

	// draw scratch
	qeacpVertex_t	*vertices;
	int				maxVertices;
	uint32_t		*indices;
	int				maxIndices;
	byte			*pixels;
	int				maxPixels;

	int				skippedDraws;
	cvar_t			*logDraws;			// r_eacpLogDraws: frames left to log every draw of
	qboolean		warnedCompressed;
	qboolean		warnedCube;
} eacp;

/*
====================================================================

INIT AND CAPABILITIES

====================================================================
*/

void RHI_InitCapabilities( void )
{
	if ( !QEacpR_Init() )
		ri.Error( ERR_FATAL, "RHI_InitCapabilities: eacp has no GPU device" );

	glConfig.textureEnvAddAvailable = qtrue;
	glConfig.maxTextureSize = QEacpR_MaxTextureSize();
	glConfig.numTextureUnits = QEACP_MAX_TMUS;
	glConfig.textureCompression = TC_NONE;

	// What the backend does not do (yet), said the way tr_extensions.c says
	// a driver lacks it, so the renderer takes the paths that need none of it:
	// no FBOs means no HDR, post-processing, sun shadows, cubemaps or SSAO,
	// and mips built on the CPU; no GPU vertex animation or skinning means
	// the CPU paths for md3 frames and IQM.
	Com_Memset( &glRefConfig, 0, sizeof( glRefConfig ) );

	glRefConfig.glslMajorVersion = 1;
	glRefConfig.glslMinorVersion = 30;
	glRefConfig.glslMaxAnimatedBones = 0;
	glRefConfig.maxVertexAttribs = ATTR_INDEX_COUNT;
	glRefConfig.vertexArrayObject = qtrue;		// each vao keeps its own layout
	glRefConfig.vaoCacheGlIndexType = GL_UNSIGNED_INT;
	glRefConfig.vaoCacheGlIndexSize = sizeof( unsigned int );
	glRefConfig.memInfo = MI_NONE;

	// r_hdr and friends would otherwise ask for float lightmaps on load
	ri.Cvar_Set( "r_hdr", "0" );
	ri.Cvar_Set( "r_postProcess", "0" );
	ri.Cvar_Set( "r_ext_framebuffer_multisample", "0" );

	eacp.logDraws = ri.Cvar_Get( "r_eacpLogDraws", "0", CVAR_TEMP );
	ri.Cvar_SetDescription( eacp.logDraws, "Log every draw of the next N frames to the console (eacp backend)" );
}

// GLimp_EndFrame: one frame fewer to log
void RHI_EacpEndFrame( void )
{
	if ( eacp.logDraws && eacp.logDraws->integer > 0 )
		ri.Cvar_Set( "r_eacpLogDraws", va( "%d", eacp.logDraws->integer - 1 ) );
}

int RHI_GLESMajorVersion( void )
{
	return 0;
}

void RHI_SetDefaultState( void )
{
	int i;

	for ( i = 0; i < QEACP_MAX_TMUS; i++ )
		eacp.boundTextures[i] = 0;

	GL_TextureMode( r_textureMode->string );

	glState.glStateBits = GLS_DEPTHTEST_DISABLE | GLS_DEPTHMASK_TRUE;
	glState.storedGlState = 0;
	glState.faceCulling = CT_TWO_SIDED;
	glState.faceCullFront = qtrue;

	eacp.program = 0;
	eacp.vao = NULL;
	eacp.boundBuffer[RHI_BUFFER_VERTEX] = 0;
	eacp.boundBuffer[RHI_BUFFER_INDEX] = 0;
	glState.currentVao = NULL;
	glState.vertexAttribsEnabled = 0;

	eacp.cull = QEACP_CULL_NONE;
	eacp.polygonOffset = qfalse;
	eacp.colorMask = 0xf;

	eacp.clearColor[0] = eacp.clearColor[1] = eacp.clearColor[2] = 0.0f;
	eacp.clearColor[3] = 1.0f;

	QEacpR_SetDepthRange( 0.0f, 1.0f );
}

int RHI_GetError( void )
{
	return 0;
}

void RHI_CheckErrors( char *file, int line )
{
}

void RHI_PrintExtensions( void )
{
	ri.Printf( PRINT_ALL, "GL_EXTENSIONS: none (eacp)\n" );
}

qboolean RHI_HasCompiledVertexArrays( void )
{
	return qfalse;
}

void RHI_PrintMemInfo( void )
{
	int draws, pipelines;

	QEacpR_GetStats( &draws, &pipelines );
	ri.Printf( PRINT_ALL, "eacp: %d draws, %d pipelines built, %d draws skipped (unsupported program)\n",
		draws, pipelines, eacp.skippedDraws );
}

/*
====================================================================

FRAME, CLEARS, VIEWPORT, SCISSOR

====================================================================
*/

void RHI_SetClearColor( float r, float g, float b, float a )
{
	eacp.clearColor[0] = r;
	eacp.clearColor[1] = g;
	eacp.clearColor[2] = b;
	eacp.clearColor[3] = a;
}

void RHI_Clear( int clearBits )
{
	int color = ( clearBits & RHI_CLEAR_COLOR ) != 0;
	int depth = ( clearBits & RHI_CLEAR_DEPTH ) != 0;

	// stencil: the frame target has none (r_measureOverdraw is GL's only user)
	if ( color || depth )
		QEacpR_Clear( color, depth, eacp.clearColor, 1.0f );
}

void RHI_SetViewport( int x, int y, int width, int height )
{
	QEacpR_SetViewport( x, y, width, height );
}

void RHI_SetScissor( int x, int y, int width, int height )
{
	QEacpR_SetScissor( x, y, width, height );
}

void RHI_SetDrawBuffer( int buffer )
{
	// one target; GL_FRONT/GL_BACK mean nothing to eacp
}

void RHI_Finish( void )
{
	QEacpR_Submit();
}

/*
====================================================================

PIPELINE STATE

All of it is recorded here and resolved into a pipeline per draw (the C++
half's cache): GL's state machine becomes the draw's key.

====================================================================
*/

void RHI_SetCull( int cullType )
{
	if ( glState.faceCulling == cullType )
		return;

	// GL culls GL_FRONT for CT_FRONT_SIDED (RHI_SetCull in tr_rhi_gl.c); the
	// winding eacp calls front is GL's (counter-clockwise in clip space), so the
	// mapping is one to one.
	if ( cullType == CT_TWO_SIDED )
		eacp.cull = QEACP_CULL_NONE;
	else if ( cullType == CT_FRONT_SIDED )
		eacp.cull = QEACP_CULL_FRONT;
	else
		eacp.cull = QEACP_CULL_BACK;

	glState.faceCullFront = ( cullType == CT_FRONT_SIDED );
	glState.faceCulling = cullType;
}

void RHI_SetState( unsigned long stateBits )
{
	glState.glStateBits = stateBits;
}

void RHI_SetPolygonOffset( qboolean enable )
{
	eacp.polygonOffset = enable;
}

void RHI_SetColorMask( qboolean r, qboolean g, qboolean b, qboolean a )
{
	eacp.colorMask = ( r ? 1 : 0 ) | ( g ? 2 : 0 ) | ( b ? 4 : 0 ) | ( a ? 8 : 0 );
}

void RHI_SetDepthRange( double zNear, double zFar )
{
	QEacpR_SetDepthRange( (float)zNear, (float)zFar );
}

void RHI_SetDepthClamp( qboolean enable )
{
	// only the FBO shadow paths ask
}

void RHI_SetOverdrawStencil( qboolean enable )
{
	// no stencil plane (r_measureOverdraw)
}

/*
====================================================================

TEXTURES AND SAMPLERS

====================================================================
*/

static eacpTexture_t *EacpTexture( GLuint texture )
{
	if ( texture == 0 || texture >= QEACP_MAX_TEXTURES || !eacp.textures[texture].used )
		return NULL;

	return &eacp.textures[texture];
}

void RHI_CreateTexture( GLuint *texture )
{
	int i;

	for ( i = 0; i < QEACP_MAX_TEXTURES - 1; i++ )
	{
		int slot = 1 + ( eacp.textureHint + i ) % ( QEACP_MAX_TEXTURES - 1 );

		if ( !eacp.textures[slot].used )
		{
			Com_Memset( &eacp.textures[slot], 0, sizeof( eacp.textures[slot] ) );
			eacp.textures[slot].used = qtrue;
			eacp.textures[slot].linear = qtrue;
			eacp.textures[slot].repeat = qtrue;
			eacp.textureHint = slot;
			*texture = slot;
			return;
		}
	}

	ri.Error( ERR_DROP, "RHI_CreateTexture: out of eacp texture slots" );
}

void RHI_DeleteTexture( GLuint *texture )
{
	eacpTexture_t *t = EacpTexture( *texture );
	int i;

	if ( t )
	{
		QEacpR_TextureDelete( *texture );
		Com_Memset( t, 0, sizeof( *t ) );
	}

	for ( i = 0; i < QEACP_MAX_TMUS; i++ )
		if ( eacp.boundTextures[i] == *texture )
			eacp.boundTextures[i] = 0;

	*texture = 0;
}

// the eacp texture exists at the size and level count allocated so far
static void EacpTextureEnsure( GLuint texture, eacpTexture_t *t )
{
	if ( !t->defined && t->width > 0 && t->height > 0 )
	{
		QEacpR_TextureDefine( texture, t->width, t->height, t->levels );
		t->defined = qtrue;
	}
}

static byte *EacpScratchPixels( int bytes )
{
	if ( bytes > eacp.maxPixels )
	{
		free( eacp.pixels );
		eacp.maxPixels = bytes + bytes / 2;
		eacp.pixels = malloc( eacp.maxPixels );

		if ( !eacp.pixels )
			ri.Error( ERR_FATAL, "eacp: out of memory for a %d byte upload", bytes );
	}

	return eacp.pixels;
}

/*
** EacpConvertPixels
**
** What glTexSubImage2D does with a source format and an internal format,
** into RGBA8: the source's components are read (1 to 4 of them, bytes or
** shorts), then the internal format decides what reaches the texture -
** RGB formats sample alpha 1, luminance formats replicate red, alpha formats
** sample black. Everything the engine uploads is GL_RGBA bytes except the
** cinematic's GL_RGB and the HDR lightmaps' shorts.
*/
static const byte *EacpConvertPixels( GLint internalFormat, GLenum dataFormat, GLenum dataType,
	int width, int height, const void *data )
{
	const int count = width * height;
	int components, componentBytes, i;
	const byte *src = data;
	byte *dst;

	switch ( dataFormat )
	{
		case GL_RED:
		case GL_ALPHA:
		case GL_LUMINANCE:
			components = 1;
			break;
		case GL_LUMINANCE_ALPHA:
		case GL_RG:
			components = 2;
			break;
		case GL_RGB:
			components = 3;
			break;
		default:
			components = 4;
			break;
	}

	componentBytes = ( dataType == GL_UNSIGNED_SHORT ) ? 2 : 1;

	dst = EacpScratchPixels( count * 4 );

	for ( i = 0; i < count; i++ )
	{
		byte c[4] = { 0, 0, 0, 255 };
		int k;

		for ( k = 0; k < components; k++ )
		{
			// a short's high byte (little-endian: the second)
			c[k] = componentBytes == 2 ? src[( i * components + k ) * 2 + 1] : src[i * components + k];
		}

		if ( dataFormat == GL_ALPHA )
		{
			c[3] = c[0];
			c[0] = c[1] = c[2] = 0;
		}
		else if ( dataFormat == GL_LUMINANCE || dataFormat == GL_LUMINANCE_ALPHA )
		{
			if ( dataFormat == GL_LUMINANCE_ALPHA )
				c[3] = c[1];

			c[1] = c[2] = c[0];
		}

		switch ( internalFormat )
		{
			case GL_RGB:
			case GL_RGB8:
			case GL_RGB5:
			case GL_RGB16:
			case GL_RGB16F_ARB:
			case GL_SRGB_EXT:
			case GL_SRGB8_EXT:
				c[3] = 255;
				break;

			case GL_LUMINANCE:
			case GL_LUMINANCE8:
			case GL_LUMINANCE16:
				c[1] = c[2] = c[0];
				c[3] = 255;
				break;

			case GL_LUMINANCE_ALPHA:
			case GL_LUMINANCE8_ALPHA8:
			case GL_LUMINANCE16_ALPHA16:
				c[1] = c[2] = c[0];
				break;

			case GL_ALPHA:
			case GL_ALPHA8:
			case GL_ALPHA16:
				c[0] = c[1] = c[2] = 0;
				break;

			default:
				break;
		}

		dst[i * 4 + 0] = c[0];
		dst[i * 4 + 1] = c[1];
		dst[i * 4 + 2] = c[2];
		dst[i * 4 + 3] = c[3];
	}

	return dst;
}

static qboolean EacpTextureTarget( eacpTexture_t *t, GLenum target )
{
	if ( target == GL_TEXTURE_2D )
		return qtrue;

	// cube maps (r_cubeMapping, the FBO-only cubemap passes) are 5b's
	t->cube = qtrue;

	if ( !eacp.warnedCube )
	{
		ri.Printf( PRINT_DEVELOPER, "eacp: cube map textures are not supported yet\n" );
		eacp.warnedCube = qtrue;
	}

	return qfalse;
}

void RHI_TextureImage2D( GLuint texture, GLenum target, int level, GLint internalFormat,
	int width, int height, GLenum dataFormat, GLenum dataType, const void *data )
{
	eacpTexture_t *t = EacpTexture( texture );

	if ( !t || !EacpTextureTarget( t, target ) )
		return;

	if ( level == 0 )
	{
		// a new allocation: the eacp texture follows at the first upload,
		// once every level has been allocated (R_CreateImage2 allocates the
		// whole chain first)
		if ( t->defined && ( t->width != width || t->height != height ) )
			t->defined = qfalse;

		if ( t->levels != 1 && t->defined )
			t->defined = qfalse;

		t->width = width;
		t->height = height;
		t->levels = 1;
		t->internalFormat = internalFormat;
	}
	else if ( level + 1 > t->levels )
	{
		t->levels = level + 1;
		t->defined = qfalse;
	}

	if ( data )
		RHI_TextureSubImage2D( texture, target, level, 0, 0, width, height, dataFormat, dataType, data );
}

void RHI_TextureSubImage2D( GLuint texture, GLenum target, int level, int x, int y,
	int width, int height, GLenum dataFormat, GLenum dataType, const void *data )
{
	eacpTexture_t *t = EacpTexture( texture );
	const byte *rgba;

	if ( !t || !data || width <= 0 || height <= 0 || !EacpTextureTarget( t, target ) )
		return;

	EacpTextureEnsure( texture, t );

	if ( !t->defined || level >= t->levels )
		return;

	rgba = EacpConvertPixels( t->internalFormat, dataFormat, dataType, width, height, data );
	QEacpR_TextureUpload( texture, level, x, y, width, height, rgba );
}

void RHI_CompressedTextureSubImage2D( GLuint texture, GLenum target, int level, int x, int y,
	int width, int height, GLenum format, int size, const void *data )
{
	// glRefConfig.textureCompression is TCR_NONE and glConfig's TC_NONE, so
	// only a DDS file reaches here (R_LoadDDS keeps its own format)
	if ( !eacp.warnedCompressed )
	{
		ri.Printf( PRINT_WARNING, "eacp: compressed texture format 0x%x is not supported yet\n", format );
		eacp.warnedCompressed = qtrue;
	}
}

void RHI_GenerateMipmaps( GLuint texture, GLenum target )
{
	// only with FBOs, which this backend reports none of
}

void RHI_CopyFramebufferToTexture( GLuint texture, GLenum target, int level,
	int dstX, int dstY, int srcX, int srcY, int width, int height )
{
	// the FBO depth copy and the projected shadows: 5b
}

void RHI_SetTextureFilter( GLuint texture, GLenum target, int minFilter, int magFilter )
{
	eacpTexture_t *t = EacpTexture( texture );

	if ( !t )
		return;

	// eacp's sampling is one filter for both directions and the mips
	// (trilinear when linear); GL_NEAREST magnification is what the engine
	// asks for when it wants texels unfiltered.
	t->linear = ( magFilter != GL_NEAREST );
}

void RHI_SetTextureWrap( GLuint texture, GLenum target, int wrapMode )
{
	eacpTexture_t *t = EacpTexture( texture );

	if ( t )
		t->repeat = ( wrapMode == GL_REPEAT );
}

void RHI_SetTextureWrapR( GLuint texture, GLenum target, int wrapMode )
{
}

void RHI_SetTextureAnisotropy( GLuint texture, GLenum target, int anisotropy )
{
}

void RHI_SetTextureDepthLuminance( GLuint texture, GLenum target )
{
}

void RHI_SetTextureCompare( GLuint texture, GLenum target )
{
}

int RHI_BindTexture( int tmu, GLenum target, GLuint texture )
{
	if ( tmu < 0 || tmu >= QEACP_MAX_TMUS || eacp.boundTextures[tmu] == texture )
		return 0;

	eacp.boundTextures[tmu] = texture;
	return 1;
}

void RHI_BindNullTextures( void )
{
	int i;

	for ( i = 0; i < QEACP_MAX_TMUS; i++ )
		eacp.boundTextures[i] = 0;
}

/*
====================================================================

GEOMETRY

Buffers are CPU memory (malloc, not the zone: a world's vaos are tens of
megabytes). The draw reads them through the vao's attribute layout.

====================================================================
*/

static GLuint EacpBufferCreate( const void *data, int size )
{
	int i;

	for ( i = 0; i < QEACP_MAX_BUFFERS - 1; i++ )
	{
		int slot = 1 + ( eacp.bufferHint + i ) % ( QEACP_MAX_BUFFERS - 1 );
		eacpBuffer_t *b = &eacp.buffers[slot];

		if ( !b->data )
		{
			b->size = size > 0 ? size : 1;
			b->data = calloc( 1, b->size );

			if ( !b->data )
				ri.Error( ERR_FATAL, "eacp: out of memory for a %d byte buffer", size );

			if ( data && size > 0 )
				Com_Memcpy( b->data, data, size );

			eacp.bufferHint = slot;
			return slot;
		}
	}

	ri.Error( ERR_DROP, "eacp: out of buffer slots" );
	return 0;
}

static eacpBuffer_t *EacpBuffer( GLuint buffer )
{
	if ( buffer == 0 || buffer >= QEACP_MAX_BUFFERS || !eacp.buffers[buffer].data )
		return NULL;

	return &eacp.buffers[buffer];
}

static void EacpBufferDelete( GLuint buffer )
{
	eacpBuffer_t *b = EacpBuffer( buffer );

	if ( b )
	{
		free( b->data );
		b->data = NULL;
		b->size = 0;
	}

	if ( eacp.boundBuffer[RHI_BUFFER_VERTEX] == buffer )
		eacp.boundBuffer[RHI_BUFFER_VERTEX] = 0;

	if ( eacp.boundBuffer[RHI_BUFFER_INDEX] == buffer )
		eacp.boundBuffer[RHI_BUFFER_INDEX] = 0;
}

void RHI_CreateVao( vao_t *vao, const void *vertexes, int vertexesSize,
	const void *indexes, int indexesSize, vaoUsage_t usage )
{
	vao->vertexesVBO = EacpBufferCreate( vertexes, vertexesSize );
	vao->indexesIBO = EacpBufferCreate( indexes, indexesSize );
	vao->vao = vao->vertexesVBO;

	// creating a vao binds it, as glBindVertexArray/glBindBuffer do in GL's
	RHI_BindVao( vao );
}

void RHI_DeleteVao( vao_t *vao )
{
	EacpBufferDelete( vao->vertexesVBO );
	EacpBufferDelete( vao->indexesIBO );

	if ( eacp.vao == vao )
		eacp.vao = NULL;

	vao->vertexesVBO = vao->indexesIBO = vao->vao = 0;
}

void RHI_BindVao( vao_t *vao )
{
	eacp.vao = vao;
	eacp.boundBuffer[RHI_BUFFER_VERTEX] = vao->vertexesVBO;
	eacp.boundBuffer[RHI_BUFFER_INDEX] = vao->indexesIBO;
}

void RHI_BindNullVao( void )
{
	eacp.vao = NULL;
	eacp.boundBuffer[RHI_BUFFER_VERTEX] = 0;
	eacp.boundBuffer[RHI_BUFFER_INDEX] = 0;
}

void RHI_SetVertexLayout( vao_t *vao )
{
	int attribIndex;

	// the layout itself is vao->attribs, read at draw time; what GL keeps
	// besides is tess's enabled mask (static vaos use attribs[].enabled)
	if ( vao != tess.vao )
		return;

	for ( attribIndex = 0; attribIndex < ATTR_INDEX_COUNT; attribIndex++ )
	{
		uint32_t attribBit = 1 << attribIndex;

		if ( vao->attribs[attribIndex].enabled )
			glState.vertexAttribsEnabled |= attribBit;
		else
			glState.vertexAttribsEnabled &= ~attribBit;
	}
}

void RHI_SetVertexAttrib( int attribIndex, const vaoAttrib_t *vAtb, int extraOffset )
{
	// only without vertex array objects, which this backend reports
}

void RHI_EnableVertexAttrib( int attribIndex, qboolean enable )
{
	// glState.vertexAttribsEnabled is kept by the caller (RB_UpdateTessVao)
}

void RHI_BindBuffer( int type, GLuint buffer )
{
	if ( type == RHI_BUFFER_VERTEX || type == RHI_BUFFER_INDEX )
		eacp.boundBuffer[type] = buffer;
}

void RHI_OrphanBuffer( int type, int size )
{
	eacpBuffer_t *b;

	if ( type != RHI_BUFFER_VERTEX && type != RHI_BUFFER_INDEX )
		return;

	b = EacpBuffer( eacp.boundBuffer[type] );

	// the contents are discarded; only the size matters
	if ( b && size > b->size )
	{
		byte *data = calloc( 1, size );

		if ( !data )
			ri.Error( ERR_FATAL, "eacp: out of memory for a %d byte buffer", size );

		free( b->data );
		b->data = data;
		b->size = size;
	}
}

void RHI_UpdateBuffer( int type, int offset, int size, const void *data )
{
	eacpBuffer_t *b;

	if ( type != RHI_BUFFER_VERTEX && type != RHI_BUFFER_INDEX )
		return;

	b = EacpBuffer( eacp.boundBuffer[type] );

	if ( !b || !data || offset < 0 || size <= 0 || offset + size > b->size )
		return;

	Com_Memcpy( b->data + offset, data, size );
}

/*
** EacpReadAttrib
**
** One attribute of one vertex, as the GL vertex puller reads it: count
** components of type, normalised or not, the rest from (0, 0, 0, 1).
*/
static void EacpReadAttrib( const eacpBuffer_t *b, const vaoAttrib_t *a, int vertex, float out[4] )
{
	const int offset = a->offset + vertex * a->stride;
	const byte *p;
	int k;

	out[0] = out[1] = out[2] = 0.0f;
	out[3] = 1.0f;

	if ( offset < 0 || offset + a->count * 4 > b->size )
		return;

	p = b->data + offset;

	for ( k = 0; k < a->count && k < 4; k++ )
	{
		switch ( a->type )
		{
			case GL_FLOAT:
				out[k] = ( (const float *)p )[k];
				break;
			case GL_SHORT:
			{
				const short v = ( (const short *)p )[k];
				out[k] = a->normalized ? MAX( v / 32767.0f, -1.0f ) : (float)v;
				break;
			}
			case GL_UNSIGNED_SHORT:
			{
				const unsigned short v = ( (const unsigned short *)p )[k];
				out[k] = a->normalized ? v / 65535.0f : (float)v;
				break;
			}
			case GL_BYTE:
			{
				const signed char v = ( (const signed char *)p )[k];
				out[k] = a->normalized ? MAX( v / 127.0f, -1.0f ) : (float)v;
				break;
			}
			case GL_UNSIGNED_BYTE:
			{
				const byte v = p[k];
				out[k] = a->normalized ? v / 255.0f : (float)v;
				break;
			}
			default:
				break;
		}
	}
}

static qboolean EacpAttribEnabled( const vao_t *vao, int attribIndex )
{
	if ( vao == tess.vao )
		return ( glState.vertexAttribsEnabled & ( 1 << attribIndex ) ) != 0;

	return vao->attribs[attribIndex].enabled != 0;
}

static void EacpReserve( int numVertices, int numIndices )
{
	if ( numVertices > eacp.maxVertices )
	{
		free( eacp.vertices );
		eacp.maxVertices = numVertices + numVertices / 2;
		eacp.vertices = malloc( sizeof( *eacp.vertices ) * eacp.maxVertices );

		if ( !eacp.vertices )
			ri.Error( ERR_FATAL, "eacp: out of memory for a draw's %d vertices", numVertices );
	}

	if ( numIndices > eacp.maxIndices )
	{
		free( eacp.indices );
		eacp.maxIndices = numIndices + numIndices / 2;
		eacp.indices = malloc( sizeof( *eacp.indices ) * eacp.maxIndices );

		if ( !eacp.indices )
			ri.Error( ERR_FATAL, "eacp: out of memory for a draw's %d indices", numIndices );
	}
}

/*
** EacpGather
**
** The draw's indices, rebased to the lowest vertex they reach, and the
** vertices from there to the highest, in qeacpVertex_t. Returns the vertex
** count, 0 if there is nothing (or nothing valid) to draw.
**
** lerp is the vertex-animation programs' u_VertexLerp: position and normal
** are mixed toward attr_Position2 / attr_Normal2 by it, the arithmetic
** USE_VERTEX_ANIMATION adds to the GLSL (0 for anything not animated,
** which includes every 2D draw: lightall marks every entity's draw as
** animated, the 2D entity's too).
*/
static int EacpGather( const vao_t *vao, int numIndexes, int firstIndex, int indexSize, float lerp )
{
	const eacpBuffer_t *vb = EacpBuffer( vao->vertexesVBO );
	const eacpBuffer_t *ib = EacpBuffer( vao->indexesIBO );
	uint32_t minIndex = 0xffffffffu, maxIndex = 0;
	int i, numVertices;
	float v[4];
	qboolean enabled[ATTR_INDEX_COUNT];

	if ( !vb || !ib || numIndexes <= 0 || firstIndex < 0
		|| ( firstIndex + numIndexes ) * indexSize > ib->size )
		return 0;

	EacpReserve( 0, numIndexes );

	for ( i = 0; i < numIndexes; i++ )
	{
		const byte *p = ib->data + ( firstIndex + i ) * indexSize;
		uint32_t index = indexSize == 2 ? *(const unsigned short *)p : *(const uint32_t *)p;

		eacp.indices[i] = index;
		minIndex = MIN( minIndex, index );
		maxIndex = MAX( maxIndex, index );
	}

	numVertices = (int)( maxIndex - minIndex ) + 1;

	EacpReserve( numVertices, 0 );

	for ( i = 0; i < numIndexes; i++ )
		eacp.indices[i] -= minIndex;

	for ( i = 0; i < ATTR_INDEX_COUNT; i++ )
		enabled[i] = EacpAttribEnabled( vao, i );

	for ( i = 0; i < numVertices; i++ )
	{
		qeacpVertex_t *out = &eacp.vertices[i];
		const int vertex = (int)minIndex + i;

		Com_Memset( out, 0, sizeof( *out ) );
		out->color[3] = 1.0f;

		if ( enabled[ATTR_INDEX_POSITION] )
		{
			EacpReadAttrib( vb, &vao->attribs[ATTR_INDEX_POSITION], vertex, v );
			VectorCopy( v, out->xyz );

			if ( lerp != 0.0f && enabled[ATTR_INDEX_POSITION2] )
			{
				EacpReadAttrib( vb, &vao->attribs[ATTR_INDEX_POSITION2], vertex, v );
				out->xyz[0] += ( v[0] - out->xyz[0] ) * lerp;
				out->xyz[1] += ( v[1] - out->xyz[1] ) * lerp;
				out->xyz[2] += ( v[2] - out->xyz[2] ) * lerp;
			}
		}

		if ( enabled[ATTR_INDEX_TEXCOORD] )
		{
			EacpReadAttrib( vb, &vao->attribs[ATTR_INDEX_TEXCOORD], vertex, v );
			out->st0[0] = v[0];
			out->st0[1] = v[1];
		}

		if ( enabled[ATTR_INDEX_LIGHTCOORD] )
		{
			EacpReadAttrib( vb, &vao->attribs[ATTR_INDEX_LIGHTCOORD], vertex, v );
			out->st1[0] = v[0];
			out->st1[1] = v[1];
		}

		if ( enabled[ATTR_INDEX_COLOR] )
			EacpReadAttrib( vb, &vao->attribs[ATTR_INDEX_COLOR], vertex, out->color );

		if ( enabled[ATTR_INDEX_NORMAL] )
		{
			EacpReadAttrib( vb, &vao->attribs[ATTR_INDEX_NORMAL], vertex, v );
			VectorCopy( v, out->normal );

			if ( lerp != 0.0f && enabled[ATTR_INDEX_NORMAL2] )
			{
				EacpReadAttrib( vb, &vao->attribs[ATTR_INDEX_NORMAL2], vertex, v );
				out->normal[0] += ( v[0] - out->normal[0] ) * lerp;
				out->normal[1] += ( v[1] - out->normal[1] ) * lerp;
				out->normal[2] += ( v[2] - out->normal[2] ) * lerp;
			}
		}
	}

	return numVertices;
}

static const float *EacpUniform( const shaderProgram_t *sp, int uniform )
{
	return (const float *)( sp->uniformBuffer + sp->uniformBufferOffsets[uniform] );
}

static int EacpUniformInt( const shaderProgram_t *sp, int uniform )
{
	return *(const GLint *)( sp->uniformBuffer + sp->uniformBufferOffsets[uniform] );
}

static void EacpCopy4( float out[4], const float *in, int count, float w )
{
	int k;

	for ( k = 0; k < 4; k++ )
		out[k] = k < count ? in[k] : ( k == 3 ? w : 0.0f );
}

void RHI_DrawIndexed( int numIndexes, int firstIndex, int indexSize )
{
	shaderProgram_t *sp = ( eacp.program && eacp.program < QEACP_MAX_PROGRAMS ) ? eacp.programs[eacp.program] : NULL;
	eacpTexture_t *t;
	qeacpDraw_t draw;
	int numVertices, k;
	float lerp = 0.0f;

	if ( !sp || !eacp.vao || !sp->uniformBuffer )
	{
		if ( eacp.logDraws && eacp.logDraws->integer > 0 )
			ri.Printf( PRINT_ALL, "eacp draw: dropped (program %u %s, vao %p)\n",
				eacp.program, sp ? sp->name : "none", (void *)eacp.vao );
		return;
	}

	if ( eacp.logDraws && eacp.logDraws->integer > 0 )
		ri.Printf( PRINT_ALL, "eacp draw: %s, shader %s\n", sp->name, tess.shader ? tess.shader->name : "?" );

	Com_Memset( &draw, 0, sizeof( draw ) );

	if ( ( sp >= tr.genericShader && sp < tr.genericShader + GENERICDEF_COUNT )
		|| ( sp >= tr.lightallShader && sp < tr.lightallShader + LIGHTDEF_COUNT ) )
	{
		qboolean tcGenAndMod;

		if ( sp >= tr.genericShader && sp < tr.genericShader + GENERICDEF_COUNT )
		{
			const int defs = (int)( sp - tr.genericShader );

			// skinning: the bone matrices are not in the cache (no bones, 5b)
			if ( defs & GENERICDEF_USE_BONE_ANIMATION )
			{
				eacp.skippedDraws++;
				return;
			}

			if ( defs & GENERICDEF_USE_VERTEX_ANIMATION )
				lerp = *EacpUniform( sp, UNIFORM_VERTEXLERP );

			tcGenAndMod = ( defs & GENERICDEF_USE_TCGEN_AND_TCMOD ) != 0;
		}
		else
		{
			const int defs = (int)( sp - tr.lightallShader );

			// lightall with no light type is generic without RGBAGEN:
			// CollapseStagesToGLSL makes every colormap stage of a shader
			// script lightall (the console, the menu backgrounds), and
			// lightall_fp's colour is then diffuse * var_Color. Lit and
			// skinned variants are the world's and the models' (5b).
			if ( defs & ( LIGHTDEF_LIGHTTYPE_MASK | LIGHTDEF_ENTITY_BONE_ANIMATION
				| LIGHTDEF_USE_PARALLAXMAP | LIGHTDEF_USE_SHADOWMAP ) )
			{
				eacp.skippedDraws++;
				return;
			}

			// every draw of an entity other than the world, the 2D one too
			if ( defs & LIGHTDEF_ENTITY_VERTEX_ANIMATION )
				lerp = *EacpUniform( sp, UNIFORM_VERTEXLERP );

			tcGenAndMod = ( defs & LIGHTDEF_USE_TCGEN_AND_TCMOD ) != 0;
		}

		draw.program = QEACP_PROGRAM_GENERIC;

		EacpCopy4( draw.baseColor, EacpUniform( sp, UNIFORM_BASECOLOR ), 4, 0.0f );
		EacpCopy4( draw.vertColor, EacpUniform( sp, UNIFORM_VERTCOLOR ), 4, 0.0f );

		if ( tcGenAndMod )
		{
			const int tcGen = EacpUniformInt( sp, UNIFORM_TCGEN0 );

			for ( k = 0; k < 8; k++ )
				EacpCopy4( draw.texMatrix[k], EacpUniform( sp, UNIFORM_DIFFUSETEXMATRIX0 + k ), 4, 0.0f );

			draw.tcGen[0] = 1.0f;
			draw.tcGen[1] = tcGen == TCGEN_LIGHTMAP ? 1.0f : 0.0f;
			draw.tcGen[2] = tcGen == TCGEN_ENVIRONMENT_MAPPED ? 1.0f : 0.0f;
			draw.tcGen[3] = tcGen == TCGEN_VECTOR ? 1.0f : 0.0f;

			EacpCopy4( draw.tcGenVector0, EacpUniform( sp, UNIFORM_TCGEN0VECTOR0 ), 3, 0.0f );
			EacpCopy4( draw.tcGenVector1, EacpUniform( sp, UNIFORM_TCGEN0VECTOR1 ), 3, 0.0f );
			EacpCopy4( draw.localViewOrigin, EacpUniform( sp, UNIFORM_LOCALVIEWORIGIN ), 3, 0.0f );
		}
		else
		{
			// the identity, which ModTexCoords is when nothing is set: the
			// program without USE_TCMOD reads attr_TexCoord0 as it is
			for ( k = 0; k < 8; k++ )
			{
				draw.texMatrix[k][0] = ( k & 1 ) ? 0.0f : 1.0f;
				draw.texMatrix[k][1] = ( k & 1 ) ? 1.0f : 0.0f;
			}

			draw.tcGen[0] = 1.0f;
		}

		// generic_fp.glsl's u_AlphaTest as one linear test: the fragment is
		// discarded when alpha * x + y < 0
		switch ( EacpUniformInt( sp, UNIFORM_ALPHATEST ) )
		{
			case 1:		// alpha == 0
				draw.alphaTest[0] = 1.0f;
				draw.alphaTest[1] = -1e-9f;
				break;
			case 2:		// alpha >= 0.5
				draw.alphaTest[0] = -1.0f;
				draw.alphaTest[1] = 0.5f - 1e-7f;
				break;
			case 3:		// alpha < 0.5
				draw.alphaTest[0] = 1.0f;
				draw.alphaTest[1] = -0.5f;
				break;
			default:
				draw.alphaTest[0] = 0.0f;
				draw.alphaTest[1] = 1.0f;
				break;
		}
	}
	else if ( sp == &tr.textureColorShader )
	{
		draw.program = QEACP_PROGRAM_TEXTURECOLOR;
		EacpCopy4( draw.color, EacpUniform( sp, UNIFORM_COLOR ), 4, 0.0f );
	}
	else
	{
		eacp.skippedDraws++;
		return;
	}

	// GL's clip z is [-w, w] and eacp's [0, w]: z' = (z + w) / 2, on the
	// matrix's third row (column-major: element c * 4 + 2)
	Com_Memcpy( draw.mvp, EacpUniform( sp, UNIFORM_MODELVIEWPROJECTIONMATRIX ), sizeof( draw.mvp ) );

	for ( k = 0; k < 4; k++ )
		draw.mvp[k * 4 + 2] = 0.5f * ( draw.mvp[k * 4 + 2] + draw.mvp[k * 4 + 3] );

	draw.texture = eacp.boundTextures[TB_DIFFUSEMAP];
	t = EacpTexture( draw.texture );

	if ( t && t->defined )
		draw.sampling = ( t->linear ? QEACP_SAMPLING_LINEAR : 0 ) | ( t->repeat ? QEACP_SAMPLING_REPEAT : 0 );
	else
		draw.texture = 0;

	draw.stateBits = glState.glStateBits & ~GLS_ATEST_BITS;
	draw.cull = eacp.cull;
	draw.polygonOffset = eacp.polygonOffset;
	draw.offsetFactor = r_offsetFactor->value;
	draw.offsetUnits = r_offsetUnits->value;
	draw.colorMask = eacp.colorMask;

	numVertices = EacpGather( eacp.vao, numIndexes, firstIndex, indexSize, lerp );

	if ( !numVertices )
		return;

	draw.vertices = eacp.vertices;
	draw.numVertices = numVertices;
	draw.indices = eacp.indices;
	draw.numIndices = numIndexes;

	if ( eacp.logDraws && eacp.logDraws->integer > 0 )
	{
		const qeacpVertex_t *v0 = &draw.vertices[0];

		ri.Printf( PRINT_ALL, "eacp draw: prog %d defs %d tex %u (%dx%d) samp %d bits 0x%x cull %d idx %d vtx %d "
			"v0 (%g %g %g) st (%g %g) col (%g %g %g %g) base (%g %g %g %g) vert (%g %g %g %g) tm0 (%g %g %g %g) tm1 (%g %g %g %g) at (%g %g)\n",
			draw.program, sp >= tr.lightallShader && sp < tr.lightallShader + LIGHTDEF_COUNT ? (int)( sp - tr.lightallShader )
				: draw.program == QEACP_PROGRAM_GENERIC ? (int)( sp - tr.genericShader ) : -1,
			draw.texture, t ? t->width : 0, t ? t->height : 0, draw.sampling, draw.stateBits, draw.cull,
			numIndexes, numVertices, v0->xyz[0], v0->xyz[1], v0->xyz[2], v0->st0[0], v0->st0[1],
			v0->color[0], v0->color[1], v0->color[2], v0->color[3],
			draw.baseColor[0], draw.baseColor[1], draw.baseColor[2], draw.baseColor[3],
			draw.vertColor[0], draw.vertColor[1], draw.vertColor[2], draw.vertColor[3],
			draw.texMatrix[0][0], draw.texMatrix[0][1], draw.texMatrix[0][2], draw.texMatrix[0][3],
			draw.texMatrix[1][0], draw.texMatrix[1][1], draw.texMatrix[1][2], draw.texMatrix[1][3],
			draw.alphaTest[0], draw.alphaTest[1] );
	}

	QEacpR_Draw( &draw );
}

/*
====================================================================

PROGRAMS AND UNIFORMS

A program is a slot holding its shaderProgram_t; the GLSL text is not
compiled (the eacp programs are EDSL, tr_rhi_eacp_shaders.h). Every uniform
gets location 0 so the engine's cache (GLSL_SetUniform*) keeps every value,
and the draw reads the cache.

====================================================================
*/

int RHI_CreateProgram( shaderProgram_t *program, int attribs, const char *vpCode, const char *fpCode )
{
	int i;

	for ( i = 0; i < QEACP_MAX_PROGRAMS - 1; i++ )
	{
		int slot = 1 + ( eacp.programHint + i ) % ( QEACP_MAX_PROGRAMS - 1 );

		if ( !eacp.programs[slot] )
		{
			eacp.programs[slot] = program;
			eacp.programHint = slot;
			program->program = slot;
			program->attribs = attribs;
			return 1;
		}
	}

	ri.Printf( PRINT_ALL, "eacp: out of program slots for \"%s\"\n", program->name );
	return 0;
}

void RHI_DeleteProgram( shaderProgram_t *program )
{
	if ( program->program && program->program < QEACP_MAX_PROGRAMS
		&& eacp.programs[program->program] == program )
		eacp.programs[program->program] = NULL;

	if ( eacp.program == program->program )
		eacp.program = 0;
}

int RHI_GetUniformLocation( shaderProgram_t *program, const char *name )
{
	return 0;
}

void RHI_ShowProgramUniforms( shaderProgram_t *program )
{
}

int RHI_BindProgram( GLuint program )
{
	if ( eacp.program == program )
		return 0;

	eacp.program = program;
	return 1;
}

void RHI_BindNullProgram( void )
{
	eacp.program = 0;
}

void RHI_ProgramUniform1i( shaderProgram_t *program, int location, int value ) {}
void RHI_ProgramUniform1f( shaderProgram_t *program, int location, float value ) {}
void RHI_ProgramUniform2f( shaderProgram_t *program, int location, float v0, float v1 ) {}
void RHI_ProgramUniform3f( shaderProgram_t *program, int location, float v0, float v1, float v2 ) {}
void RHI_ProgramUniform4f( shaderProgram_t *program, int location, float v0, float v1, float v2, float v3 ) {}
void RHI_ProgramUniform1fv( shaderProgram_t *program, int location, int count, const float *v ) {}
void RHI_ProgramUniformMatrix4fv( shaderProgram_t *program, int location, int count, const float *m ) {}

/*
====================================================================

RENDER TARGETS

glRefConfig.framebufferObject is off, so FBO_Init creates none and nothing
below is reached; they answer as GL would for a framebuffer that is there.

====================================================================
*/

void RHI_CreateFramebuffer( FBO_t *fbo ) {}
void RHI_DeleteFramebuffer( FBO_t *fbo ) {}
qboolean RHI_CheckFramebuffer( const FBO_t *fbo ) { return qtrue; }
void RHI_FramebufferCreateBuffer( FBO_t *fbo, int format, int index, int multisample ) {}
void RHI_FramebufferAttachImage( FBO_t *fbo, image_t *image, GLenum attachment, GLuint cubemapside ) {}
void RHI_BindFramebuffer( FBO_t *fbo ) {}
void RHI_BlitFramebuffer( const FBO_t *src, ivec4_t srcBox, const FBO_t *dst, ivec4_t dstBox, int buffers, int filter ) {}
int RHI_GetMaxSamples( void ) { return 0; }

/*
====================================================================

READBACK AND QUERIES

====================================================================
*/

int RHI_GetPackAlignment( void )
{
	return 1;
}

void RHI_ReadPixels( int x, int y, int width, int height, GLenum format, GLenum type, void *data )
{
	const int count = width * height;
	byte *rgba, *out = data;
	int i;

	if ( width <= 0 || height <= 0 || !data )
		return;

	if ( type != GL_UNSIGNED_BYTE || ( format != GL_RGB && format != GL_RGBA ) )
	{
		// depth (flares), stencil (r_measureOverdraw): neither plane is readable
		if ( format == GL_DEPTH_COMPONENT && type == GL_FLOAT )
		{
			for ( i = 0; i < count; i++ )
				( (float *)data )[i] = 1.0f;
		}
		else
		{
			Com_Memset( data, 0, count );
		}
		return;
	}

	rgba = EacpScratchPixels( count * 4 );

	if ( !QEacpR_ReadPixels( x, y, width, height, rgba ) )
		Com_Memset( rgba, 0, count * 4 );

	if ( format == GL_RGBA )
	{
		Com_Memcpy( out, rgba, count * 4 );
		return;
	}

	for ( i = 0; i < count; i++ )
	{
		out[i * 3 + 0] = rgba[i * 4 + 0];
		out[i * 3 + 1] = rgba[i * 4 + 1];
		out[i * 3 + 2] = rgba[i * 4 + 2];
	}
}

void RHI_CreateQueries( int count, GLuint *queries )
{
	Com_Memset( queries, 0, sizeof( *queries ) * count );
}

void RHI_DeleteQueries( int count, GLuint *queries ) {}
void RHI_BeginOcclusionQuery( GLuint query ) {}
void RHI_EndOcclusionQuery( void ) {}
qboolean RHI_QueryResultAvailable( GLuint query ) { return qtrue; }
GLuint RHI_GetQueryResult( GLuint query ) { return 1; }
