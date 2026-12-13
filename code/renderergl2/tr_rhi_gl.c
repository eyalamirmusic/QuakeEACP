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
** tr_rhi_gl.c -- the OpenGL implementation of tr_rhi.h
**
** The bodies here are the GL code that used to sit inline in the renderer,
** moved over unchanged. Programs and uniforms are in tr_glsl_gl.c.
*/
#include "tr_local.h"
#include "tr_rhi_gl_dsa.h"

/*
====================================================================

INIT AND CAPABILITIES

====================================================================
*/

void R_PrintLongString( const char *string );	// tr_init.c

/*
** RHI_InitCapabilities (was the GL half of InitOpenGL)
*/
void RHI_InitCapabilities( void )
{
	GLint		temp;

	GLimp_InitExtraExtensions();

	glConfig.textureEnvAddAvailable = qtrue;

	// OpenGL driver constants
	qglGetIntegerv( GL_MAX_TEXTURE_SIZE, &temp );
	glConfig.maxTextureSize = temp;

	// stubbed or broken drivers may have reported 0...
	if ( glConfig.maxTextureSize <= 0 )
	{
		glConfig.maxTextureSize = 0;
	}

	qglGetIntegerv( GL_MAX_TEXTURE_IMAGE_UNITS, &temp );
	glConfig.numTextureUnits = temp;

	qglGetIntegerv( GL_MAX_VERTEX_ATTRIBS, &temp );
	glRefConfig.maxVertexAttribs = temp;

	// reserve 160 components for other uniforms
	if ( qglesMajorVersion ) {
		qglGetIntegerv( GL_MAX_VERTEX_UNIFORM_VECTORS, &temp );
		temp *= 4;
	} else {
		qglGetIntegerv( GL_MAX_VERTEX_UNIFORM_COMPONENTS, &temp );
	}
	glRefConfig.glslMaxAnimatedBones = Com_Clamp( 0, IQM_MAX_JOINTS, ( temp - 160 ) / 16 );
	if ( glRefConfig.glslMaxAnimatedBones < 12 ) {
		glRefConfig.glslMaxAnimatedBones = 0;
	}
}

int RHI_GLESMajorVersion( void )
{
	return qglesMajorVersion;
}

/*
** RHI_SetDefaultState (was GL_SetDefaultState)
*/
void RHI_SetDefaultState( void )
{
	qglClearDepth( 1.0f );

	qglCullFace(GL_FRONT);

	GL_BindNullTextures();

	if (glRefConfig.framebufferObject)
		GL_BindNullFramebuffers();

	GL_TextureMode( r_textureMode->string );

	//glShadeModel( GL_SMOOTH );
	qglDepthFunc( GL_LEQUAL );

	//
	// make sure our GL state vector is set correctly
	//
	glState.glStateBits = GLS_DEPTHTEST_DISABLE | GLS_DEPTHMASK_TRUE;
	glState.storedGlState = 0;
	glState.faceCulling = CT_TWO_SIDED;
	glState.faceCullFront = qtrue;

	GL_BindNullProgram();

	if (glRefConfig.vertexArrayObject)
		qglBindVertexArray(0);

	qglBindBuffer(GL_ARRAY_BUFFER, 0);
	qglBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
	glState.currentVao = NULL;
	glState.vertexAttribsEnabled = 0;

	qglPolygonMode (GL_FRONT_AND_BACK, GL_FILL);
	qglDepthMask( GL_TRUE );
	qglDisable( GL_DEPTH_TEST );
	qglEnable( GL_SCISSOR_TEST );
	qglDisable( GL_CULL_FACE );
	qglDisable( GL_BLEND );

	if (glRefConfig.seamlessCubeMap)
		qglEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);

	// GL_POLYGON_OFFSET_FILL will be glEnable()d when this is used
	qglPolygonOffset( r_offsetFactor->value, r_offsetUnits->value );

	qglClearColor( 0.0f, 0.0f, 0.0f, 1.0f );	// FIXME: get color of sky
}

int RHI_GetError( void )
{
	return qglGetError();
}

/*
** RHI_CheckErrors (was GL_CheckErrs)
*/
void RHI_CheckErrors( char *file, int line ) {
	int		err;
	char	s[64];

	err = qglGetError();
	if ( err == GL_NO_ERROR ) {
		return;
	}
	if ( r_ignoreGLErrors->integer ) {
		return;
	}
	switch( err ) {
		case GL_INVALID_ENUM:
			strcpy( s, "GL_INVALID_ENUM" );
			break;
		case GL_INVALID_VALUE:
			strcpy( s, "GL_INVALID_VALUE" );
			break;
		case GL_INVALID_OPERATION:
			strcpy( s, "GL_INVALID_OPERATION" );
			break;
		case GL_STACK_OVERFLOW:
			strcpy( s, "GL_STACK_OVERFLOW" );
			break;
		case GL_STACK_UNDERFLOW:
			strcpy( s, "GL_STACK_UNDERFLOW" );
			break;
		case GL_OUT_OF_MEMORY:
			strcpy( s, "GL_OUT_OF_MEMORY" );
			break;
		default:
			Com_sprintf( s, sizeof(s), "%i", err);
			break;
	}

	ri.Error( ERR_FATAL, "GL_CheckErrors: %s in %s at line %d", s , file, line);
}

/*
** RHI_PrintExtensions (was part of GfxInfo_f)
*/
void RHI_PrintExtensions( void )
{
	// glConfig.extensions_string is a limited length so get the full list directly
	if ( qglGetStringi )
	{
		GLint numExtensions;
		int i;

		qglGetIntegerv( GL_NUM_EXTENSIONS, &numExtensions );
		for ( i = 0; i < numExtensions; i++ )
		{
			ri.Printf( PRINT_ALL, "%s ", qglGetStringi( GL_EXTENSIONS, i ) );
		}
	}
	else
	{
		R_PrintLongString( (char *) qglGetString( GL_EXTENSIONS ) );
	}
}

qboolean RHI_HasCompiledVertexArrays( void )
{
	return qglLockArraysEXT != 0;
}

/*
** RHI_PrintMemInfo (was GfxMemInfo_f)
*/
void RHI_PrintMemInfo( void )
{
	switch (glRefConfig.memInfo)
	{
		case MI_NONE:
		{
			ri.Printf(PRINT_ALL, "No extension found for GPU memory info.\n");
		}
		break;
		case MI_NVX:
		{
			int value;

			qglGetIntegerv(GL_GPU_MEMORY_INFO_DEDICATED_VIDMEM_NVX, &value);
			ri.Printf(PRINT_ALL, "GPU_MEMORY_INFO_DEDICATED_VIDMEM_NVX: %ikb\n", value);

			qglGetIntegerv(GL_GPU_MEMORY_INFO_TOTAL_AVAILABLE_MEMORY_NVX, &value);
			ri.Printf(PRINT_ALL, "GPU_MEMORY_INFO_TOTAL_AVAILABLE_MEMORY_NVX: %ikb\n", value);

			qglGetIntegerv(GL_GPU_MEMORY_INFO_CURRENT_AVAILABLE_VIDMEM_NVX, &value);
			ri.Printf(PRINT_ALL, "GPU_MEMORY_INFO_CURRENT_AVAILABLE_VIDMEM_NVX: %ikb\n", value);

			qglGetIntegerv(GL_GPU_MEMORY_INFO_EVICTION_COUNT_NVX, &value);
			ri.Printf(PRINT_ALL, "GPU_MEMORY_INFO_EVICTION_COUNT_NVX: %i\n", value);

			qglGetIntegerv(GL_GPU_MEMORY_INFO_EVICTED_MEMORY_NVX, &value);
			ri.Printf(PRINT_ALL, "GPU_MEMORY_INFO_EVICTED_MEMORY_NVX: %ikb\n", value);
		}
		break;
		case MI_ATI:
		{
			// GL_ATI_meminfo
			int value[4];

			qglGetIntegerv(GL_VBO_FREE_MEMORY_ATI, &value[0]);
			ri.Printf(PRINT_ALL, "VBO_FREE_MEMORY_ATI: %ikb total %ikb largest aux: %ikb total %ikb largest\n", value[0], value[1], value[2], value[3]);

			qglGetIntegerv(GL_TEXTURE_FREE_MEMORY_ATI, &value[0]);
			ri.Printf(PRINT_ALL, "TEXTURE_FREE_MEMORY_ATI: %ikb total %ikb largest aux: %ikb total %ikb largest\n", value[0], value[1], value[2], value[3]);

			qglGetIntegerv(GL_RENDERBUFFER_FREE_MEMORY_ATI, &value[0]);
			ri.Printf(PRINT_ALL, "RENDERBUFFER_FREE_MEMORY_ATI: %ikb total %ikb largest aux: %ikb total %ikb largest\n", value[0], value[1], value[2], value[3]);
		}
		break;
	}
}

/*
====================================================================

FRAME, CLEARS, VIEWPORT, SCISSOR

====================================================================
*/

void RHI_SetClearColor( float r, float g, float b, float a )
{
	qglClearColor( r, g, b, a );
}

void RHI_Clear( int clearBits )
{
	GLbitfield mask = 0;

	if ( clearBits & RHI_CLEAR_COLOR )
		mask |= GL_COLOR_BUFFER_BIT;
	if ( clearBits & RHI_CLEAR_DEPTH )
		mask |= GL_DEPTH_BUFFER_BIT;
	if ( clearBits & RHI_CLEAR_STENCIL )
		mask |= GL_STENCIL_BUFFER_BIT;

	qglClear( mask );
}

void RHI_SetViewport( int x, int y, int width, int height )
{
	qglViewport( x, y, width, height );
}

void RHI_SetScissor( int x, int y, int width, int height )
{
	qglScissor( x, y, width, height );
}

void RHI_SetDrawBuffer( int buffer )
{
	qglDrawBuffer( buffer );
}

void RHI_Finish( void )
{
	qglFinish();
}

/*
====================================================================

PIPELINE STATE

====================================================================
*/

/*
** RHI_SetCull (was GL_Cull)
*/
void RHI_SetCull( int cullType ) {
	if ( glState.faceCulling == cullType ) {
		return;
	}

	if ( cullType == CT_TWO_SIDED )
	{
		qglDisable( GL_CULL_FACE );
	}
	else
	{
		qboolean cullFront = (cullType == CT_FRONT_SIDED);

		if ( glState.faceCulling == CT_TWO_SIDED )
			qglEnable( GL_CULL_FACE );

		if ( glState.faceCullFront != cullFront )
			qglCullFace( cullFront ? GL_FRONT : GL_BACK );

		glState.faceCullFront = cullFront;
	}

	glState.faceCulling = cullType;
}

/*
** RHI_SetState (was GL_State)
**
** This routine is responsible for setting the most commonly changed state
** in Q3.
*/
void RHI_SetState( unsigned long stateBits )
{
	unsigned long diff = stateBits ^ glState.glStateBits;

	if ( !diff )
	{
		return;
	}

	//
	// check depthFunc bits
	//
	if ( diff & GLS_DEPTHFUNC_BITS )
	{
		if ( stateBits & GLS_DEPTHFUNC_EQUAL )
		{
			qglDepthFunc( GL_EQUAL );
		}
		else if ( stateBits & GLS_DEPTHFUNC_GREATER)
		{
			qglDepthFunc( GL_GREATER );
		}
		else
		{
			qglDepthFunc( GL_LEQUAL );
		}
	}

	//
	// check blend bits
	//
	if ( diff & ( GLS_SRCBLEND_BITS | GLS_DSTBLEND_BITS ) )
	{
		uint32_t oldState = glState.glStateBits & ( GLS_SRCBLEND_BITS | GLS_DSTBLEND_BITS );
		uint32_t newState = stateBits & ( GLS_SRCBLEND_BITS | GLS_DSTBLEND_BITS );
		uint32_t storedState = glState.storedGlState & ( GLS_SRCBLEND_BITS | GLS_DSTBLEND_BITS );

		if (oldState == 0)
		{
			qglEnable( GL_BLEND );
		}
		else if (newState == 0)
		{
			qglDisable( GL_BLEND );
		}

		if (newState != 0 && storedState != newState)
		{
			GLenum srcFactor = GL_ONE, dstFactor = GL_ONE;

			glState.storedGlState &= ~( GLS_SRCBLEND_BITS | GLS_DSTBLEND_BITS );
			glState.storedGlState |= newState;

			switch ( stateBits & GLS_SRCBLEND_BITS )
			{
			case GLS_SRCBLEND_ZERO:
				srcFactor = GL_ZERO;
				break;
			case GLS_SRCBLEND_ONE:
				srcFactor = GL_ONE;
				break;
			case GLS_SRCBLEND_DST_COLOR:
				srcFactor = GL_DST_COLOR;
				break;
			case GLS_SRCBLEND_ONE_MINUS_DST_COLOR:
				srcFactor = GL_ONE_MINUS_DST_COLOR;
				break;
			case GLS_SRCBLEND_SRC_ALPHA:
				srcFactor = GL_SRC_ALPHA;
				break;
			case GLS_SRCBLEND_ONE_MINUS_SRC_ALPHA:
				srcFactor = GL_ONE_MINUS_SRC_ALPHA;
				break;
			case GLS_SRCBLEND_DST_ALPHA:
				srcFactor = GL_DST_ALPHA;
				break;
			case GLS_SRCBLEND_ONE_MINUS_DST_ALPHA:
				srcFactor = GL_ONE_MINUS_DST_ALPHA;
				break;
			case GLS_SRCBLEND_ALPHA_SATURATE:
				srcFactor = GL_SRC_ALPHA_SATURATE;
				break;
			default:
				ri.Error( ERR_DROP, "GL_State: invalid src blend state bits" );
				break;
			}

			switch ( stateBits & GLS_DSTBLEND_BITS )
			{
			case GLS_DSTBLEND_ZERO:
				dstFactor = GL_ZERO;
				break;
			case GLS_DSTBLEND_ONE:
				dstFactor = GL_ONE;
				break;
			case GLS_DSTBLEND_SRC_COLOR:
				dstFactor = GL_SRC_COLOR;
				break;
			case GLS_DSTBLEND_ONE_MINUS_SRC_COLOR:
				dstFactor = GL_ONE_MINUS_SRC_COLOR;
				break;
			case GLS_DSTBLEND_SRC_ALPHA:
				dstFactor = GL_SRC_ALPHA;
				break;
			case GLS_DSTBLEND_ONE_MINUS_SRC_ALPHA:
				dstFactor = GL_ONE_MINUS_SRC_ALPHA;
				break;
			case GLS_DSTBLEND_DST_ALPHA:
				dstFactor = GL_DST_ALPHA;
				break;
			case GLS_DSTBLEND_ONE_MINUS_DST_ALPHA:
				dstFactor = GL_ONE_MINUS_DST_ALPHA;
				break;
			default:
				ri.Error( ERR_DROP, "GL_State: invalid dst blend state bits" );
				break;
			}

			qglBlendFunc( srcFactor, dstFactor );
		}
	}

	//
	// check depthmask
	//
	if ( diff & GLS_DEPTHMASK_TRUE )
	{
		if ( stateBits & GLS_DEPTHMASK_TRUE )
		{
			qglDepthMask( GL_TRUE );
		}
		else
		{
			qglDepthMask( GL_FALSE );
		}
	}

	//
	// fill/line mode
	//
	if ( diff & GLS_POLYMODE_LINE )
	{
		if ( stateBits & GLS_POLYMODE_LINE )
		{
			qglPolygonMode( GL_FRONT_AND_BACK, GL_LINE );
		}
		else
		{
			qglPolygonMode( GL_FRONT_AND_BACK, GL_FILL );
		}
	}

	//
	// depthtest
	//
	if ( diff & GLS_DEPTHTEST_DISABLE )
	{
		if ( stateBits & GLS_DEPTHTEST_DISABLE )
		{
			qglDisable( GL_DEPTH_TEST );
		}
		else
		{
			qglEnable( GL_DEPTH_TEST );
		}
	}

	glState.glStateBits = stateBits;
}

void RHI_SetPolygonOffset( qboolean enable )
{
	if ( enable )
		qglEnable( GL_POLYGON_OFFSET_FILL );
	else
		qglDisable( GL_POLYGON_OFFSET_FILL );
}

void RHI_SetColorMask( qboolean r, qboolean g, qboolean b, qboolean a )
{
	qglColorMask( r, g, b, a );
}

void RHI_SetDepthRange( double zNear, double zFar )
{
	qglDepthRange( zNear, zFar );
}

void RHI_SetDepthClamp( qboolean enable )
{
	if ( enable )
		qglEnable(GL_DEPTH_CLAMP);
	else
		qglDisable(GL_DEPTH_CLAMP);
}

void RHI_SetOverdrawStencil( qboolean enable )
{
	if ( enable )
	{
		qglEnable( GL_STENCIL_TEST );
		qglStencilMask( ~0U );
		qglClearStencil( 0U );
		qglStencilFunc( GL_ALWAYS, 0U, ~0U );
		qglStencilOp( GL_KEEP, GL_INCR, GL_INCR );
	}
	else
	{
		qglDisable( GL_STENCIL_TEST );
	}
}

/*
====================================================================

TEXTURES AND SAMPLERS

====================================================================
*/

void RHI_CreateTexture( GLuint *texture )
{
	qglGenTextures(1, texture);
}

void RHI_DeleteTexture( GLuint *texture )
{
	qglDeleteTextures( 1, texture );
}

void RHI_TextureImage2D( GLuint texture, GLenum target, int level, GLint internalFormat,
	int width, int height, GLenum dataFormat, GLenum dataType, const void *data )
{
	qglTextureImage2DEXT(texture, target, level, internalFormat, width, height, 0, dataFormat, dataType, data);
}

void RHI_TextureSubImage2D( GLuint texture, GLenum target, int level, int x, int y,
	int width, int height, GLenum dataFormat, GLenum dataType, const void *data )
{
	qglTextureSubImage2DEXT(texture, target, level, x, y, width, height, dataFormat, dataType, data);
}

void RHI_CompressedTextureSubImage2D( GLuint texture, GLenum target, int level, int x, int y,
	int width, int height, GLenum format, int size, const void *data )
{
	qglCompressedTextureSubImage2DEXT(texture, target, level, x, y, width, height, format, size, data);
}

void RHI_GenerateMipmaps( GLuint texture, GLenum target )
{
	qglGenerateTextureMipmapEXT(texture, target);
}

void RHI_CopyFramebufferToTexture( GLuint texture, GLenum target, int level,
	int dstX, int dstY, int srcX, int srcY, int width, int height )
{
	qglCopyTextureSubImage2DEXT(texture, target, level, dstX, dstY, srcX, srcY, width, height);
}

void RHI_SetTextureFilter( GLuint texture, GLenum target, int minFilter, int magFilter )
{
	qglTextureParameterfEXT(texture, target, GL_TEXTURE_MIN_FILTER, minFilter);
	qglTextureParameterfEXT(texture, target, GL_TEXTURE_MAG_FILTER, magFilter);
}

void RHI_SetTextureWrap( GLuint texture, GLenum target, int wrapMode )
{
	qglTextureParameterfEXT(texture, target, GL_TEXTURE_WRAP_S, wrapMode);
	qglTextureParameterfEXT(texture, target, GL_TEXTURE_WRAP_T, wrapMode);
}

void RHI_SetTextureWrapR( GLuint texture, GLenum target, int wrapMode )
{
	qglTextureParameteriEXT(texture, target, GL_TEXTURE_WRAP_R, wrapMode);
}

void RHI_SetTextureAnisotropy( GLuint texture, GLenum target, int anisotropy )
{
	qglTextureParameteriEXT(texture, target, GL_TEXTURE_MAX_ANISOTROPY_EXT, anisotropy);
}

void RHI_SetTextureDepthLuminance( GLuint texture, GLenum target )
{
	qglTextureParameterfEXT(texture, target, GL_DEPTH_TEXTURE_MODE, GL_LUMINANCE);
}

void RHI_SetTextureCompare( GLuint texture, GLenum target )
{
	qglTextureParameterfEXT(texture, target, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_R_TO_TEXTURE);
	qglTextureParameterfEXT(texture, target, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
}

int RHI_BindTexture( int tmu, GLenum target, GLuint texture )
{
	return GL_BindMultiTexture(GL_TEXTURE0 + tmu, target, texture);
}

void RHI_BindNullTextures( void )
{
	GL_BindNullTextures();
}

/*
====================================================================

GEOMETRY

====================================================================
*/

static GLenum RHI_GL_BufferTarget( int type )
{
	return type == RHI_BUFFER_INDEX ? GL_ELEMENT_ARRAY_BUFFER : GL_ARRAY_BUFFER;
}

void RHI_CreateVao( vao_t *vao, const void *vertexes, int vertexesSize,
	const void *indexes, int indexesSize, vaoUsage_t usage )
{
	int glUsage = (usage == VAO_USAGE_DYNAMIC) ? GL_DYNAMIC_DRAW : GL_STATIC_DRAW;

	if (glRefConfig.vertexArrayObject)
	{
		qglGenVertexArrays(1, &vao->vao);
		qglBindVertexArray(vao->vao);
	}

	qglGenBuffers(1, &vao->vertexesVBO);

	qglBindBuffer(GL_ARRAY_BUFFER, vao->vertexesVBO);
	qglBufferData(GL_ARRAY_BUFFER, vertexesSize, vertexes, glUsage);

	qglGenBuffers(1, &vao->indexesIBO);

	qglBindBuffer(GL_ELEMENT_ARRAY_BUFFER, vao->indexesIBO);
	qglBufferData(GL_ELEMENT_ARRAY_BUFFER, indexesSize, indexes, glUsage);
}

void RHI_DeleteVao( vao_t *vao )
{
	if(vao->vao)
		qglDeleteVertexArrays(1, &vao->vao);

	if(vao->vertexesVBO)
	{
		qglDeleteBuffers(1, &vao->vertexesVBO);
	}

	if(vao->indexesIBO)
	{
		qglDeleteBuffers(1, &vao->indexesIBO);
	}
}

/*
** RHI_SetVertexLayout (was the body of Vao_SetVertexPointers)
*/
void RHI_SetVertexLayout( vao_t *vao )
{
	int attribIndex;

	// set vertex pointers
	for (attribIndex = 0; attribIndex < ATTR_INDEX_COUNT; attribIndex++)
	{
		uint32_t attribBit = 1 << attribIndex;
		vaoAttrib_t *vAtb = &vao->attribs[attribIndex];

		if (vAtb->enabled)
		{
			qglVertexAttribPointer(attribIndex, vAtb->count, vAtb->type, vAtb->normalized, vAtb->stride, BUFFER_OFFSET(vAtb->offset));
			if (glRefConfig.vertexArrayObject || !(glState.vertexAttribsEnabled & attribBit))
				qglEnableVertexAttribArray(attribIndex);

			if (!glRefConfig.vertexArrayObject || vao == tess.vao)
				glState.vertexAttribsEnabled |= attribBit;
		}
		else
		{
			// don't disable vertex attribs when using vertex array objects
			// Vao_SetVertexPointers is only called during init when using VAOs, and vertex attribs start disabled anyway
			if (!glRefConfig.vertexArrayObject && (glState.vertexAttribsEnabled & attribBit))
				qglDisableVertexAttribArray(attribIndex);

			if (!glRefConfig.vertexArrayObject || vao == tess.vao)
				glState.vertexAttribsEnabled &= ~attribBit;
		}
	}
}

/*
** RHI_BindVao (was the GL half of R_BindVao)
*/
void RHI_BindVao( vao_t *vao )
{
	if (glRefConfig.vertexArrayObject)
	{
		qglBindVertexArray(vao->vao);

		// Intel Graphics doesn't save GL_ELEMENT_ARRAY_BUFFER binding with VAO binding.
		if (glRefConfig.intelGraphics || vao == tess.vao)
			qglBindBuffer(GL_ELEMENT_ARRAY_BUFFER, vao->indexesIBO);

		// tess VAO always has buffers bound
		if (vao == tess.vao)
			qglBindBuffer(GL_ARRAY_BUFFER, vao->vertexesVBO);
	}
	else
	{
		qglBindBuffer(GL_ARRAY_BUFFER, vao->vertexesVBO);
		qglBindBuffer(GL_ELEMENT_ARRAY_BUFFER, vao->indexesIBO);

		// tess VAO doesn't have vertex pointers set until data is uploaded
		if (vao != tess.vao)
			Vao_SetVertexPointers(vao);
	}
}

/*
** RHI_BindNullVao (was the GL half of R_BindNullVao)
*/
void RHI_BindNullVao( void )
{
	if (glRefConfig.vertexArrayObject)
	{
		qglBindVertexArray(0);

		// why you no save GL_ELEMENT_ARRAY_BUFFER binding, Intel?
		if (1) qglBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
	}
	else
	{
		qglBindBuffer(GL_ARRAY_BUFFER, 0);
		qglBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
	}
}

void RHI_SetVertexAttrib( int attribIndex, const vaoAttrib_t *vAtb, int extraOffset )
{
	qglVertexAttribPointer(attribIndex, vAtb->count, vAtb->type, vAtb->normalized, vAtb->stride, BUFFER_OFFSET(vAtb->offset + extraOffset));
}

void RHI_EnableVertexAttrib( int attribIndex, qboolean enable )
{
	if (enable)
		qglEnableVertexAttribArray(attribIndex);
	else
		qglDisableVertexAttribArray(attribIndex);
}

void RHI_BindBuffer( int type, GLuint buffer )
{
	qglBindBuffer(RHI_GL_BufferTarget(type), buffer);
}

void RHI_OrphanBuffer( int type, int size )
{
	qglBufferData(RHI_GL_BufferTarget(type), size, NULL, GL_DYNAMIC_DRAW);
}

void RHI_UpdateBuffer( int type, int offset, int size, const void *data )
{
	qglBufferSubData(RHI_GL_BufferTarget(type), offset, size, data);
}

void RHI_DrawIndexed( int numIndexes, int firstIndex, int indexSize )
{
	GLenum indexType = (indexSize == sizeof(unsigned short)) ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT;

	qglDrawElements(GL_TRIANGLES, numIndexes, indexType, BUFFER_OFFSET(firstIndex * indexSize));
}

/*
====================================================================

RENDER TARGETS

====================================================================
*/

void RHI_CreateFramebuffer( FBO_t *fbo )
{
	qglGenFramebuffers(1, &fbo->frameBuffer);
}

/*
** RHI_DeleteFramebuffer (was the body of the FBO_Shutdown loop)
*/
void RHI_DeleteFramebuffer( FBO_t *fbo )
{
	int j;

	for(j = 0; j < glRefConfig.maxColorAttachments; j++)
	{
		if(fbo->colorBuffers[j])
			qglDeleteRenderbuffers(1, &fbo->colorBuffers[j]);
	}

	if(fbo->depthBuffer)
		qglDeleteRenderbuffers(1, &fbo->depthBuffer);

	if(fbo->stencilBuffer)
		qglDeleteRenderbuffers(1, &fbo->stencilBuffer);

	if(fbo->frameBuffer)
		qglDeleteFramebuffers(1, &fbo->frameBuffer);
}

/*
** RHI_CheckFramebuffer (was R_CheckFBO)
*/
qboolean RHI_CheckFramebuffer( const FBO_t *fbo )
{
	GLenum code = qglCheckNamedFramebufferStatusEXT(fbo->frameBuffer, GL_FRAMEBUFFER);

	if(code == GL_FRAMEBUFFER_COMPLETE)
		return qtrue;

	// an error occurred
	switch (code)
	{
		case GL_FRAMEBUFFER_UNSUPPORTED:
			ri.Printf(PRINT_WARNING, "R_CheckFBO: (%s) Unsupported framebuffer format\n", fbo->name);
			break;

		case GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT:
			ri.Printf(PRINT_WARNING, "R_CheckFBO: (%s) Framebuffer incomplete attachment\n", fbo->name);
			break;

		case GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT:
			ri.Printf(PRINT_WARNING, "R_CheckFBO: (%s) Framebuffer incomplete, missing attachment\n", fbo->name);
			break;

		case GL_FRAMEBUFFER_INCOMPLETE_DRAW_BUFFER:
			ri.Printf(PRINT_WARNING, "R_CheckFBO: (%s) Framebuffer incomplete, missing draw buffer\n", fbo->name);
			break;

		case GL_FRAMEBUFFER_INCOMPLETE_READ_BUFFER:
			ri.Printf(PRINT_WARNING, "R_CheckFBO: (%s) Framebuffer incomplete, missing read buffer\n", fbo->name);
			break;

		case GL_FRAMEBUFFER_INCOMPLETE_MULTISAMPLE:
			ri.Printf(PRINT_WARNING, "R_CheckFBO: (%s) Framebuffer incomplete multisample\n", fbo->name);
			break;

		default:
			ri.Printf(PRINT_WARNING, "R_CheckFBO: (%s) unknown error 0x%X\n", fbo->name, code);
			break;
	}

	return qfalse;
}

/*
** RHI_FramebufferCreateBuffer (was FBO_CreateBuffer)
*/
void RHI_FramebufferCreateBuffer( FBO_t *fbo, int format, int index, int multisample )
{
	uint32_t *pRenderBuffer;
	GLenum attachment;
	qboolean absent;

	switch(format)
	{
		case GL_RGB:
		case GL_RGBA:
		case GL_RGB8:
		case GL_RGBA8:
		case GL_RGB16F_ARB:
		case GL_RGBA16F_ARB:
		case GL_RGB32F_ARB:
		case GL_RGBA32F_ARB:
			fbo->colorFormat = format;
			pRenderBuffer = &fbo->colorBuffers[index];
			attachment = GL_COLOR_ATTACHMENT0 + index;
			break;

		case GL_DEPTH_COMPONENT:
		case GL_DEPTH_COMPONENT16_ARB:
		case GL_DEPTH_COMPONENT24_ARB:
		case GL_DEPTH_COMPONENT32_ARB:
			fbo->depthFormat = format;
			pRenderBuffer = &fbo->depthBuffer;
			attachment = GL_DEPTH_ATTACHMENT;
			break;

		case GL_STENCIL_INDEX:
		case GL_STENCIL_INDEX1:
		case GL_STENCIL_INDEX4:
		case GL_STENCIL_INDEX8:
		case GL_STENCIL_INDEX16:
			fbo->stencilFormat = format;
			pRenderBuffer = &fbo->stencilBuffer;
			attachment = GL_STENCIL_ATTACHMENT;
			break;

		case GL_DEPTH_STENCIL:
		case GL_DEPTH24_STENCIL8:
			fbo->packedDepthStencilFormat = format;
			pRenderBuffer = &fbo->packedDepthStencilBuffer;
			attachment = 0; // special for stencil and depth
			break;

		default:
			ri.Printf(PRINT_WARNING, "FBO_CreateBuffer: invalid format %d\n", format);
			return;
	}

	absent = *pRenderBuffer == 0;
	if (absent) {
		qglGenRenderbuffers(1, pRenderBuffer);

		// workaround AMD Windows driver requiring bind to create renderbuffer
		GL_BindRenderbuffer(*pRenderBuffer);
	}

	if (multisample && glRefConfig.framebufferMultisample)
		qglNamedRenderbufferStorageMultisampleEXT(*pRenderBuffer, multisample, format, fbo->width, fbo->height);
	else
		qglNamedRenderbufferStorageEXT(*pRenderBuffer, format, fbo->width, fbo->height);

	if(absent)
	{
		if (attachment == 0)
		{
			qglNamedFramebufferRenderbufferEXT(fbo->frameBuffer, GL_DEPTH_ATTACHMENT,   GL_RENDERBUFFER, *pRenderBuffer);
			qglNamedFramebufferRenderbufferEXT(fbo->frameBuffer, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, *pRenderBuffer);
		}
		else
		{
			qglNamedFramebufferRenderbufferEXT(fbo->frameBuffer, attachment, GL_RENDERBUFFER, *pRenderBuffer);
		}
	}
}

/*
** RHI_FramebufferAttachImage (was FBO_AttachImage)
*/
void RHI_FramebufferAttachImage( FBO_t *fbo, image_t *image, GLenum attachment, GLuint cubemapside )
{
	GLenum target = GL_TEXTURE_2D;
	int index;

	if (image->flags & IMGFLAG_CUBEMAP)
		target = GL_TEXTURE_CUBE_MAP_POSITIVE_X_ARB + cubemapside;

	qglNamedFramebufferTexture2DEXT(fbo->frameBuffer, attachment, target, image->texnum, 0);
	index = attachment - GL_COLOR_ATTACHMENT0;
	if (index >= 0 && index <= 15)
		fbo->colorImage[index] = image;
}

void RHI_BindFramebuffer( FBO_t *fbo )
{
	GL_BindFramebuffer(GL_FRAMEBUFFER, fbo ? fbo->frameBuffer : 0);
}

/*
** RHI_BlitFramebuffer (was the GL tail of FBO_FastBlit)
*/
void RHI_BlitFramebuffer( const FBO_t *src, ivec4_t srcBoxFinal, const FBO_t *dst, ivec4_t dstBoxFinal, int buffers, int filter )
{
	GLuint srcFb, dstFb;

	srcFb = src ? src->frameBuffer : 0;
	dstFb = dst ? dst->frameBuffer : 0;

	GL_BindFramebuffer(GL_READ_FRAMEBUFFER, srcFb);
	GL_BindFramebuffer(GL_DRAW_FRAMEBUFFER, dstFb);
	qglBlitFramebuffer(srcBoxFinal[0], srcBoxFinal[1], srcBoxFinal[2], srcBoxFinal[3],
	                      dstBoxFinal[0], dstBoxFinal[1], dstBoxFinal[2], dstBoxFinal[3],
						  buffers, filter);

	GL_BindFramebuffer(GL_FRAMEBUFFER, 0);
}

int RHI_GetMaxSamples( void )
{
	int multisample = 0;

	qglGetIntegerv(GL_MAX_SAMPLES, &multisample);

	return multisample;
}

/*
====================================================================

READBACK AND QUERIES

====================================================================
*/

int RHI_GetPackAlignment( void )
{
	GLint packAlign;

	qglGetIntegerv(GL_PACK_ALIGNMENT, &packAlign);

	return packAlign;
}

void RHI_ReadPixels( int x, int y, int width, int height, GLenum format, GLenum type, void *data )
{
	qglReadPixels(x, y, width, height, format, type, data);
}

void RHI_CreateQueries( int count, GLuint *queries )
{
	qglGenQueries(count, queries);
}

void RHI_DeleteQueries( int count, GLuint *queries )
{
	qglDeleteQueries(count, queries);
}

void RHI_BeginOcclusionQuery( GLuint query )
{
	qglBeginQuery(glRefConfig.occlusionQueryTarget, query);
}

void RHI_EndOcclusionQuery( void )
{
	qglEndQuery(glRefConfig.occlusionQueryTarget);
}

qboolean RHI_QueryResultAvailable( GLuint query )
{
	GLint available = 0;

	qglGetQueryObjectiv(query, GL_QUERY_RESULT_AVAILABLE, &available);

	return available ? qtrue : qfalse;
}

GLuint RHI_GetQueryResult( GLuint query )
{
	GLuint result;

	qglGetQueryObjectuiv(query, GL_QUERY_RESULT, &result);

	return result;
}

qboolean RHI_TestDepths( int count, const int *xy, const float *depths, qboolean *visible )
{
	// GL reads the depth back per flare (RB_TestFlare)
	return qfalse;
}

/*
====================================================================

DEBUG DRAWING

====================================================================
*/

#ifdef RHI_DEBUG_DRAW
/*
** RHI_DebugDrawLines (was the GL half of DrawNormals in tr_shade.c)
*/
void RHI_DebugDrawLines( const float *lineVertices, int numVerts )
{
	// save bindings
	GLint prevProg = 0, prevVao = 0, prevArrayBuf = 0;
	qglGetIntegerv(GL_CURRENT_PROGRAM, &prevProg);
	qglGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVao);
	qglGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prevArrayBuf);

	GL_BindToTMU(tr.whiteImage, TB_COLORMAP);
	GL_State(GLS_POLYMODE_LINE);
	GLboolean prevDepthMask;
	qglGetBooleanv(GL_DEPTH_WRITEMASK, &prevDepthMask);
	qglDepthMask(GL_FALSE);


	R_BindNullVao();

	// temp VAO/VBO
	GLuint vao = 0, vbo = 0;
	qglGenVertexArrays(1, &vao);
	qglBindVertexArray(vao);

	qglGenBuffers(1, &vbo);
	qglBindBuffer(GL_ARRAY_BUFFER, vbo);
	qglBufferData(GL_ARRAY_BUFFER, sizeof(float) * 3 * numVerts, lineVertices, GL_STREAM_DRAW);

	shaderProgram_t* program = &tr.textureColorShader;
	GLSL_BindProgram(program);
	GLSL_SetUniformMat4(program, UNIFORM_MODELVIEWPROJECTIONMATRIX, glState.modelviewProjection);

	vec4_t white;
	VectorSet4(white, 1, 1, 1, 1);
	GLSL_SetUniformVec4(program, UNIFORM_COLOR, white);

	// position at location 0 in this backend
	qglEnableVertexAttribArray(ATTR_INDEX_POSITION);
	qglVertexAttribPointer(ATTR_INDEX_POSITION, 3, GL_FLOAT, GL_FALSE, 0, (const void*)0);

	qglDrawArrays(GL_LINES, 0, numVerts);

	qglDisableVertexAttribArray(ATTR_INDEX_POSITION);

	// restore
	qglDepthMask(prevDepthMask);
	qglBindBuffer(GL_ARRAY_BUFFER, prevArrayBuf);
	qglBindVertexArray(prevVao);
	qglDeleteBuffers(1, &vbo);
	qglDeleteVertexArrays(1, &vao);

	if (prevProg) qglUseProgram((GLuint)prevProg);
	else          qglUseProgram(0);
}
#endif
