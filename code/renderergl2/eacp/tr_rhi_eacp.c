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
**   - no occlusion queries: the capabilities say so, and the renderer takes
**     the paths that need none.
**
** 5d added FBOs (the RENDER TARGETS section): render-target textures, float
** and multisampled ones, so the HDR pipeline runs - the depth prepass, the
** render FBO, auto-exposure and the tonemap (tr.tonemapShader and
** tr.calclevels4xShader drawn as their EDSL programs) - and mips are made
** on the GPU.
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

// ... and so must its copies of the deform and light types and the TMUs
QEACP_CHECK( dgennone, QEACP_DGEN_NONE == DGEN_NONE );
QEACP_CHECK( dgensin, QEACP_DGEN_WAVE_SIN == DGEN_WAVE_SIN );
QEACP_CHECK( dgensquare, QEACP_DGEN_WAVE_SQUARE == DGEN_WAVE_SQUARE );
QEACP_CHECK( dgentriangle, QEACP_DGEN_WAVE_TRIANGLE == DGEN_WAVE_TRIANGLE );
QEACP_CHECK( dgensawtooth, QEACP_DGEN_WAVE_SAWTOOTH == DGEN_WAVE_SAWTOOTH );
QEACP_CHECK( dgeninverse, QEACP_DGEN_WAVE_INVERSE_SAWTOOTH == DGEN_WAVE_INVERSE_SAWTOOTH );
QEACP_CHECK( dgenbulge, QEACP_DGEN_BULGE == DGEN_BULGE );
QEACP_CHECK( lightmap, QEACP_LIGHTALL_LIGHTMAP == LIGHTDEF_USE_LIGHTMAP );
QEACP_CHECK( lightvector, QEACP_LIGHTALL_VECTOR == LIGHTDEF_USE_LIGHT_VECTOR );
QEACP_CHECK( lightvertex, QEACP_LIGHTALL_VERTEX == LIGHTDEF_USE_LIGHT_VERTEX );
QEACP_CHECK( lightmask, QEACP_LIGHTALL_LIGHT_MASK == LIGHTDEF_LIGHTTYPE_MASK );
QEACP_CHECK( tbdiffuse, (int)QEACP_TEXTURE_DIFFUSE == (int)TB_DIFFUSEMAP );
QEACP_CHECK( tblightmap, (int)QEACP_TEXTURE_LIGHTMAP == (int)TB_LIGHTMAP );
QEACP_CHECK( tbnormal, (int)QEACP_TEXTURE_NORMAL == (int)TB_NORMALMAP );
QEACP_CHECK( tbdeluxe, (int)QEACP_TEXTURE_DELUXE == (int)TB_DELUXEMAP );
QEACP_CHECK( tbspecular, (int)QEACP_TEXTURE_SPECULAR == (int)TB_SPECULARMAP );
QEACP_CHECK( tbshadowmap, (int)QEACP_TEXTURE_SHADOWMAP == (int)TB_SHADOWMAP );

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

	// 5d: render targets and their formats
	int			format;			// QEACP_FORMAT_*
	qboolean	depthImage;		// a GL_DEPTH_COMPONENT* image: no eacp texture of its own, the
								// depth plane of depthOwner (the first FBO it was attached to)
	GLuint		depthOwner;
	qboolean	renderTarget;	// defined as a target (an FBO's colour attachment or renderbuffer)
	int			samples;
	qboolean	sampleDepth;	// 5e: its depth plane is read later (it holds a depth image, or an
								// FBO's depth renderbuffer that a depth blit reads), so it is
								// made with sampleableDepth
	byte		*shadow;		// a small texture's level 0 as last uploaded, for when it
	int			shadowBytes;	// becomes a target and is made again (the 1x1 levels images)

	// 5f-B: a cube (cube above) is a cube target (QEacpR_TextureDefineCube),
	// made at its first use: an FBO drawing into a face (with a depth plane
	// per face) or a face copy (without)
	qboolean	cubeDepth;
} eacpTexture_t;

// An FBO (5d): what tr_fbo.c attached to it, by FBO_t::frameBuffer
typedef struct {
	GLuint		color;			// texture slot of colour attachment 0 (an image or a renderbuffer)
	GLuint		depthImage;		// the depth image attached, 0 for none
	qboolean	depthBuffer;	// a depth renderbuffer: the colour target's own plane

	// 5f-B: colour attachment 0 is face `face` of the cube `color`
	// (tr.renderCubeFbo), drawn into with the face's own depth plane
	qboolean	cubeFace;
	int			face;
} eacpFbo_t;

typedef struct {
	byte		*data;
	int			size;
	vaoUsage_t	usage;
	unsigned	generation;		// bumped by every write, so a GPU copy knows it is stale

	// RHI_SetVertexAttrib's extraOffset per attribute, for a vao whose vertex
	// buffer this is: what glVertexAttribPointer keeps in a GL vao on top of
	// the vao's own offsets (an MD3's frame and old frame)
	int			attribExtra[ATTR_INDEX_COUNT];
} eacpBuffer_t;

// A static vao's GPU copy (QEacpR_GeometryDefine), by its vertex buffer slot:
// what it was made from, to tell when it has to be made again.
typedef struct {
	qboolean		defined;
	unsigned		vertexGeneration;
	unsigned		indexGeneration;
	vaoAttrib_t		attribs[ATTR_INDEX_COUNT];
	int				extraKind;		// 5c: EACP_EXTRA_*, the side buffer defined with it
} eacpStaticVao_t;

// 5c: what a static vao's side buffer holds (QEacpR_GeometryDefineExtra)
enum {
	EACP_EXTRA_NONE,
	EACP_EXTRA_FRAMES,		// an MD3's frames, for GPU vertex animation
	EACP_EXTRA_SKIN			// an IQM's bone indexes and weights, for GPU skinning
};

// 5c: how the bound program animates, if it does (EacpResolveProgram), in the
// variant bits of the program the draw ends up with
typedef struct {
	int				vertexBit;		// QEACP_*_VERTEXANIM, 0 if the program has no vertex animation
	int				boneBit;		// QEACP_*_BONEANIM, 0 if it has no skinning
	const float		*boneMatrices;	// u_BoneMatrix, column-major 4x4s, from the cache
	int				numBones;
} eacpAnim_t;

// The streamed draw the next one may reuse (the stages of one tess flush)
typedef struct {
	const vao_t		*vao;
	unsigned		vertexGeneration;
	unsigned		indexGeneration;
	uint32_t		attribsEnabled;
	int				firstIndex;
	int				numIndexes;
	int				indexSize;
	float			lerp;
	int				attribExtra[ATTR_INDEX_COUNT];	// the frames an MD3 vao was pointed at
	unsigned		serial;
	int				numVertices;
} eacpStreamed_t;

static struct {
	eacpTexture_t	textures[QEACP_MAX_TEXTURES];
	int				textureHint;

	eacpBuffer_t	buffers[QEACP_MAX_BUFFERS];
	int				bufferHint;
	eacpStaticVao_t	staticVaos[QEACP_MAX_BUFFERS];
	eacpStreamed_t	streamed;
	GLuint			boundBuffer[2];		// RHI_BUFFER_VERTEX / RHI_BUFFER_INDEX
	vao_t			*vao;

	shaderProgram_t	*programs[QEACP_MAX_PROGRAMS];
	int				programHint;
	GLuint			program;

	GLuint			boundTextures[QEACP_MAX_TMUS];

	eacpFbo_t		fbos[MAX_FBOS + 1];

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
	byte			*formatPixels;	// the RGBA8 scratch in a float format (5d)
	int				maxFormatPixels;

	int				skippedDraws;
	int				staticDraws;
	int				streamedDraws;
	int				reusedDraws;
	cvar_t			*logDraws;			// r_eacpLogDraws: frames left to log every draw of
	cvar_t			*useStaticVaos;		// r_eacpStaticVaos: static vaos on the GPU once (default 1)
	qboolean		warnedCompressed;
	qboolean		warnedCube;

	// 5c
	cvar_t			*gpuAnimation;		// r_eacpGpuAnimation: MD3 frames and IQM bones on the GPU (latched)
	float			*extra;				// a side buffer being built
	int				maxExtra;
	float			boneRows[QEACP_MAX_BONES * QEACP_BONE_RECORDS * 4];
	int				vertexAnimDraws;
	int				boneAnimDraws;
	int				flareTests;

	// flares tested on the GPU (RHI_TestFlaresOnGpu): the slot the generic
	// draws now being made are a flare of, plus one (0: none)
	int				flareSlotPlusOne;
	int				gpuFlareTests;

	// 5e
	qboolean		depthClamp;			// RHI_SetDepthClamp: a VPF_DEPTHCLAMP view (the sun's cascades)
	GLuint			boundColor;			// what QEacpR_BindTarget was last given (0: the frame target),
	GLuint			boundDepth;			// for the depth copy out of the bound framebuffer
	int				depthClampDraws;
	int				shadowMaskDraws;
	int				depthCopies;

	// 5f-A
	GLuint			nextQuery;			// RHI_CreateQueries' ids, from 1
	int				ssaoDraws;
	int				depthBlurDraws;
	int				pshadowDraws;
	int				bokehDraws;
	int				greyscaleDraws;
	int				depthBlits;			// texturecolor reading a depth image (tr.hdrDepthImage's copy)
	int				queriesRecorded;

	// 5f-B: cube maps and r_dlightMode 2's shadow cubes
	GLuint			boundCubes[QEACP_MAX_TMUS];	// RHI_BindTexture of GL_TEXTURE_CUBE_MAP: a unit's
												// cube binding, beside its 2D one, as GL keeps both
	int				boundFace;			// the cube face draws go into (QEacpR_BindCubeFace), -1 for none
	int				cubeFaceDraws;
	int				cubeMapDraws;		// lightall draws reading a cube
	int				cubeFaceCopies;		// RB_CapShadowMap's copies into the shadow cubes
	int				cubeFaceUploads;	// a DDS cube's faces and levels (R_LoadCubemaps)
	int				cubeFaceReads;		// exportCubemaps' reads of a face

	// compressed DDS images (BLOCK-COMPRESSED TEXTURES, below)
	cvar_t			*blockCompression;	// r_eacpBlockCompression: keep blocks the device takes (latched)
	int				blockImages;		// images kept as blocks (RHI_CompressedImageFormat)
	int				decodedImages;		// images decoded into RGBA8
	int				blockUploads;		// levels (of a face) uploaded as blocks
	int				decodedUploads;		// levels (of a face) decoded and uploaded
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
	// a driver lacks it, so the renderer takes the paths that need none of it.
	// FBOs are on (below); GPU skinning (glslMaxAnimatedBones) is
	// r_eacpGpuAnimation's, below.
	Com_Memset( &glRefConfig, 0, sizeof( glRefConfig ) );

	// 5e: depth clamp, which the sun's cascades ask for around their depth
	// fill (VPF_DEPTHCLAMP) and which every GL 3.2 driver has, so GL draws
	// them with it; without it R_RenderSunShadowMaps would pull each
	// cascade's near plane 8192 units back instead. eacp pipelines have no
	// depth clamp (G1): the generic program does it (QEACP_GENERIC_DEPTHCLAMP).
	glRefConfig.depthClamp = qtrue;

	// FBOs (5d): render targets, float ones, multisampled ones and blits
	// between them, so HDR, the tonemap and auto-exposure, MSAA and the depth
	// prepass run, and mips are built on the GPU (glGenerateMipmap)
	glRefConfig.framebufferObject = qtrue;
	glRefConfig.framebufferBlit = qtrue;
	glRefConfig.framebufferMultisample = QEacpR_MaxSamples() > 1;
	glRefConfig.textureFloat = qtrue;
	glRefConfig.maxRenderbufferSize = QEacpR_MaxTextureSize();
	glRefConfig.maxColorAttachments = 1;

	glRefConfig.glslMajorVersion = 1;
	glRefConfig.glslMinorVersion = 30;
	glRefConfig.glslMaxAnimatedBones = 0;
	glRefConfig.maxVertexAttribs = ATTR_INDEX_COUNT;
	glRefConfig.vertexArrayObject = qtrue;		// each vao keeps its own layout
	glRefConfig.vaoCacheGlIndexType = GL_UNSIGNED_INT;
	glRefConfig.vaoCacheGlIndexSize = sizeof( unsigned int );
	glRefConfig.memInfo = MI_NONE;

	// Nothing is forced off any more (5f). Sun shadows are drawn since 5e (a
	// q3gl2_sun, or r_forceSun): the cascades by the depth prepass's programs,
	// the mask by shadowmask, the light by lightall.
	// 5f-B: cubemaps are drawn (r_cubeMapping 1 and 2): captured into cube
	// targets face by face (QEacpR_BindCubeFace), read by lightall.

	// 5f-A: SSAO (r_ssao) and the sun mask's depth blur (r_shadowBlur), with
	// the depthBlur programs they share; projected shadows (r_shadows 4, which
	// is the cg_shadows cvar); sun
	// rays (r_drawSunRays), whose visibility test is GL's occlusion query
	// (RHI_BeginOcclusionQuery, below); bokeh and greyscale. None is forced
	// off any more. The occlusion query is reported only where eacp has one
	// (not WebGPU, G14): without it the engine draws the rays unconditionally.
	glRefConfig.occlusionQuery = QEacpR_SupportsOcclusionQueries() ? qtrue : qfalse;

	eacp.logDraws = ri.Cvar_Get( "r_eacpLogDraws", "0", CVAR_TEMP );
	ri.Cvar_SetDescription( eacp.logDraws, "Log every draw of the next N frames to the console (eacp backend)" );

	// the backend has just been (re)started: no GPU copies, nothing streamed
	Com_Memset( eacp.staticVaos, 0, sizeof( eacp.staticVaos ) );
	Com_Memset( &eacp.streamed, 0, sizeof( eacp.streamed ) );

	eacp.useStaticVaos = ri.Cvar_Get( "r_eacpStaticVaos", "1", CVAR_TEMP );
	ri.Cvar_SetDescription( eacp.useStaticVaos, "Keep static vaos (models) on the GPU rather than streaming them per draw (eacp backend)" );

	// 5c: GPU animation. MD3 frames are lerped in the vertex shader (the
	// alternative is the gather's CPU lerp, which this cvar picks per draw);
	// IQM is skinned in the vertex shader when the engine is told it has bones
	// to give (glslMaxAnimatedBones), which it decides as models load - hence
	// latched. 0 is the CPU path for both, kept for comparison.
	eacp.gpuAnimation = ri.Cvar_Get( "r_eacpGpuAnimation", "1", CVAR_TEMP | CVAR_LATCH );
	ri.Cvar_SetDescription( eacp.gpuAnimation, "Animate MD3 frames and skin IQM models on the GPU (1) or on the CPU (0) (eacp backend)" );
	glRefConfig.glslMaxAnimatedBones = eacp.gpuAnimation->integer ? QEACP_MAX_BONES : 0;

	// Compressed DDS images: their blocks are kept where the device takes
	// them (BC1-BC7; WebGPU only with texture-compression-bc), decoded into
	// RGBA8 otherwise (BC1-BC5). 0 decodes every one that can be, to compare
	// the two or to try the decoder where the device has the formats.
	eacp.blockCompression = ri.Cvar_Get( "r_eacpBlockCompression", "1", CVAR_TEMP | CVAR_LATCH );
	ri.Cvar_SetDescription( eacp.blockCompression, "Keep compressed (DDS) textures as blocks where the device takes "
		"them (1) or decode BC1-BC5 into RGBA8 (0) (eacp backend)" );
	ri.Printf( PRINT_ALL, "eacp: compressed textures %s\n",
		!QEacpR_SupportsFormat( QEACP_FORMAT_BC1 ) ? "decoded into RGBA8 (the device has no BC formats)"
		: eacp.blockCompression->integer ? "kept as blocks" : "decoded into RGBA8 (r_eacpBlockCompression 0)" );

	// 5f-B: r_dlightMode 2 is drawn as GL draws it (plan.md G31): before the
	// main view, six VPF_SHADOWMAP views per dlight, each copied into a face
	// of the dlight's shadow cube (RB_CapShadowMap: QEacpR_CopyToCubeFace).
	// Those views also carry VPF_DEPTHSHADOW, so RB_DrawSurfs draws only
	// their depth prepass (the generic programs, colour mask none) and never
	// reaches shadowfill (RB_RenderShadowmap); and lightall's USE_SHADOWMAP,
	// which GL defines on every lightall then, reads a 2D map that only the
	// sun's variants (SHADOWMAP_MODULATE) use. So nothing reads the cubes,
	// and the picture is r_dlightMode 1's, as on GL. No latch any more.

	// 5f-B: no cube face bound yet
	eacp.boundFace = -1;
}

// GLimp_EndFrame: one frame fewer to log
void RHI_EacpEndFrame( void )
{
	if ( eacp.logDraws && eacp.logDraws->integer > 0 )
		ri.Cvar_Set( "r_eacpLogDraws", va( "%d", eacp.logDraws->integer - 1 ) );
}

void RHI_SetDefaultState( void )
{
	int i;

	for ( i = 0; i < QEACP_MAX_TMUS; i++ )
	{
		eacp.boundTextures[i] = 0;
		eacp.boundCubes[i] = 0;
	}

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
	eacp.depthClamp = qfalse;

	eacp.clearColor[0] = eacp.clearColor[1] = eacp.clearColor[2] = 0.0f;
	eacp.clearColor[3] = 1.0f;

	QEacpR_SetDepthRange( 0.0f, 1.0f );
}

void RHI_PrintMemInfo( void )
{
	int draws, pipelines, programs, staticKiB;

	QEacpR_GetStats( &draws, &pipelines, &programs, &staticKiB );
	ri.Printf( PRINT_ALL, "eacp: %d draws (%d static, %d streamed, %d reusing the previous stream), "
		"%d draws skipped (unsupported program)\n",
		draws, eacp.staticDraws, eacp.streamedDraws, eacp.reusedDraws, eacp.skippedDraws );
	ri.Printf( PRINT_ALL, "eacp: %d program variants, %d pipelines built, %d KiB of static geometry\n",
		programs, pipelines, staticKiB );
	ri.Printf( PRINT_ALL, "eacp: %d draws vertex-animated and %d skinned on the GPU (r_eacpGpuAnimation %d), "
		"%d flare depth tests by occlusion query\n",
		eacp.vertexAnimDraws, eacp.boneAnimDraws, eacp.gpuAnimation ? eacp.gpuAnimation->integer : 0, eacp.flareTests );
	ri.Printf( PRINT_ALL, "eacp: %d depth-clamped draws (sun cascades), %d shadow mask draws, %d depth copies\n",
		eacp.depthClampDraws, eacp.shadowMaskDraws, eacp.depthCopies );
	ri.Printf( PRINT_ALL, "eacp: %d ssao, %d depth blur, %d depth-to-colour blit, %d pshadow, %d bokeh, %d greyscale draws, "
		"%d occlusion queries recorded (5f-A)\n",
		eacp.ssaoDraws, eacp.depthBlurDraws, eacp.depthBlits, eacp.pshadowDraws, eacp.bokehDraws, eacp.greyscaleDraws,
		eacp.queriesRecorded );
	ri.Printf( PRINT_ALL, "eacp: %d draws into cube faces, %d lightall draws reading a cubemap, %d copies into "
		"shadow cube faces (5f-B)\n", eacp.cubeFaceDraws, eacp.cubeMapDraws, eacp.cubeFaceCopies );
	ri.Printf( PRINT_ALL, "eacp: %d cube face uploads (DDS cubemaps), %d cube face reads (exportCubemaps)\n",
		eacp.cubeFaceUploads, eacp.cubeFaceReads );
	ri.Printf( PRINT_ALL, "eacp: compressed images: %d kept as blocks (%d levels uploaded), %d decoded into RGBA8 "
		"(%d levels)\n", eacp.blockImages, eacp.blockUploads, eacp.decodedImages, eacp.decodedUploads );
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
	// 5e: around the depth fill of a VPF_DEPTHCLAMP view (the sun's cascades);
	// the draws in between get QEACP_GENERIC_DEPTHCLAMP (RHI_DrawIndexed)
	eacp.depthClamp = enable;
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
		free( t->shadow );
		Com_Memset( t, 0, sizeof( *t ) );
	}

	for ( i = 0; i < QEACP_MAX_TMUS; i++ )
	{
		if ( eacp.boundTextures[i] == *texture )
			eacp.boundTextures[i] = 0;
		if ( eacp.boundCubes[i] == *texture )
			eacp.boundCubes[i] = 0;
	}

	*texture = 0;
}

// the eacp texture exists at the size and level count allocated so far, as a
// render target once it is one; a depth image has none of its own
static void EacpTextureEnsure( GLuint texture, eacpTexture_t *t )
{
	// a cube is made by EacpCubeEnsure (5f-B)
	if ( t->defined || t->depthImage || t->cube || t->width <= 0 || t->height <= 0 )
		return;

	if ( t->renderTarget )
	{
		QEacpR_TextureDefineTarget( texture, t->width, t->height, t->format, t->samples, t->sampleDepth );

		// what was uploaded before it became one (FBO_Init attaches the 1x1
		// levels images after R_CreateImage filled them)
		if ( t->shadow )
			QEacpR_TextureUpload( texture, 0, 0, 0, t->width, t->height, t->shadow );
	}
	else
	{
		QEacpR_TextureDefineFormat( texture, t->width, t->height, t->levels, t->format );
	}

	t->defined = qtrue;
}

/*
** EacpFormat
**
** The eacp format a GL internal format is kept in (G23): the float ones the
** FBOs ask for keep their precision, a DDS's compressed one its blocks where
** they are kept (EacpKeepsBlocks), everything else is RGBA8.
*/
static int EacpBlockFormat( GLenum format );
static qboolean EacpKeepsBlocks( GLenum format );

static int EacpFormat( GLint internalFormat )
{
	if ( EacpKeepsBlocks( internalFormat ) )
		return EacpBlockFormat( internalFormat );

	switch ( internalFormat )
	{
		case GL_RGBA16F_ARB:
		case GL_RGB16F_ARB:
			return QEACP_FORMAT_RGBA16F;
		case GL_R32F:
			return QEACP_FORMAT_R32F;
		default:
			return QEACP_FORMAT_RGBA8;
	}
}

static qboolean EacpIsDepthFormat( GLint internalFormat )
{
	switch ( internalFormat )
	{
		case GL_DEPTH_COMPONENT:
		case GL_DEPTH_COMPONENT16_ARB:
		case GL_DEPTH_COMPONENT24_ARB:
		case GL_DEPTH_COMPONENT32_ARB:
		case GL_DEPTH_STENCIL:
		case GL_DEPTH24_STENCIL8:
			return qtrue;
		default:
			return qfalse;
	}
}

/*
** EacpTargetEnsure
**
** Texture `texture` as a render target of `samples` samples: made one (again)
** the first time an FBO draws into it. Returns the id, 0 if it cannot be one.
*/
static GLuint EacpTargetEnsure( GLuint texture, int samples )
{
	eacpTexture_t *t = EacpTexture( texture );

	if ( !t || t->depthImage || t->cube || t->width <= 0 || t->height <= 0 )
		return 0;

	if ( !t->renderTarget )
	{
		t->renderTarget = qtrue;
		t->samples = samples > 1 ? samples : 1;
		t->levels = 1;
		t->defined = qfalse;
	}

	EacpTextureEnsure( texture, t );
	return texture;
}

/*
** EacpWantDepthSampling
**
** 5e: target `texture`'s depth plane is going to be read (it holds a depth
** image, or an FBO's depth renderbuffer that a depth blit copies), so it is
** made with sampleableDepth: at its first use, or again at its next one if it
** was made without. FBO_Init attaches everything before anything draws, so
** in practice nothing is made twice.
*/
static void EacpWantDepthSampling( GLuint texture )
{
	eacpTexture_t *t = EacpTexture( texture );

	if ( !t || t->sampleDepth )
		return;

	t->sampleDepth = qtrue;

	if ( t->renderTarget && t->defined )
		t->defined = qfalse;
}

/*
** EacpDepthPlane
**
** The target holding depth image `image`'s plane, for sampling it or copying
** into it (5e): the target it was first attached beside, or, for a depth
** image no FBO draws into (tr.renderDepthImage when there is no render FBO, a
** glCopyTexSubImage2D destination), a target of its own: the image's own slot
** as an RGBA8 target whose colour plane nothing reads, the way GL's
** depth-only FBOs carry a dummy colour renderbuffer (plan.md G40). 0 if it is
** not a depth image or cannot be one.
*/
static GLuint EacpDepthPlane( GLuint image )
{
	eacpTexture_t *d = EacpTexture( image );

	if ( !d || !d->depthImage || d->width <= 0 || d->height <= 0 )
		return 0;

	if ( d->depthOwner && d->depthOwner != image )
	{
		EacpWantDepthSampling( d->depthOwner );
		return EacpTargetEnsure( d->depthOwner, 1 );
	}

	// a plane of its own
	d->depthOwner = image;

	if ( !d->defined )
	{
		QEacpR_TextureDefineTarget( image, d->width, d->height, QEACP_FORMAT_RGBA8, 1, 1 );
		d->sampleDepth = qtrue;
		d->defined = qtrue;
	}

	return image;
}

// 5f-A: whether texture `texture` is a depth image (no eacp texture of its
// own: EacpDepthPlane holds its plane)
static qboolean EacpIsDepthImage( GLuint texture )
{
	const eacpTexture_t *t = EacpTexture( texture );

	return t && t->depthImage;
}

// What a view reads of its depth after the prepass (5e): the sun's shadow
// mask, SSAO (5f-A), and the sun rays' sun, drawn into tr.sunRaysFbo against
// tr.renderDepthImage (5f-A). The copies that feed them (the MSAA depth
// resolve, the direct-to-window copy) are skipped when nothing will read them.
static qboolean EacpViewDepthIsRead( void )
{
	return ( r_sunlightMode->integer && ( backEnd.viewParms.flags & VPF_USESUNLIGHT ) ) || r_ssao->integer
		|| r_drawSunRays->integer;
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

/*
** EacpFloatToHalf
**
** IEEE 754 binary16, rounded to nearest even, as a driver stores a float
** into a half-float texture.
*/
static unsigned short EacpFloatToHalf( float value )
{
	union { float f; uint32_t u; } in;
	uint32_t sign, mantissa, half;
	int exponent;

	in.f = value;
	sign = ( in.u >> 16 ) & 0x8000;
	exponent = (int)( ( in.u >> 23 ) & 0xff ) - 127 + 15;
	mantissa = in.u & 0x7fffff;

	if ( ( ( in.u >> 23 ) & 0xff ) == 0xff )
		return (unsigned short)( sign | 0x7c00 | ( mantissa ? 0x200 : 0 ) );

	if ( exponent >= 31 )
		return (unsigned short)( sign | 0x7c00 );

	if ( exponent <= 0 )
	{
		// a subnormal half (or zero): value / 2^-24
		int shift = 14 - exponent;

		if ( shift > 24 )
			return (unsigned short)sign;

		mantissa |= 0x800000;
		return (unsigned short)( sign | ( ( mantissa + ( 1u << ( shift - 1 ) ) ) >> shift ) );
	}

	half = mantissa >> 13;

	if ( ( mantissa & 0x1fff ) > 0x1000 || ( ( mantissa & 0x1fff ) == 0x1000 && ( half & 1 ) ) )
	{
		if ( ++half == 0x400 )
		{
			half = 0;
			if ( ++exponent >= 31 )
				return (unsigned short)( sign | 0x7c00 );
		}
	}

	return (unsigned short)( sign | ( (uint32_t)exponent << 10 ) | half );
}

/*
** EacpToFormat
**
** count RGBA8 texels in the texture's eacp format: unchanged for RGBA8, as
** halves for RGBA16F (each byte / 255), red as a float for R32F.
*/
static const byte *EacpToFormat( int format, const byte *rgba, int count )
{
	int i, k, bytes;

	if ( format == QEACP_FORMAT_RGBA8 )
		return rgba;

	bytes = count * ( format == QEACP_FORMAT_RGBA16F ? 8 : 4 );

	if ( bytes > eacp.maxFormatPixels )
	{
		free( eacp.formatPixels );
		eacp.maxFormatPixels = bytes + bytes / 2;
		eacp.formatPixels = malloc( eacp.maxFormatPixels );

		if ( !eacp.formatPixels )
			ri.Error( ERR_FATAL, "eacp: out of memory for a %d byte upload", bytes );
	}

	for ( i = 0; i < count; i++ )
	{
		if ( format == QEACP_FORMAT_RGBA16F )
		{
			unsigned short *out = (unsigned short *)eacp.formatPixels + i * 4;

			for ( k = 0; k < 4; k++ )
				out[k] = EacpFloatToHalf( rgba[i * 4 + k] / 255.0f );
		}
		else
		{
			( (float *)eacp.formatPixels )[i] = rgba[i * 4] / 255.0f;
		}
	}

	return eacp.formatPixels;
}

/*
====================================================================

BLOCK-COMPRESSED TEXTURES

A DDS file's blocks (R_LoadDDS keeps the file's format, picFormat a GL
compressed one): BC1-BC3 (S3TC/DXT1-5), BC4-BC5 (RGTC) and BC6H-BC7 (BPTC).
glConfig.textureCompression stays TC_NONE, so the engine compresses nothing
itself and nothing else arrives compressed.

eacp has every one of them (the sRGB ones are kept in their linear twins, as
an sRGB RGBA8 image is, G23), sampled only, its chain the file's: blocks have
no average, so eacp builds none. Where the device takes them they are kept as
they are. Otherwise (WebGPU without texture-compression-bc, a Vulkan device
without textureCompressionBC, r_eacpBlockCompression 0) BC1-BC5 are decoded
into RGBA8 as they are uploaded, and so is an image whose chain is short in
the file (exportCubemaps writes level 0 alone): decoded, it is an RGBA8
image, its missing levels built on the GPU from level 0 as GL's
glGenerateMipmap builds them, where blocks kept would have no levels at all
(upstream forces mipmaps off). BC6H, BC7 and the signed RGTC ones have no
decoder here: kept where the device takes them, refused otherwise.

The decoder is the D3D/S3TC one: 5:6:5 endpoints widened by replicating
their top bits, the interpolated colours rounded to nearest; GL's RGB DXT1
reads the transparent texel of a three-colour block as opaque black, which
the RGBA BC1 eacp has does not, so such a DXT1 is decoded too.
====================================================================
*/

// the QEACP_FORMAT_* that GL compressed format `format`'s blocks are kept
// in, -1 if it is none of them
static int EacpBlockFormat( GLenum format )
{
	switch ( format )
	{
		case GL_COMPRESSED_RGB_S3TC_DXT1_EXT:
		case GL_COMPRESSED_SRGB_S3TC_DXT1_EXT:
		case GL_COMPRESSED_RGBA_S3TC_DXT1_EXT:
		case GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_EXT:
			return QEACP_FORMAT_BC1;
		case GL_COMPRESSED_RGBA_S3TC_DXT3_EXT:
		case GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT3_EXT:
			return QEACP_FORMAT_BC2;
		case GL_COMPRESSED_RGBA_S3TC_DXT5_EXT:
		case GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT:
			return QEACP_FORMAT_BC3;
		case GL_COMPRESSED_RED_RGTC1:
			return QEACP_FORMAT_BC4;
		case GL_COMPRESSED_SIGNED_RED_RGTC1:
			return QEACP_FORMAT_BC4S;
		case GL_COMPRESSED_RG_RGTC2:
			return QEACP_FORMAT_BC5;
		case GL_COMPRESSED_SIGNED_RG_RGTC2:
			return QEACP_FORMAT_BC5S;
		case GL_COMPRESSED_RGB_BPTC_UNSIGNED_FLOAT_ARB:
			return QEACP_FORMAT_BC6H;
		case GL_COMPRESSED_RGBA_BPTC_UNORM_ARB:
		case GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM_ARB:
			return QEACP_FORMAT_BC7;
		default:
			return -1;
	}
}

static qboolean EacpIsBlockFormat( int format )
{
	return format >= QEACP_FORMAT_BC1;
}

static int EacpBlockBytes( int format )
{
	return ( format == QEACP_FORMAT_BC1 || format == QEACP_FORMAT_BC4 || format == QEACP_FORMAT_BC4S ) ? 8 : 16;
}

// whether `format`'s blocks are kept as they are: the device takes them and
// r_eacpBlockCompression lets it
static qboolean EacpKeepsBlocks( GLenum format )
{
	const int block = EacpBlockFormat( format );

	return block >= 0 && eacp.blockCompression && eacp.blockCompression->integer
		&& QEacpR_SupportsFormat( block );
}

// whether EacpDecodeBlocks decodes `format`
static qboolean EacpCanDecode( GLenum format )
{
	const int block = EacpBlockFormat( format );

	return block == QEACP_FORMAT_BC1 || block == QEACP_FORMAT_BC2 || block == QEACP_FORMAT_BC3
		|| block == QEACP_FORMAT_BC4 || block == QEACP_FORMAT_BC5;
}

// GL's RGB DXT1, whose transparent texels are opaque black
static qboolean EacpIsOpaqueDxt1( GLenum format )
{
	return format == GL_COMPRESSED_RGB_S3TC_DXT1_EXT || format == GL_COMPRESSED_SRGB_S3TC_DXT1_EXT;
}

static void EacpUnpack565( unsigned colour, byte out[4] )
{
	const int r = ( colour >> 11 ) & 31, g = ( colour >> 5 ) & 63, b = colour & 31;

	out[0] = (byte)( ( r << 3 ) | ( r >> 2 ) );
	out[1] = (byte)( ( g << 2 ) | ( g >> 4 ) );
	out[2] = (byte)( ( b << 3 ) | ( b >> 2 ) );
	out[3] = 255;
}

// a BC1 colour block's 16 texels; BC2 and BC3 colour blocks are always of
// four colours, a BC1 one of three and a transparent black when its first
// endpoint is not the greater
static void EacpDecodeColourBlock( const byte *block, qboolean fourColours, byte texels[16][4] )
{
	const unsigned c0 = block[0] | ( block[1] << 8 );
	const unsigned c1 = block[2] | ( block[3] << 8 );
	const uint32_t indices = block[4] | ( block[5] << 8 ) | ( block[6] << 16 ) | ( (uint32_t)block[7] << 24 );
	byte palette[4][4];
	int i, k;

	fourColours = fourColours || c0 > c1;

	EacpUnpack565( c0, palette[0] );
	EacpUnpack565( c1, palette[1] );

	for ( k = 0; k < 3; k++ )
	{
		if ( fourColours )
		{
			palette[2][k] = (byte)( ( 2 * palette[0][k] + palette[1][k] + 1 ) / 3 );
			palette[3][k] = (byte)( ( palette[0][k] + 2 * palette[1][k] + 1 ) / 3 );
		}
		else
		{
			palette[2][k] = (byte)( ( palette[0][k] + palette[1][k] + 1 ) / 2 );
			palette[3][k] = 0;
		}
	}

	palette[2][3] = 255;
	palette[3][3] = fourColours ? 255 : 0;

	for ( i = 0; i < 16; i++ )
		Com_Memcpy( texels[i], palette[( indices >> ( 2 * i ) ) & 3], 4 );
}

// a BC4 block (BC3's alpha, each half of BC5): 16 values of one channel
static void EacpDecodeChannelBlock( const byte *block, byte values[16] )
{
	const int a0 = block[0], a1 = block[1];
	uint64_t indices = 0;
	byte palette[8];
	int i;

	for ( i = 0; i < 6; i++ )
		indices |= (uint64_t)block[2 + i] << ( 8 * i );

	palette[0] = (byte)a0;
	palette[1] = (byte)a1;

	if ( a0 > a1 )
	{
		for ( i = 1; i < 7; i++ )
			palette[i + 1] = (byte)( ( ( 7 - i ) * a0 + i * a1 + 3 ) / 7 );
	}
	else
	{
		for ( i = 1; i < 5; i++ )
			palette[i + 1] = (byte)( ( ( 5 - i ) * a0 + i * a1 + 2 ) / 5 );

		palette[6] = 0;
		palette[7] = 255;
	}

	for ( i = 0; i < 16; i++ )
		values[i] = palette[( indices >> ( 3 * i ) ) & 7];
}

/*
** EacpDecodeBlocks
**
** A width x height level of `format`'s blocks (EacpCanDecode) into RGBA8, in
** the upload scratch, as GL samples them: BC4 as (r, 0, 0, 1), BC5 as
** (r, g, 0, 1), GL's RGB DXT1 with alpha 1.
*/
static const byte *EacpDecodeBlocks( GLenum format, const byte *blocks, int width, int height )
{
	const int block = EacpBlockFormat( format );
	const int blockBytes = EacpBlockBytes( block );
	const int blocksWide = ( width + 3 ) / 4, blocksHigh = ( height + 3 ) / 4;
	const qboolean opaque = EacpIsOpaqueDxt1( format );
	byte *dst = EacpScratchPixels( width * height * 4 );
	int bx, by, i;

	for ( by = 0; by < blocksHigh; by++ )
	{
		for ( bx = 0; bx < blocksWide; bx++ )
		{
			const byte *in = blocks + ( by * blocksWide + bx ) * blockBytes;
			byte texels[16][4];
			byte red[16], green[16];

			switch ( block )
			{
				case QEACP_FORMAT_BC1:
					EacpDecodeColourBlock( in, qfalse, texels );

					if ( opaque )
					{
						for ( i = 0; i < 16; i++ )
							texels[i][3] = 255;
					}
					break;

				case QEACP_FORMAT_BC2:
					EacpDecodeColourBlock( in + 8, qtrue, texels );

					for ( i = 0; i < 16; i++ )
						texels[i][3] = (byte)( ( ( in[i / 2] >> ( 4 * ( i & 1 ) ) ) & 15 ) * 17 );
					break;

				case QEACP_FORMAT_BC3:
					EacpDecodeColourBlock( in + 8, qtrue, texels );
					EacpDecodeChannelBlock( in, red );

					for ( i = 0; i < 16; i++ )
						texels[i][3] = red[i];
					break;

				case QEACP_FORMAT_BC4:
				case QEACP_FORMAT_BC5:
					EacpDecodeChannelBlock( in, red );

					if ( block == QEACP_FORMAT_BC5 )
						EacpDecodeChannelBlock( in + 8, green );
					else
						Com_Memset( green, 0, sizeof( green ) );

					for ( i = 0; i < 16; i++ )
					{
						texels[i][0] = red[i];
						texels[i][1] = green[i];
						texels[i][2] = 0;
						texels[i][3] = 255;
					}
					break;

				default:
					Com_Memset( texels, 0, sizeof( texels ) );
					break;
			}

			// the block's texels inside the level (a level under 4 texels
			// wide or high is one block's corner)
			for ( i = 0; i < 16; i++ )
			{
				const int x = bx * 4 + ( i & 3 ), y = by * 4 + ( i >> 2 );

				if ( x < width && y < height )
					Com_Memcpy( dst + ( y * width + x ) * 4, texels[i], 4 );
			}
		}
	}

	return dst;
}

// whether any of a DXT1 image's blocks (numMips levels of each of `faces`
// faces) has a transparent texel: a three-colour block (c0 <= c1) with an
// index of 3
static qboolean EacpDxt1HasTransparency( const byte *data, int width, int height, int numMips, int faces )
{
	int face, level, i;

	for ( face = 0; face < faces; face++ )
	{
		int w = width, h = height;

		for ( level = 0; level < numMips; level++ )
		{
			const int blocks = ( ( w + 3 ) / 4 ) * ( ( h + 3 ) / 4 );

			for ( i = 0; i < blocks; i++, data += 8 )
			{
				const unsigned c0 = data[0] | ( data[1] << 8 );
				const unsigned c1 = data[2] | ( data[3] << 8 );
				const uint32_t indices = data[4] | ( data[5] << 8 ) | ( data[6] << 16 ) | ( (uint32_t)data[7] << 24 );

				if ( c0 <= c1 && ( indices & ( indices >> 1 ) & 0x55555555u ) )
					return qtrue;
			}

			w = MAX( 1, w >> 1 );
			h = MAX( 1, h >> 1 );
		}
	}

	return qfalse;
}

GLenum RHI_CompressedImageFormat( GLenum format, const void *data, int width, int height,
	int numMips, int faces, qboolean wantMips )
{
	qboolean keep = EacpKeepsBlocks( format );
	const qboolean decode = EacpCanDecode( format );

	// GL's RGB DXT1 reads a transparent texel as opaque black, eacp's BC1 as
	// transparent: such an image is decoded
	if ( keep && decode && EacpIsOpaqueDxt1( format ) && data
		&& EacpDxt1HasTransparency( data, width, height, MAX( 1, numMips ), faces ) )
		keep = qfalse;

	// a short chain is completed if the image is decoded
	if ( keep && !( wantMips && decode ) )
	{
		eacp.blockImages++;
		return format;
	}

	if ( decode )
	{
		eacp.decodedImages++;
		return GL_RGBA8;
	}

	if ( keep )
	{
		eacp.blockImages++;
		return format;
	}

	return 0;
}

static qboolean EacpTextureTarget( eacpTexture_t *t, GLenum target )
{
	if ( target == GL_TEXTURE_2D )
		return qtrue;

	// 5f-B: a cube's faces (r_cubeMapping's cubes, r_dlightMode 2's shadow
	// cubes), allocated level by level like a 2D image's chain; the eacp
	// texture is made at its first use (EacpCubeEnsure)
	if ( target >= GL_TEXTURE_CUBE_MAP_POSITIVE_X && target <= GL_TEXTURE_CUBE_MAP_NEGATIVE_Z )
	{
		t->cube = qtrue;
		return qtrue;
	}

	if ( !eacp.warnedCube )
	{
		ri.Printf( PRINT_DEVELOPER, "eacp: texture target 0x%x is not supported\n", target );
		eacp.warnedCube = qtrue;
	}

	return qfalse;
}

/*
** EacpCubeEnsure
**
** 5f-B: cube texture `texture` as an eacp cube target, with a depth plane per
** face when `depth` (an FBO draws into its faces), made again if it was made
** without one. Square faces only, as GL's. Returns the id, 0 if it is not a
** cube.
*/
static GLuint EacpCubeEnsure( GLuint texture, qboolean depth )
{
	eacpTexture_t *t = EacpTexture( texture );

	if ( !t || !t->cube || t->depthImage || t->width <= 0 || t->width != t->height )
		return 0;

	// a DDS's blocks are sampled only: no face of it is drawn into
	if ( depth && EacpIsBlockFormat( t->format ) )
		return 0;

	if ( depth && !t->cubeDepth )
	{
		t->cubeDepth = qtrue;
		t->defined = qfalse;
	}

	if ( !t->defined )
	{
		QEacpR_TextureDefineCube( texture, t->width, t->levels, t->format, t->cubeDepth );
		t->defined = qtrue;
	}

	return texture;
}

// 5f-B: ROUGHNESS_MIPS, as GLSL_GetShaderHeader defines it from r_cubemapSize
static float EacpRoughnessMips( void )
{
	int size = r_cubemapSize->integer;
	int mips = 0;

	while ( size > 0 )
	{
		size >>= 1;
		mips++;
	}

	return (float)MAX( 1, mips - 2 );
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

		if ( t->defined && t->format != EacpFormat( internalFormat ) )
			t->defined = qfalse;

		t->width = width;
		t->height = height;
		t->levels = 1;
		t->internalFormat = internalFormat;
		t->format = EacpFormat( internalFormat );
		t->depthImage = EacpIsDepthFormat( internalFormat );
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

	// texels into blocks: never asked for (RHI_CompressedTextureSubImage2D)
	if ( EacpIsBlockFormat( t->format ) )
		return;

	// A cube with pixels is a DDS from cubemaps/ (R_LoadCubemaps; what
	// exportCubemaps writes is RGBA8), uploaded face by face and level by
	// level as the file has them. The cube is made with its depth planes, as
	// a cube drawn into is: exportCubemaps binds its faces as an FBO's, which
	// would otherwise make it again, empty (EacpCubeEnsure).
	if ( t->cube )
	{
		if ( target == GL_TEXTURE_2D || !EacpCubeEnsure( texture, qtrue ) || level >= t->levels )
			return;

		rgba = EacpConvertPixels( t->internalFormat, dataFormat, dataType, width, height, data );
		rgba = EacpToFormat( t->format, rgba, width * height );
		QEacpR_TextureUploadFace( texture, target - GL_TEXTURE_CUBE_MAP_POSITIVE_X, level, x, y, width, height, rgba );
		eacp.cubeFaceUploads++;
		return;
	}

	EacpTextureEnsure( texture, t );

	if ( !t->defined || level >= t->levels )
		return;

	rgba = EacpConvertPixels( t->internalFormat, dataFormat, dataType, width, height, data );
	rgba = EacpToFormat( t->format, rgba, width * height );
	QEacpR_TextureUpload( texture, level, x, y, width, height, rgba );

	// a small texture's whole level 0 is kept, for when an FBO makes it a
	// target and so a texture of its own again (EacpTextureEnsure)
	if ( level == 0 && x == 0 && y == 0 && width == t->width && height == t->height && width * height <= 16 )
	{
		const int bytes = width * height * ( t->format == QEACP_FORMAT_RGBA16F ? 8 : 4 );

		if ( t->shadowBytes != bytes )
		{
			free( t->shadow );
			t->shadow = malloc( bytes );
			t->shadowBytes = t->shadow ? bytes : 0;
		}

		if ( t->shadow )
			Com_Memcpy( t->shadow, rgba, bytes );
	}
}

void RHI_CompressedTextureSubImage2D( GLuint texture, GLenum target, int level, int x, int y,
	int width, int height, GLenum format, int size, const void *data )
{
	// glRefConfig.textureCompression is TCR_NONE and glConfig's TC_NONE, so
	// only a DDS file reaches here (R_LoadDDS keeps its own format), level by
	// level (and face by face), into a texture RHI_CompressedImageFormat
	// chose: one of the file's blocks, or an RGBA8 one they are decoded into
	// (BLOCK-COMPRESSED TEXTURES)
	eacpTexture_t *t = EacpTexture( texture );
	const int block = EacpBlockFormat( format );
	const qboolean keep = t && EacpIsBlockFormat( t->format );
	const void *pixels;

	if ( !t || !data || width <= 0 || height <= 0 || !EacpTextureTarget( t, target ) )
		return;

	if ( block < 0 || ( keep ? t->format != block : !EacpCanDecode( format ) )
		|| size < ( ( width + 3 ) / 4 ) * ( ( height + 3 ) / 4 ) * EacpBlockBytes( block ) )
	{
		if ( !eacp.warnedCompressed )
		{
			ri.Printf( PRINT_WARNING, "eacp: compressed texture format 0x%x is not supported here\n", format );
			eacp.warnedCompressed = qtrue;
		}
		return;
	}

	if ( t->cube )
	{
		// blocks kept make a cube that is sampled only; decoded ones one
		// with its depth planes, as RHI_TextureSubImage2D's
		if ( target == GL_TEXTURE_2D || !EacpCubeEnsure( texture, !keep ) || level >= t->levels )
			return;
	}
	else
	{
		EacpTextureEnsure( texture, t );

		if ( !t->defined || level >= t->levels )
			return;
	}

	if ( keep )
	{
		pixels = data;
		eacp.blockUploads++;
	}
	else
	{
		pixels = EacpToFormat( t->format, EacpDecodeBlocks( format, data, width, height ), width * height );
		eacp.decodedUploads++;
	}

	if ( t->cube )
	{
		QEacpR_TextureUploadFace( texture, target - GL_TEXTURE_CUBE_MAP_POSITIVE_X, level, x, y, width, height, pixels );
		eacp.cubeFaceUploads++;
	}
	else
	{
		QEacpR_TextureUpload( texture, level, x, y, width, height, pixels );
	}
}

void RHI_GenerateMipmaps( GLuint texture, GLenum target )
{
	eacpTexture_t *t = EacpTexture( texture );

	// with FBOs (5d) the engine uploads level 0 and asks for the rest; 5f-B: a
	// cube's after each face's view (RB_DrawSurfs into tr.renderCubeFbo), every
	// face's chain from its own level 0
	if ( !t || !t->defined || t->levels < 2 || EacpIsBlockFormat( t->format ) )
		return;

	// A DDS cube with fewer levels than its chain (exportCubemaps writes level
	// 0 alone): RawImage_UploadTexture asks after each face, naming the face,
	// which GL refuses. The cube's chain is built after its last face, from
	// all six, as RB_DrawSurfs builds a drawn cube's after each face.
	if ( t->cube && target == GL_TEXTURE_CUBE_MAP_NEGATIVE_Z )
		target = GL_TEXTURE_CUBE_MAP;

	if ( ( target == GL_TEXTURE_CUBE_MAP ) != ( t->cube != qfalse ) )
		return;

	QEacpR_GenerateMipmaps( texture );
}

void RHI_CopyFramebufferToTexture( GLuint texture, GLenum target, int level,
	int dstX, int dstY, int srcX, int srcY, int width, int height )
{
	// Two callers: the depth prepass copying the window's depth into
	// tr.renderDepthImage when there is no render FBO (r_hdr 0 without MSAA),
	// read by the sun's shadow mask (5e) and SSAO (5f), and the projected
	// shadows without FBOs, which this backend never is. Only the first is
	// done: the whole plane of the bound framebuffer (the window, there) into
	// the depth image's plane (EacpDepthPlane), when something will read it.
	eacpTexture_t *t = EacpTexture( texture );
	GLuint plane;

	// 5f-B: a third, r_dlightMode 2's RB_CapShadowMap: the colour of the
	// bound framebuffer's box (where the dlight's VPF_SHADOWMAP view was just
	// drawn) into a face of the dlight's shadow cube
	if ( t && t->cube && target >= GL_TEXTURE_CUBE_MAP_POSITIVE_X && target <= GL_TEXTURE_CUBE_MAP_NEGATIVE_Z )
	{
		if ( level != 0 || dstX || dstY || width != t->width || height != t->height || eacp.boundFace >= 0 )
			return;

		if ( !EacpCubeEnsure( texture, qfalse ) )
			return;

		QEacpR_CopyToCubeFace( texture, target - GL_TEXTURE_CUBE_MAP_POSITIVE_X, srcX, srcY, width, height );
		eacp.cubeFaceCopies++;
		return;
	}

	if ( !t || !t->depthImage || target != GL_TEXTURE_2D || level != 0 || !EacpViewDepthIsRead() )
		return;

	// not out of a cube face (5f-B: a cubemap view's prepass, under SSAO)
	if ( eacp.boundFace >= 0 )
		return;

	if ( dstX || dstY || srcX || srcY || width != t->width || height != t->height )
		return;

	plane = EacpDepthPlane( texture );

	if ( !plane )
		return;

	QEacpR_CopyDepth( eacp.boundDepth ? eacp.boundDepth : eacp.boundColor, plane, plane );
	eacp.depthCopies++;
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

int RHI_BindTexture( int tmu, GLenum target, GLuint texture )
{
	if ( tmu < 0 || tmu >= QEACP_MAX_TMUS )
		return 0;

	// 5f-B: a unit's cube binding is GL's other binding point, beside its 2D
	// one (TB_CUBEMAP is TB_SHADOWMAP4, and r_dlightMode 2 binds the dlight's
	// shadow cube on the sun's TB_SHADOWMAP): neither replaces the other
	if ( target == GL_TEXTURE_CUBE_MAP )
	{
		if ( eacp.boundCubes[tmu] == texture )
			return 0;

		eacp.boundCubes[tmu] = texture;
		return 1;
	}

	if ( eacp.boundTextures[tmu] == texture )
		return 0;

	eacp.boundTextures[tmu] = texture;
	return 1;
}

void RHI_BindNullTextures( void )
{
	int i;

	for ( i = 0; i < QEACP_MAX_TMUS; i++ )
	{
		eacp.boundTextures[i] = 0;
		eacp.boundCubes[i] = 0;
	}
}

/*
====================================================================

GEOMETRY

Buffers are CPU memory (malloc, not the zone: a world's vaos are tens of
megabytes). The draw reads them through the vao's attribute layout.

====================================================================
*/

static GLuint EacpBufferCreate( const void *data, int size, vaoUsage_t usage )
{
	int i;

	for ( i = 0; i < QEACP_MAX_BUFFERS - 1; i++ )
	{
		int slot = 1 + ( eacp.bufferHint + i ) % ( QEACP_MAX_BUFFERS - 1 );
		eacpBuffer_t *b = &eacp.buffers[slot];

		if ( !b->data )
		{
			b->size = size > 0 ? size : 1;
			b->usage = usage;
			b->generation++;
			Com_Memset( b->attribExtra, 0, sizeof( b->attribExtra ) );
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
		b->generation++;
	}

	if ( buffer < QEACP_MAX_BUFFERS && eacp.staticVaos[buffer].defined )
	{
		QEacpR_GeometryDelete( buffer );
		eacp.staticVaos[buffer].defined = qfalse;
	}

	if ( eacp.boundBuffer[RHI_BUFFER_VERTEX] == buffer )
		eacp.boundBuffer[RHI_BUFFER_VERTEX] = 0;

	if ( eacp.boundBuffer[RHI_BUFFER_INDEX] == buffer )
		eacp.boundBuffer[RHI_BUFFER_INDEX] = 0;
}

void RHI_CreateVao( vao_t *vao, const void *vertexes, int vertexesSize,
	const void *indexes, int indexesSize, vaoUsage_t usage )
{
	vao->vertexesVBO = EacpBufferCreate( vertexes, vertexesSize, usage );
	vao->indexesIBO = EacpBufferCreate( indexes, indexesSize, usage );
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
	// The vao keeps its layout (vertexArrayObject), but RB_SurfaceVaoMdvMesh
	// still points position, normal and tangent (and their second set) at
	// the frames it lerps between, by extraOffset, as a GL vao would remember
	eacpBuffer_t *b = eacp.vao ? EacpBuffer( eacp.vao->vertexesVBO ) : NULL;

	if ( b && attribIndex >= 0 && attribIndex < ATTR_INDEX_COUNT )
		b->attribExtra[attribIndex] = extraOffset;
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

	if ( b )
		b->generation++;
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
	b->generation++;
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
	const int componentBytes = ( a->type == GL_FLOAT ) ? 4
		: ( a->type == GL_SHORT || a->type == GL_UNSIGNED_SHORT ) ? 2 : 1;
	const byte *p;
	int k;

	out[0] = out[1] = out[2] = 0.0f;
	out[3] = 1.0f;

	if ( offset < 0 || offset + a->count * componentBytes > b->size )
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
** EacpConvertVertices
**
** count of the vao's vertices from first, in qeacpVertex_t, read the way the
** GL vertex puller reads the vao's attributes; a disabled attribute is GL's
** current value, (0, 0, 0, 1). lerp mixes position and normal toward the
** second stream (USE_VERTEX_ANIMATION's arithmetic).
*/
static void EacpConvertVerticesAt( const vao_t *vao, const eacpBuffer_t *vb, const int *extra, int first, int count,
	float lerp, qeacpVertex_t *vertices )
{
	qboolean enabled[ATTR_INDEX_COUNT];
	vaoAttrib_t attribs[ATTR_INDEX_COUNT];
	float v[4];
	int i;

	for ( i = 0; i < ATTR_INDEX_COUNT; i++ )
	{
		enabled[i] = EacpAttribEnabled( vao, i );
		attribs[i] = vao->attribs[i];
		attribs[i].offset += extra[i];
	}

	for ( i = 0; i < count; i++ )
	{
		qeacpVertex_t *out = &vertices[i];
		const int vertex = first + i;

		Com_Memset( out, 0, sizeof( *out ) );
		out->color[3] = 1.0f;
		out->tangent[3] = 1.0f;

		if ( enabled[ATTR_INDEX_POSITION] )
		{
			EacpReadAttrib( vb, &attribs[ATTR_INDEX_POSITION], vertex, v );
			VectorCopy( v, out->xyz );

			if ( lerp != 0.0f && enabled[ATTR_INDEX_POSITION2] )
			{
				EacpReadAttrib( vb, &attribs[ATTR_INDEX_POSITION2], vertex, v );
				out->xyz[0] += ( v[0] - out->xyz[0] ) * lerp;
				out->xyz[1] += ( v[1] - out->xyz[1] ) * lerp;
				out->xyz[2] += ( v[2] - out->xyz[2] ) * lerp;
			}
		}

		if ( enabled[ATTR_INDEX_TEXCOORD] )
		{
			EacpReadAttrib( vb, &attribs[ATTR_INDEX_TEXCOORD], vertex, v );
			out->st0[0] = v[0];
			out->st0[1] = v[1];
		}

		if ( enabled[ATTR_INDEX_LIGHTCOORD] )
		{
			EacpReadAttrib( vb, &attribs[ATTR_INDEX_LIGHTCOORD], vertex, v );
			out->st1[0] = v[0];
			out->st1[1] = v[1];
		}

		if ( enabled[ATTR_INDEX_COLOR] )
			EacpReadAttrib( vb, &attribs[ATTR_INDEX_COLOR], vertex, out->color );

		if ( enabled[ATTR_INDEX_NORMAL] )
		{
			EacpReadAttrib( vb, &attribs[ATTR_INDEX_NORMAL], vertex, v );
			VectorCopy( v, out->normal );

			if ( lerp != 0.0f && enabled[ATTR_INDEX_NORMAL2] )
			{
				EacpReadAttrib( vb, &attribs[ATTR_INDEX_NORMAL2], vertex, v );
				out->normal[0] += ( v[0] - out->normal[0] ) * lerp;
				out->normal[1] += ( v[1] - out->normal[1] ) * lerp;
				out->normal[2] += ( v[2] - out->normal[2] ) * lerp;
			}
		}

		if ( enabled[ATTR_INDEX_TANGENT] )
			EacpReadAttrib( vb, &attribs[ATTR_INDEX_TANGENT], vertex, out->tangent );

		if ( enabled[ATTR_INDEX_LIGHTDIRECTION] )
		{
			EacpReadAttrib( vb, &attribs[ATTR_INDEX_LIGHTDIRECTION], vertex, v );
			VectorCopy( v, out->lightdir );
		}
	}
}

// ... through the frames RHI_SetVertexAttrib last pointed the vao at
static void EacpConvertVertices( const vao_t *vao, const eacpBuffer_t *vb, int first, int count, float lerp,
	qeacpVertex_t *vertices )
{
	EacpConvertVerticesAt( vao, vb, vb->attribExtra, first, count, lerp, vertices );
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

	EacpConvertVertices( vao, vb, (int)minIndex, numVertices, lerp, eacp.vertices );

	return numVertices;
}

/*
** EacpStaticVao
**
** A static vao's GPU copy, made (again) when it is missing or stale: its
** buffers were written since, or its attribute layout changed. Every vertex
** its index buffer reaches is converted once; the index buffer goes as it
** is. Returns the geometry id for the draw, 0 to stream instead.
*/
static unsigned int EacpStaticVao( const vao_t *vao, float lerp )
{
	const unsigned int id = vao->vertexesVBO;
	const eacpBuffer_t *vb = EacpBuffer( vao->vertexesVBO );
	const eacpBuffer_t *ib = EacpBuffer( vao->indexesIBO );
	eacpStaticVao_t *s;
	uint32_t maxIndex = 0;
	int i, numIndexes, numVertices;

	if ( !eacp.useStaticVaos->integer || !vb || !ib || vb->usage != VAO_USAGE_STATIC || id >= QEACP_MAX_BUFFERS )
		return 0;

	// a lerp between two frames' streams is the CPU's (no GPU vertex animation
	// yet), and so is any one frame of several: an MD3's frames share a vao
	if ( lerp != 0.0f )
		return 0;

	for ( i = 0; i < ATTR_INDEX_COUNT; i++ )
		if ( vb->attribExtra[i] )
			return 0;

	s = &eacp.staticVaos[id];

	if ( s->defined && s->vertexGeneration == vb->generation && s->indexGeneration == ib->generation
		&& !memcmp( s->attribs, vao->attribs, sizeof( s->attribs ) ) )
		return id;

	numIndexes = ib->size / (int)sizeof( glIndex_t );

	for ( i = 0; i < numIndexes; i++ )
		maxIndex = MAX( maxIndex, ( (const glIndex_t *)ib->data )[i] );

	numVertices = numIndexes ? (int)maxIndex + 1 : 0;

	if ( !numVertices )
		return 0;

	EacpReserve( numVertices, 0 );
	EacpConvertVertices( vao, vb, 0, numVertices, 0.0f, eacp.vertices );

	QEacpR_GeometryDefine( id, eacp.vertices, numVertices, ib->data, numIndexes * (int)sizeof( glIndex_t ) );

	s->defined = qtrue;
	s->vertexGeneration = vb->generation;
	s->indexGeneration = ib->generation;
	Com_Memcpy( s->attribs, vao->attribs, sizeof( s->attribs ) );
	s->extraKind = EACP_EXTRA_NONE;

	return id;
}

/*
====================================================================

GPU ANIMATION (5c)

An animated static vao is put on the GPU once with a side buffer the
vertex shader reads by vertexId (EacpShaderAnimation.h): every frame of an
MD3, or an IQM's bone indexes and weights. The vertices themselves are the
vao's with no frame offsets (frame 0 of an MD3), which is also what a draw
of it that does not animate (dlight, an unanimated stage) reads, so both
share the one copy.

====================================================================
*/

static float *EacpScratchExtra( int floats )
{
	if ( floats > eacp.maxExtra )
	{
		free( eacp.extra );
		eacp.maxExtra = floats + floats / 2;
		eacp.extra = malloc( sizeof( *eacp.extra ) * eacp.maxExtra );

		if ( !eacp.extra )
			ri.Error( ERR_FATAL, "eacp: out of memory for %d floats of animation data", floats );
	}

	return eacp.extra;
}

// An MD3 vao's frames (tr_model.c lays them out after the texcoords, one
// frameSize apart): how many, and how many vertices each.
static qboolean EacpVaoFrames( const vao_t *vao, const eacpBuffer_t *vb, int *numFrames, int *numVerts )
{
	const vaoAttrib_t *position = &vao->attribs[ATTR_INDEX_POSITION];

	if ( !vao->frameSize || position->stride <= 0 || vao->frameSize % position->stride )
		return qfalse;

	*numVerts = vao->frameSize / position->stride;
	*numFrames = ( vb->size - position->offset ) / (int)vao->frameSize;

	return *numVerts > 0 && *numFrames > 0;
}

/*
** EacpBuildFrames
**
** QEACP_FRAME_RECORDS float4s per vertex per frame: position, normal and
** tangent, each read as the GL vertex puller reads it at that frame's
** offset, which is what the CPU lerp reads too.
*/
static float *EacpBuildFrames( const vao_t *vao, const eacpBuffer_t *vb, int numFrames, int numVerts, int *numFloats )
{
	static const int attribIndexes[QEACP_FRAME_RECORDS] = { ATTR_INDEX_POSITION, ATTR_INDEX_NORMAL, ATTR_INDEX_TANGENT };
	float *out = EacpScratchExtra( numFrames * numVerts * QEACP_FRAME_RECORDS * 4 );
	int f, v, k;

	for ( f = 0; f < numFrames; f++ )
	{
		vaoAttrib_t attribs[QEACP_FRAME_RECORDS];

		for ( k = 0; k < QEACP_FRAME_RECORDS; k++ )
		{
			attribs[k] = vao->attribs[attribIndexes[k]];
			attribs[k].offset += f * vao->frameSize;
		}

		for ( v = 0; v < numVerts; v++ )
		{
			float *record = out + ( (size_t)f * numVerts + v ) * QEACP_FRAME_RECORDS * 4;

			for ( k = 0; k < QEACP_FRAME_RECORDS; k++ )
				EacpReadAttrib( vb, &attribs[k], v, record + k * 4 );

			record[3] = 1.0f;	// the position's w, which nothing reads
		}
	}

	*numFloats = numFrames * numVerts * QEACP_FRAME_RECORDS * 4;
	return out;
}

// QEACP_SKIN_RECORDS float4s per vertex: the bone indexes (0..255, as
// floats) and the weights
static float *EacpBuildSkin( const vao_t *vao, const eacpBuffer_t *vb, int numVerts, int *numFloats )
{
	float *out = EacpScratchExtra( numVerts * QEACP_SKIN_RECORDS * 4 );
	int v;

	for ( v = 0; v < numVerts; v++ )
	{
		float *record = out + (size_t)v * QEACP_SKIN_RECORDS * 4;

		EacpReadAttrib( vb, &vao->attribs[ATTR_INDEX_BONE_INDEXES], v, record );
		EacpReadAttrib( vb, &vao->attribs[ATTR_INDEX_BONE_WEIGHTS], v, record + 4 );
	}

	*numFloats = numVerts * QEACP_SKIN_RECORDS * 4;
	return out;
}

/*
** EacpStaticVaoAnimated
**
** EacpStaticVao for a draw animating on the GPU: the same GPU copy, made with
** no frame offsets, plus the side buffer of `kind`. Returns the geometry id,
** 0 to draw some other way.
*/
static unsigned int EacpStaticVaoAnimated( const vao_t *vao, int kind )
{
	static const int noExtra[ATTR_INDEX_COUNT] = { 0 };
	const unsigned int id = vao->vertexesVBO;
	const eacpBuffer_t *vb = EacpBuffer( vao->vertexesVBO );
	const eacpBuffer_t *ib = EacpBuffer( vao->indexesIBO );
	eacpStaticVao_t *s;
	uint32_t maxIndex = 0;
	int i, numIndexes, numVertices, numFloats = 0;
	const float *extra;

	if ( !eacp.useStaticVaos->integer || !vb || !ib || vb->usage != VAO_USAGE_STATIC || id >= QEACP_MAX_BUFFERS )
		return 0;

	s = &eacp.staticVaos[id];

	if ( s->defined && s->extraKind == kind && s->vertexGeneration == vb->generation
		&& s->indexGeneration == ib->generation && !memcmp( s->attribs, vao->attribs, sizeof( s->attribs ) ) )
		return id;

	numIndexes = ib->size / (int)sizeof( glIndex_t );

	for ( i = 0; i < numIndexes; i++ )
		maxIndex = MAX( maxIndex, ( (const glIndex_t *)ib->data )[i] );

	numVertices = numIndexes ? (int)maxIndex + 1 : 0;

	if ( !numVertices )
		return 0;

	if ( kind == EACP_EXTRA_FRAMES )
	{
		int numFrames, numVerts;

		if ( !EacpVaoFrames( vao, vb, &numFrames, &numVerts ) || numVertices > numVerts )
			return 0;

		extra = EacpBuildFrames( vao, vb, numFrames, numVerts, &numFloats );
	}
	else
	{
		if ( !vao->attribs[ATTR_INDEX_BONE_INDEXES].enabled || !vao->attribs[ATTR_INDEX_BONE_WEIGHTS].enabled )
			return 0;

		extra = EacpBuildSkin( vao, vb, numVertices, &numFloats );
	}

	EacpReserve( numVertices, 0 );
	EacpConvertVerticesAt( vao, vb, noExtra, 0, numVertices, 0.0f, eacp.vertices );

	QEacpR_GeometryDefine( id, eacp.vertices, numVertices, ib->data, numIndexes * (int)sizeof( glIndex_t ) );
	QEacpR_GeometryDefineExtra( id, extra, numFloats );

	s->defined = qtrue;
	s->vertexGeneration = vb->generation;
	s->indexGeneration = ib->generation;
	Com_Memcpy( s->attribs, vao->attribs, sizeof( s->attribs ) );
	s->extraKind = kind;

	return id;
}

/*
** EacpAnimate
**
** A static vao's draw on the GPU's animation, if the program animates and
** this vao is what it animates: an MD3 with frames, an IQM with bones.
** Fills the draw's geometry, variant bit and animation; qfalse to take the
** other paths (the CPU lerp of the gather, or no animation at all).
*/
static qboolean EacpAnimate( const vao_t *vao, const eacpAnim_t *anim, float lerp, qeacpDraw_t *draw )
{
	const eacpBuffer_t *vb = EacpBuffer( vao->vertexesVBO );
	unsigned int geometry;

	if ( !eacp.gpuAnimation->integer || !vb )
		return qfalse;

	if ( anim->boneBit && anim->boneMatrices && anim->numBones > 0 )
	{
		const int numBones = MIN( anim->numBones, QEACP_MAX_BONES );
		int b, r;

		geometry = EacpStaticVaoAnimated( vao, EACP_EXTRA_SKIN );

		if ( !geometry )
			return qfalse;

		// u_BoneMatrix's column-major 4x4s as the rows of their 3x4s
		for ( b = 0; b < numBones; b++ )
		{
			const float *m = anim->boneMatrices + b * 16;
			float *rows = eacp.boneRows + b * QEACP_BONE_RECORDS * 4;

			for ( r = 0; r < 3; r++ )
			{
				rows[r * 4 + 0] = m[0 * 4 + r];
				rows[r * 4 + 1] = m[1 * 4 + r];
				rows[r * 4 + 2] = m[2 * 4 + r];
				rows[r * 4 + 3] = m[3 * 4 + r];
			}
		}

		draw->geometry = geometry;
		draw->variant |= anim->boneBit;
		draw->bones = eacp.boneRows;
		draw->numBones = numBones;
		eacp.boneAnimDraws++;
		return qtrue;
	}

	if ( anim->vertexBit && vao->frameSize )
	{
		const int numVerts = vao->attribs[ATTR_INDEX_POSITION].stride > 0
			? (int)vao->frameSize / vao->attribs[ATTR_INDEX_POSITION].stride : 0;

		if ( !numVerts )
			return qfalse;

		geometry = EacpStaticVaoAnimated( vao, EACP_EXTRA_FRAMES );

		if ( !geometry )
			return qfalse;

		draw->geometry = geometry;
		draw->variant |= anim->vertexBit;
		draw->animation[0] = (float)( vb->attribExtra[ATTR_INDEX_POSITION] / (int)vao->frameSize * numVerts );
		draw->animation[1] = (float)( vb->attribExtra[ATTR_INDEX_POSITION2] / (int)vao->frameSize * numVerts );
		draw->animation[2] = lerp;
		eacp.vertexAnimDraws++;
		return qtrue;
	}

	return qfalse;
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

/*
** EacpAlphaTest
**
** u_AlphaTest as one linear test: the fragment is discarded when
** alpha * x + y < 0
*/
static void EacpAlphaTest( const shaderProgram_t *sp, float out[4] )
{
	switch ( EacpUniformInt( sp, UNIFORM_ALPHATEST ) )
	{
		case 1:		// alpha == 0
			out[0] = 1.0f;
			out[1] = -1e-9f;
			break;
		case 2:		// alpha >= 0.5
			out[0] = -1.0f;
			out[1] = 0.5f - 1e-7f;
			break;
		case 3:		// alpha < 0.5
			out[0] = 1.0f;
			out[1] = -0.5f;
			break;
		default:
			out[0] = 0.0f;
			out[1] = 1.0f;
			break;
	}
}

/*
** EacpTexCoords
**
** tcGen and tcMod: the stage's, from the cache, for a program with
** USE_TCGEN / USE_TCMOD; otherwise the identity, which ModTexCoords is when
** nothing is set (the program without them reads attr_TexCoord0 as it is).
*/
static void EacpTexCoords( const shaderProgram_t *sp, qboolean tcGenAndMod, qeacpDraw_t *draw )
{
	int k;

	draw->tcGen[0] = 1.0f;

	if ( tcGenAndMod )
	{
		const int tcGen = EacpUniformInt( sp, UNIFORM_TCGEN0 );

		for ( k = 0; k < 8; k++ )
			EacpCopy4( draw->texMatrix[k], EacpUniform( sp, UNIFORM_DIFFUSETEXMATRIX0 + k ), 4, 0.0f );

		draw->tcGen[1] = tcGen == TCGEN_LIGHTMAP ? 1.0f : 0.0f;
		draw->tcGen[2] = tcGen == TCGEN_ENVIRONMENT_MAPPED ? 1.0f : 0.0f;
		draw->tcGen[3] = tcGen == TCGEN_VECTOR ? 1.0f : 0.0f;

		EacpCopy4( draw->tcGenVector0, EacpUniform( sp, UNIFORM_TCGEN0VECTOR0 ), 3, 0.0f );
		EacpCopy4( draw->tcGenVector1, EacpUniform( sp, UNIFORM_TCGEN0VECTOR1 ), 3, 0.0f );
	}
	else
	{
		for ( k = 0; k < 8; k++ )
		{
			draw->texMatrix[k][0] = ( k & 1 ) ? 0.0f : 1.0f;
			draw->texMatrix[k][1] = ( k & 1 ) ? 1.0f : 0.0f;
		}
	}
}

/*
** EacpDeform
**
** u_DeformGen, u_Time, u_DeformParams (five floats) and u_FogEyeT.
*/
static void EacpDeform( const shaderProgram_t *sp, qeacpDraw_t *draw )
{
	const float *params = EacpUniform( sp, UNIFORM_DEFORMPARAMS );

	draw->deform[0] = (float)EacpUniformInt( sp, UNIFORM_DEFORMGEN );
	draw->deform[1] = *EacpUniform( sp, UNIFORM_TIME );
	draw->deform[2] = params[4];
	draw->deform[3] = *EacpUniform( sp, UNIFORM_FOGEYET );

	EacpCopy4( draw->deformParams, params, 4, 0.0f );
}

static void EacpFog( const shaderProgram_t *sp, qeacpDraw_t *draw )
{
	EacpCopy4( draw->fogDistance, EacpUniform( sp, UNIFORM_FOGDISTANCE ), 4, 0.0f );
	EacpCopy4( draw->fogDepth, EacpUniform( sp, UNIFORM_FOGDEPTH ), 4, 0.0f );
}

/*
** EacpLightallVariant
**
** The QEACP_LIGHTALL_* bits of a lit lightall: what GLSL_InitGPUShaders
** defines for it, from its LIGHTDEF_* index and the cvars it reads (latched,
** as the GL programs are, at vid_restart).
*/
static int EacpLightallVariant( int defs )
{
	const int lightType = defs & LIGHTDEF_LIGHTTYPE_MASK;
	const qboolean fastLight = !( r_normalMapping->integer || r_specularMapping->integer );
	int variant = lightType;

	// tr_glsl.c defines USE_MODELMATRIX for both entity bits (5c: the bone
	// one is a skinned IQM's, which has only that one)
	if ( defs & ( LIGHTDEF_ENTITY_VERTEX_ANIMATION | LIGHTDEF_ENTITY_BONE_ANIMATION ) )
		variant |= QEACP_LIGHTALL_MODELMATRIX;

	if ( fastLight )
		return variant | QEACP_LIGHTALL_FASTLIGHT;

	if ( r_normalMapping->integer )
	{
		variant |= QEACP_LIGHTALL_NORMALMAP;

		// USE_PARALLAXMAP, USE_RELIEFMAP and USE_PARALLAXMAP_SHADOWS
		if ( ( defs & LIGHTDEF_USE_PARALLAXMAP ) && r_parallaxMapping->integer
			&& !( defs & ( LIGHTDEF_ENTITY_VERTEX_ANIMATION | LIGHTDEF_ENTITY_BONE_ANIMATION ) ) )
		{
			variant |= QEACP_LIGHTALL_PARALLAX;

			if ( r_parallaxMapping->integer > 1 )
				variant |= QEACP_LIGHTALL_RELIEF;

			if ( r_parallaxMapShadows->integer )
				variant |= QEACP_LIGHTALL_PARALLAXSHADOWS;
		}
	}

	if ( r_specularMapping->integer )
		variant |= QEACP_LIGHTALL_SPECULARMAP;

	if ( lightType == LIGHTDEF_USE_LIGHTMAP && r_deluxeMapping->integer )
		variant |= QEACP_LIGHTALL_DELUXEMAP;

	if ( !r_cubeMapping->integer && r_deluxeSpecular->value > 0.000001f )
		variant |= QEACP_LIGHTALL_DELUXESPEC;

	if ( r_pbr->integer )
		variant |= QEACP_LIGHTALL_PBR;

	if ( r_glossType->integer >= 0 && r_glossType->integer <= 3 )
		variant |= r_glossType->integer << QEACP_LIGHTALL_GLOSS_SHIFT;

	return variant;
}

/*
** EacpResolveProgram
**
** The program the bound GL program is drawn with, and its uniforms from the
** engine's cache. qfalse for a program eacp does not draw (yet).
*/
// 5c: the bone matrices a skinning program was given (GLSL_SetUniformMat4BoneMatrix
// keeps them in the cache like every uniform; glState says how many)
static void EacpBones( const shaderProgram_t *sp, eacpAnim_t *anim )
{
	anim->boneMatrices = EacpUniform( sp, UNIFORM_BONEMATRIX );
	anim->numBones = glState.boneAnimation;
}

/*
** EacpResolveProgram5fA
**
** 5f-A's programs, recognised by address like the rest: SSAO and the depth
** blurs it shares with the sun's mask (RB_DrawSurfs, after the depth
** prepass), the projected shadows (ProjectPshadowVBOGLSL), bokeh
** (RB_BokehBlur) and greyscale (RB_PresentToScreen). qfalse for anything
** else.
*/
static qboolean EacpResolveProgram5fA( const shaderProgram_t *sp, qeacpDraw_t *draw )
{
	// ssao: the linear copy of the view's depth (tr.hdrDepthImage) on
	// TB_COLORMAP, drawn into tr.quarterFbo[0]
	if ( sp == &tr.ssaoShader )
	{
		draw->program = QEACP_PROGRAM_SSAO;
		EacpCopy4( draw->viewInfo, EacpUniform( sp, UNIFORM_VIEWINFO ), 4, 0.0f );
		return qtrue;
	}

	// depthBlur: the image on TB_COLORMAP, tr.hdrDepthImage on TB_LIGHTMAP
	if ( sp >= tr.depthBlurShader && sp < tr.depthBlurShader + ARRAY_LEN( tr.depthBlurShader ) )
	{
		const int index = (int)( sp - tr.depthBlurShader );

		draw->program = QEACP_PROGRAM_DEPTHBLUR;
		draw->variant = ( ( index & 1 ) ? QEACP_DEPTHBLUR_VERTICAL : 0 ) | ( ( index & 2 ) ? QEACP_DEPTHBLUR_NODEPTH : 0 );
		EacpCopy4( draw->viewInfo, EacpUniform( sp, UNIFORM_VIEWINFO ), 4, 0.0f );
		draw->textures[QEACP_TEXTURE_LIGHTMAP] = eacp.boundTextures[TB_LIGHTMAP];
		return qtrue;
	}

	// pshadow (USE_PCF, USE_DISCARD): the shadow map on TB_DIFFUSEMAP is a
	// depth image, so the target holding its plane
	if ( sp == &tr.pshadowShader )
	{
		draw->program = QEACP_PROGRAM_PSHADOW;
		EacpCopy4( draw->lightOrigin, EacpUniform( sp, UNIFORM_LIGHTORIGIN ), 4, 0.0f );
		EacpCopy4( draw->lightForward, EacpUniform( sp, UNIFORM_LIGHTFORWARD ), 3, 0.0f );
		EacpCopy4( draw->lightRight, EacpUniform( sp, UNIFORM_LIGHTRIGHT ), 3, 0.0f );
		EacpCopy4( draw->lightUp, EacpUniform( sp, UNIFORM_LIGHTUP ), 3, 0.0f );
		draw->lightInfo[0] = *EacpUniform( sp, UNIFORM_LIGHTRADIUS );
		draw->depthTextures[QEACP_DEPTH_SCREEN] = EacpDepthPlane( eacp.boundTextures[TB_DIFFUSEMAP] );
		return qtrue;
	}

	// bokeh: FBO_Blit's, with the blur's scale in u_InvTexRes
	if ( sp == &tr.bokehShader )
	{
		draw->program = QEACP_PROGRAM_BOKEH;
		EacpCopy4( draw->color, EacpUniform( sp, UNIFORM_COLOR ), 4, 0.0f );
		EacpCopy4( draw->invTexRes, EacpUniform( sp, UNIFORM_INVTEXRES ), 2, 0.0f );
		return qtrue;
	}

	// greyscale: the render FBO's colour onto the window, its quad in pixels
	// (r_FBufScale turns them into clip space; GLSL_GetShaderHeader prints it
	// with %f, so GL's is rounded to six decimals, and so is this)
	if ( sp == &tr.greyscaleShader )
	{
		draw->program = QEACP_PROGRAM_GREYSCALE;
		draw->greyscale[0] = *EacpUniform( sp, UNIFORM_GREYSCALE );
		draw->fbufScale[0] = (float)atof( va( "%f", 1.0f / (float)glConfig.vidWidth ) );
		draw->fbufScale[1] = (float)atof( va( "%f", 1.0f / (float)glConfig.vidHeight ) );
		return qtrue;
	}

	return qfalse;
}

// r_speeds-like counters of 5f-A's draws (RHI_PrintMemInfo)
static void EacpCount5fA( const qeacpDraw_t *draw )
{
	switch ( draw->program )
	{
		case QEACP_PROGRAM_SSAO:		eacp.ssaoDraws++; break;
		case QEACP_PROGRAM_DEPTHBLUR:	eacp.depthBlurDraws++; break;
		case QEACP_PROGRAM_PSHADOW:		eacp.pshadowDraws++; break;
		case QEACP_PROGRAM_BOKEH:		eacp.bokehDraws++; break;
		case QEACP_PROGRAM_GREYSCALE:	eacp.greyscaleDraws++; break;
		case QEACP_PROGRAM_TEXTURECOLOR:
			if ( draw->variant & QEACP_TEXTURECOLOR_DEPTH )
				eacp.depthBlits++;
			break;
		default:
			break;
	}
}

static qboolean EacpResolveProgram( const shaderProgram_t *sp, qeacpDraw_t *draw, float *lerp, eacpAnim_t *anim )
{
	*lerp = 0.0f;
	Com_Memset( anim, 0, sizeof( *anim ) );

	EacpAlphaTest( sp, draw->alphaTest );

	if ( sp >= tr.genericShader && sp < tr.genericShader + GENERICDEF_COUNT )
	{
		const int defs = (int)( sp - tr.genericShader );

		// skinning: on the GPU only (EacpAnimate), the vao holding the
		// skeleton's bind pose
		if ( defs & GENERICDEF_USE_BONE_ANIMATION )
		{
			anim->boneBit = QEACP_GENERIC_BONEANIM;
			EacpBones( sp, anim );
		}

		if ( defs & GENERICDEF_USE_VERTEX_ANIMATION )
		{
			*lerp = *EacpUniform( sp, UNIFORM_VERTEXLERP );
			anim->vertexBit = QEACP_GENERIC_VERTEXANIM;
		}

		draw->program = QEACP_PROGRAM_GENERIC;
		draw->variant = ( ( defs & GENERICDEF_USE_DEFORM_VERTEXES ) ? QEACP_GENERIC_DEFORM : 0 )
			| ( ( defs & GENERICDEF_USE_RGBAGEN ) ? QEACP_GENERIC_RGBAGEN : 0 )
			| ( ( defs & GENERICDEF_USE_FOG ) ? QEACP_GENERIC_FOG : 0 );

		EacpCopy4( draw->baseColor, EacpUniform( sp, UNIFORM_BASECOLOR ), 4, 0.0f );
		EacpCopy4( draw->vertColor, EacpUniform( sp, UNIFORM_VERTCOLOR ), 4, 0.0f );
		EacpCopy4( draw->localViewOrigin, EacpUniform( sp, UNIFORM_LOCALVIEWORIGIN ), 3, 0.0f );
		EacpTexCoords( sp, ( defs & GENERICDEF_USE_TCGEN_AND_TCMOD ) != 0, draw );
		EacpDeform( sp, draw );

		if ( defs & GENERICDEF_USE_RGBAGEN )
		{
			const int colorGen = EacpUniformInt( sp, UNIFORM_COLORGEN );
			const int alphaGen = EacpUniformInt( sp, UNIFORM_ALPHAGEN );

			draw->rgbaGen[0] = colorGen == CGEN_LIGHTING_DIFFUSE ? 1.0f : 0.0f;
			draw->rgbaGen[1] = alphaGen == AGEN_LIGHTING_SPECULAR ? 1.0f : 0.0f;
			draw->rgbaGen[2] = alphaGen == AGEN_PORTAL ? 1.0f : 0.0f;
			draw->rgbaGen[3] = *EacpUniform( sp, UNIFORM_PORTALRANGE );

			EacpCopy4( draw->ambientLight, EacpUniform( sp, UNIFORM_AMBIENTLIGHT ), 3, 0.0f );
			EacpCopy4( draw->directedLight, EacpUniform( sp, UNIFORM_DIRECTEDLIGHT ), 3, 0.0f );
			EacpCopy4( draw->modelLightDir, EacpUniform( sp, UNIFORM_MODELLIGHTDIR ), 3, 0.0f );
		}

		if ( defs & GENERICDEF_USE_FOG )
		{
			EacpFog( sp, draw );
			EacpCopy4( draw->fogColorMask, EacpUniform( sp, UNIFORM_FOGCOLORMASK ), 4, 0.0f );
		}

		return qtrue;
	}

	if ( sp >= tr.lightallShader && sp < tr.lightallShader + LIGHTDEF_COUNT )
	{
		const int defs = (int)( sp - tr.lightallShader );
		const qboolean lit = ( defs & LIGHTDEF_LIGHTTYPE_MASK ) != 0;

		// 5c: skinned on the GPU, by the program the draw ends up with
		if ( defs & LIGHTDEF_ENTITY_BONE_ANIMATION )
		{
			anim->boneBit = lit ? QEACP_LIGHTALL_BONEANIM : QEACP_GENERIC_BONEANIM;
			EacpBones( sp, anim );
		}

		// every draw of an entity other than the world, the 2D one too
		if ( defs & LIGHTDEF_ENTITY_VERTEX_ANIMATION )
		{
			*lerp = *EacpUniform( sp, UNIFORM_VERTEXLERP );
			anim->vertexBit = lit ? QEACP_LIGHTALL_VERTEXANIM : QEACP_GENERIC_VERTEXANIM;
		}

		EacpCopy4( draw->baseColor, EacpUniform( sp, UNIFORM_BASECOLOR ), 4, 0.0f );
		EacpCopy4( draw->vertColor, EacpUniform( sp, UNIFORM_VERTCOLOR ), 4, 0.0f );
		EacpCopy4( draw->localViewOrigin, EacpUniform( sp, UNIFORM_LOCALVIEWORIGIN ), 3, 0.0f );
		EacpTexCoords( sp, ( defs & LIGHTDEF_USE_TCGEN_AND_TCMOD ) != 0, draw );

		// lightall with no light type is generic without RGBAGEN:
		// CollapseStagesToGLSL makes every colormap stage of a shader script
		// lightall (the console, the menu backgrounds, the sky), and
		// lightall_fp's colour is then diffuse * var_Color
		if ( !( defs & LIGHTDEF_LIGHTTYPE_MASK ) )
		{
			draw->program = QEACP_PROGRAM_GENERIC;
			draw->variant = 0;
			return qtrue;
		}

		draw->program = QEACP_PROGRAM_LIGHTALL;
		draw->variant = EacpLightallVariant( defs );

		// 5e: the main view under the sun (VPF_USESUNLIGHT), with the
		// screen-space shadow mask on TB_SHADOWMAP; lightall_fp reads it only
		// where it does normal and specular lighting (not USE_FAST_LIGHT)
		if ( ( defs & LIGHTDEF_USE_SHADOWMAP ) && r_sunlightMode->integer && !( draw->variant & QEACP_LIGHTALL_FASTLIGHT ) )
		{
			draw->variant |= QEACP_LIGHTALL_SHADOWMAP;

			if ( r_sunlightMode->integer == 2 )
				draw->variant |= QEACP_LIGHTALL_PRIMARYLIGHT;

			EacpCopy4( draw->primaryLightOrigin, EacpUniform( sp, UNIFORM_PRIMARYLIGHTORIGIN ), 4, 0.0f );
			EacpCopy4( draw->primaryLightColor, EacpUniform( sp, UNIFORM_PRIMARYLIGHTCOLOR ), 3, 0.0f );
			EacpCopy4( draw->primaryLightAmbient, EacpUniform( sp, UNIFORM_PRIMARYLIGHTAMBIENT ), 3, 0.0f );
			draw->fbufScale[0] = 1.0f / (float)glConfig.vidWidth;
			draw->fbufScale[1] = 1.0f / (float)glConfig.vidHeight;
			draw->textures[QEACP_TEXTURE_SHADOWMAP] = eacp.boundTextures[TB_SHADOWMAP];
		}

		Com_Memcpy( draw->modelMatrix, EacpUniform( sp, UNIFORM_MODELMATRIX ), sizeof( draw->modelMatrix ) );
		EacpCopy4( draw->viewOrigin, EacpUniform( sp, UNIFORM_VIEWORIGIN ), 3, 0.0f );
		EacpCopy4( draw->lightOrigin, EacpUniform( sp, UNIFORM_LIGHTORIGIN ), 4, 0.0f );
		draw->lightInfo[0] = *EacpUniform( sp, UNIFORM_LIGHTRADIUS );
		draw->lightInfo[1] = r_deluxeSpecular->value;
		draw->lightInfo[3] = r_parallaxMapOffset->value;
		EacpCopy4( draw->ambientLight, EacpUniform( sp, UNIFORM_AMBIENTLIGHT ), 3, 0.0f );
		EacpCopy4( draw->directedLight, EacpUniform( sp, UNIFORM_DIRECTEDLIGHT ), 3, 0.0f );
		EacpCopy4( draw->normalScale, EacpUniform( sp, UNIFORM_NORMALSCALE ), 4, 0.0f );
		EacpCopy4( draw->specularScale, EacpUniform( sp, UNIFORM_SPECULARSCALE ), 4, 0.0f );
		EacpCopy4( draw->enableTextures, EacpUniform( sp, UNIFORM_ENABLETEXTURES ), 4, 0.0f );

		// 5f-B: the environment cube (USE_CUBEMAP, which GL defines on every lit,
		// not fast-light lightall while r_cubeMapping is on). Its term is the
		// cube times u_EnableTextures.w, which RB_IterateStagesGeneric sets for
		// a surface with a cubemap outside the cubemap views (VPF_NOCUBEMAPS) and
		// ForwardDlight zeroes: a draw without it, or with no cube on
		// TB_CUBEMAP, adds nothing, and is the variant without the bit.
		if ( r_cubeMapping->integer && !( draw->variant & QEACP_LIGHTALL_FASTLIGHT ) && draw->enableTextures[3] != 0.0f )
		{
			const GLuint cube = eacp.boundCubes[TB_CUBEMAP];
			const eacpTexture_t *c = EacpTexture( cube );

			if ( c && c->cube && c->defined )
			{
				draw->variant |= QEACP_LIGHTALL_CUBEMAP;

				if ( r_cubeMapping->integer == 2 )
					draw->variant |= QEACP_LIGHTALL_BOXPARALLAX;

				draw->cubeTexture = cube;
				EacpCopy4( draw->cubeMapInfo, EacpUniform( sp, UNIFORM_CUBEMAPINFO ), 4, 0.0f );
				draw->lightInfo[2] = EacpRoughnessMips();
				eacp.cubeMapDraws++;
			}
		}

		draw->textures[QEACP_TEXTURE_LIGHTMAP] = eacp.boundTextures[TB_LIGHTMAP];
		draw->textures[QEACP_TEXTURE_NORMAL] = eacp.boundTextures[TB_NORMALMAP];
		draw->textures[QEACP_TEXTURE_DELUXE] = eacp.boundTextures[TB_DELUXEMAP];
		draw->textures[QEACP_TEXTURE_SPECULAR] = eacp.boundTextures[TB_SPECULARMAP];
		return qtrue;
	}

	if ( sp >= tr.fogShader && sp < tr.fogShader + FOGDEF_COUNT )
	{
		const int defs = (int)( sp - tr.fogShader );

		if ( defs & FOGDEF_USE_BONE_ANIMATION )
		{
			anim->boneBit = QEACP_FOG_BONEANIM;
			EacpBones( sp, anim );
		}

		if ( defs & FOGDEF_USE_VERTEX_ANIMATION )
		{
			*lerp = *EacpUniform( sp, UNIFORM_VERTEXLERP );
			anim->vertexBit = QEACP_FOG_VERTEXANIM;
		}

		draw->program = QEACP_PROGRAM_FOGPASS;
		draw->variant = ( defs & FOGDEF_USE_DEFORM_VERTEXES ) ? QEACP_FOG_DEFORM : 0;

		EacpDeform( sp, draw );
		EacpFog( sp, draw );
		EacpCopy4( draw->color, EacpUniform( sp, UNIFORM_COLOR ), 4, 0.0f );
		return qtrue;
	}

	if ( sp >= tr.dlightShader && sp < tr.dlightShader + DLIGHTDEF_COUNT )
	{
		const int defs = (int)( sp - tr.dlightShader );

		draw->program = QEACP_PROGRAM_DLIGHT;
		draw->variant = ( defs & DLIGHTDEF_USE_DEFORM_VERTEXES ) ? QEACP_DLIGHT_DEFORM : 0;

		EacpDeform( sp, draw );
		EacpCopy4( draw->color, EacpUniform( sp, UNIFORM_COLOR ), 4, 0.0f );
		EacpCopy4( draw->dlightInfo, EacpUniform( sp, UNIFORM_DLIGHTINFO ), 4, 0.0f );
		return qtrue;
	}

	if ( sp == &tr.textureColorShader )
	{
		draw->program = QEACP_PROGRAM_TEXTURECOLOR;
		EacpCopy4( draw->color, EacpUniform( sp, UNIFORM_COLOR ), 4, 0.0f );

		// 5f-A: a depth image blitted into a colour target (tr.renderDepthImage
		// into tr.hdrDepthImage for SSAO and the depth blurs) samples its plane
		if ( EacpIsDepthImage( eacp.boundTextures[TB_COLORMAP] ) )
		{
			draw->variant = QEACP_TEXTURECOLOR_DEPTH;
			draw->depthTextures[QEACP_DEPTH_SCREEN] = EacpDepthPlane( eacp.boundTextures[TB_COLORMAP] );
		}

		return qtrue;
	}

	// the HDR chain (5d): RB_ToneMap's two programs, with the levels image
	// on TB_LEVELSMAP
	if ( sp == &tr.tonemapShader )
	{
		draw->program = QEACP_PROGRAM_TONEMAP;
		draw->variant = r_pbr->integer ? QEACP_TONEMAP_PBR : 0;
		EacpCopy4( draw->color, EacpUniform( sp, UNIFORM_COLOR ), 4, 0.0f );
		EacpCopy4( draw->autoExposureMinMax, EacpUniform( sp, UNIFORM_AUTOEXPOSUREMINMAX ), 2, 0.0f );
		EacpCopy4( draw->toneMinAvgMaxLinear, EacpUniform( sp, UNIFORM_TONEMINAVGMAXLINEAR ), 3, 0.0f );
		draw->textures[QEACP_TEXTURE_LIGHTMAP] = eacp.boundTextures[TB_LEVELSMAP];
		return qtrue;
	}

	if ( sp >= tr.calclevels4xShader && sp < tr.calclevels4xShader + 2 )
	{
		draw->program = QEACP_PROGRAM_CALCLEVELS;
		draw->variant = ( r_pbr->integer ? QEACP_CALCLEVELS_PBR : 0 )
			| ( sp == &tr.calclevels4xShader[0] ? QEACP_CALCLEVELS_FIRSTPASS : 0 );
		EacpCopy4( draw->invTexRes, EacpUniform( sp, UNIFORM_INVTEXRES ), 2, 0.0f );
		return qtrue;
	}

	// 5e: the sun's screen-space shadow mask (RB_DrawSurfs, after the depth
	// prepass): the view's depth on TB_COLORMAP and the cascades on
	// TB_SHADOWMAP..4, all depth images, so the targets holding their planes
	if ( sp == &tr.shadowmaskShader )
	{
		static const int units[QEACP_DEPTH_COUNT] = { TB_COLORMAP, TB_SHADOWMAP, TB_SHADOWMAP2, TB_SHADOWMAP3, TB_SHADOWMAP4 };
		const qboolean cascade = r_shadowCascadeZFar->integer != 0;
		int k;

		draw->program = QEACP_PROGRAM_SHADOWMASK;
		draw->variant = ( r_shadowFilter->integer >= 1 ? QEACP_SHADOWMASK_FILTER : 0 )
			| ( r_shadowFilter->integer >= 2 ? QEACP_SHADOWMASK_FILTER2 : 0 )
			| ( cascade ? QEACP_SHADOWMASK_CASCADE : 0 );

		for ( k = 0; k < QEACP_DEPTH_COUNT; k++ )
		{
			if ( k > QEACP_DEPTH_CASCADE1 && !cascade )
				break;

			draw->depthTextures[k] = EacpDepthPlane( eacp.boundTextures[units[k]] );
		}

		for ( k = 0; k < 4; k++ )
			Com_Memcpy( draw->shadowMvp[k], EacpUniform( sp, UNIFORM_SHADOWMVP + k ), sizeof( draw->shadowMvp[k] ) );

		EacpCopy4( draw->viewOrigin, EacpUniform( sp, UNIFORM_VIEWORIGIN ), 3, 0.0f );
		EacpCopy4( draw->viewForward, EacpUniform( sp, UNIFORM_VIEWFORWARD ), 3, 0.0f );
		EacpCopy4( draw->viewLeft, EacpUniform( sp, UNIFORM_VIEWLEFT ), 3, 0.0f );
		EacpCopy4( draw->viewUp, EacpUniform( sp, UNIFORM_VIEWUP ), 3, 0.0f );
		EacpCopy4( draw->viewInfo, EacpUniform( sp, UNIFORM_VIEWINFO ), 4, 0.0f );
		draw->shadowInfo[0] = 2.0f / r_shadowMapSize->value;
		return qtrue;
	}

	return EacpResolveProgram5fA( sp, draw );
}

/*
** EacpGeometry
**
** Where the draw's vertices come from: a static vao's GPU copy, the stream
** the previous draw wrote (the next stage of the same tess flush), or a
** fresh gather. qfalse when there is nothing valid to draw.
*/
static qboolean EacpGeometry( qeacpDraw_t *draw, int numIndexes, int firstIndex, int indexSize, float lerp,
	const eacpAnim_t *anim )
{
	const vao_t *vao = eacp.vao;
	const eacpBuffer_t *vb = EacpBuffer( vao->vertexesVBO );
	const eacpBuffer_t *ib = EacpBuffer( vao->indexesIBO );
	const uint32_t attribs = vao == tess.vao ? glState.vertexAttribsEnabled : 0;
	eacpStreamed_t *s = &eacp.streamed;
	int numVertices;

	if ( !vb || !ib || numIndexes <= 0 || firstIndex < 0 || ( firstIndex + numIndexes ) * indexSize > ib->size )
		return qfalse;

	draw->numIndices = numIndexes;

	// 5c: GPU animation, from the static copy and its side buffer
	if ( vao != tess.vao && indexSize == (int)sizeof( glIndex_t ) && EacpAnimate( vao, anim, lerp, draw ) )
	{
		draw->firstIndex = firstIndex;
		draw->indexSize = indexSize;
		eacp.staticDraws++;
		return qtrue;
	}

	// skinning has no CPU path here (the engine skins on the CPU itself when
	// told there are no bones: r_eacpGpuAnimation 0)
	if ( anim->boneBit && anim->numBones > 0 )
		return qfalse;

	if ( vao != tess.vao && indexSize == (int)sizeof( glIndex_t ) )
	{
		const unsigned int geometry = EacpStaticVao( vao, lerp );

		if ( geometry )
		{
			draw->geometry = geometry;
			draw->firstIndex = firstIndex;
			draw->indexSize = indexSize;
			eacp.staticDraws++;
			return qtrue;
		}
	}

	if ( s->serial && s->serial == QEacpR_StreamSerial() && s->vao == vao
		&& s->vertexGeneration == vb->generation && s->indexGeneration == ib->generation
		&& s->attribsEnabled == attribs && s->firstIndex == firstIndex && s->numIndexes == numIndexes
		&& s->indexSize == indexSize && s->lerp == lerp
		&& !memcmp( s->attribExtra, vb->attribExtra, sizeof( s->attribExtra ) ) )
	{
		draw->reuseStream = 1;
		draw->numVertices = s->numVertices;
		eacp.reusedDraws++;
		return qtrue;
	}

	s->serial = 0;

	numVertices = EacpGather( vao, numIndexes, firstIndex, indexSize, lerp );

	if ( !numVertices )
		return qfalse;

	draw->vertices = eacp.vertices;
	draw->numVertices = numVertices;
	draw->indices = eacp.indices;

	s->serial = QEacpR_StreamSerial();
	s->vao = vao;
	s->vertexGeneration = vb->generation;
	s->indexGeneration = ib->generation;
	s->attribsEnabled = attribs;
	s->firstIndex = firstIndex;
	s->numIndexes = numIndexes;
	s->indexSize = indexSize;
	s->lerp = lerp;
	Com_Memcpy( s->attribExtra, vb->attribExtra, sizeof( s->attribExtra ) );
	s->numVertices = numVertices;

	eacp.streamedDraws++;
	return qtrue;
}

void RHI_DrawIndexed( int numIndexes, int firstIndex, int indexSize )
{
	shaderProgram_t *sp = ( eacp.program && eacp.program < QEACP_MAX_PROGRAMS ) ? eacp.programs[eacp.program] : NULL;
	eacpTexture_t *t;
	qeacpDraw_t draw;
	int k;
	float lerp = 0.0f;
	eacpAnim_t anim;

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

	if ( !EacpResolveProgram( sp, &draw, &lerp, &anim ) )
	{
		eacp.skippedDraws++;
		return;
	}

	// GL's clip z is [-w, w] and eacp's [0, w]: z' = (z + w) / 2, on the
	// matrix's third row (column-major: element c * 4 + 2)
	Com_Memcpy( draw.mvp, EacpUniform( sp, UNIFORM_MODELVIEWPROJECTIONMATRIX ), sizeof( draw.mvp ) );

	for ( k = 0; k < 4; k++ )
		draw.mvp[k * 4 + 2] = 0.5f * ( draw.mvp[k * 4 + 2] + draw.mvp[k * 4 + 3] );

	// 5f-B: into a cube face, clip y negated (the matrix's second row). GL
	// puts a face's texel row 0 at the viewport's bottom, eacp at its top, and
	// a cube is sampled by texel rows; the winding this reverses, the
	// pipeline reverses back (its front face, key bit 63).
	if ( eacp.boundFace >= 0 )
	{
		for ( k = 0; k < 4; k++ )
			draw.mvp[k * 4 + 1] = -draw.mvp[k * 4 + 1];

		eacp.cubeFaceDraws++;
	}

	// 5e: a depth-fill draw of the sun's cascades, clamped as GL's depth clamp
	// would (the prepass draws with the generic programs only: lightall stages
	// with no light type)
	if ( eacp.depthClamp && draw.program == QEACP_PROGRAM_GENERIC )
	{
		draw.variant |= QEACP_GENERIC_DEPTHCLAMP;
		eacp.depthClampDraws++;
	}

	// a flare whose visibility the GPU keeps (RHI_TestFlaresOnGpu)
	if ( eacp.flareSlotPlusOne && draw.program == QEACP_PROGRAM_GENERIC )
	{
		draw.program = QEACP_PROGRAM_FLARE;
		draw.variant = 0;
		draw.flare[0] = (float)( eacp.flareSlotPlusOne - 1 );
	}

	if ( draw.program == QEACP_PROGRAM_SHADOWMASK )
		eacp.shadowMaskDraws++;

	// fogpass samples nothing, and shadowmask's TB_COLORMAP is a depth image
	// (draw.depthTextures), as are the pshadow's and a depth blit's (5f-A)
	draw.textures[QEACP_TEXTURE_DIFFUSE] = ( draw.program == QEACP_PROGRAM_FOGPASS || draw.program == QEACP_PROGRAM_SHADOWMASK
		|| draw.program == QEACP_PROGRAM_PSHADOW
		|| ( draw.program == QEACP_PROGRAM_TEXTURECOLOR && ( draw.variant & QEACP_TEXTURECOLOR_DEPTH ) ) )
		? 0 : eacp.boundTextures[TB_DIFFUSEMAP];

	EacpCount5fA( &draw );
	t = EacpTexture( draw.textures[QEACP_TEXTURE_DIFFUSE] );

	if ( t && t->defined )
		draw.sampling = ( t->linear ? QEACP_SAMPLING_LINEAR : 0 ) | ( t->repeat ? QEACP_SAMPLING_REPEAT : 0 );
	else
		draw.textures[QEACP_TEXTURE_DIFFUSE] = 0;

	// a render target's row 0 is GL's top row: FBO_Blit's GL texture
	// coordinates are flipped for it (plan.md section 4)
	draw.texFlip[0] = ( t && t->defined && t->renderTarget ) ? -1.0f : 1.0f;
	draw.texFlip[1] = ( t && t->defined && t->renderTarget ) ? 1.0f : 0.0f;

	for ( k = QEACP_TEXTURE_LIGHTMAP; k < QEACP_TEXTURE_COUNT; k++ )
	{
		const eacpTexture_t *other = EacpTexture( draw.textures[k] );

		if ( !other || !other->defined )
			draw.textures[k] = 0;
	}

	draw.stateBits = glState.glStateBits & ~GLS_ATEST_BITS;
	draw.cull = eacp.cull;
	draw.polygonOffset = eacp.polygonOffset;
	draw.offsetFactor = r_offsetFactor->value;
	draw.offsetUnits = r_offsetUnits->value;
	draw.colorMask = eacp.colorMask;

	if ( !EacpGeometry( &draw, numIndexes, firstIndex, indexSize, lerp, &anim ) )
	{
		if ( anim.boneBit && anim.numBones > 0 )
			eacp.skippedDraws++;
		return;
	}

	if ( eacp.logDraws && eacp.logDraws->integer > 0 )
	{
		static const qeacpVertex_t none = { { 0.0f } };
		const qeacpVertex_t *v0 = draw.vertices ? &draw.vertices[0] : &none;

		ri.Printf( PRINT_ALL, "eacp draw: prog %d var 0x%x tex %u (%dx%d) lm %u samp %d bits 0x%x cull %d idx %d vtx %d "
			"geom %u reuse %d v0 (%g %g %g) st (%g %g) col (%g %g %g %g) base (%g %g %g %g) vert (%g %g %g %g) "
			"tm0 (%g %g %g %g) tm1 (%g %g %g %g) at (%g %g) def (%g %g %g %g)\n",
			draw.program, draw.variant, draw.textures[QEACP_TEXTURE_DIFFUSE], t ? t->width : 0, t ? t->height : 0,
			draw.textures[QEACP_TEXTURE_LIGHTMAP], draw.sampling, draw.stateBits, draw.cull,
			numIndexes, draw.numVertices, draw.geometry, draw.reuseStream,
			v0->xyz[0], v0->xyz[1], v0->xyz[2], v0->st0[0], v0->st0[1],
			v0->color[0], v0->color[1], v0->color[2], v0->color[3],
			draw.baseColor[0], draw.baseColor[1], draw.baseColor[2], draw.baseColor[3],
			draw.vertColor[0], draw.vertColor[1], draw.vertColor[2], draw.vertColor[3],
			draw.texMatrix[0][0], draw.texMatrix[0][1], draw.texMatrix[0][2], draw.texMatrix[0][3],
			draw.texMatrix[1][0], draw.texMatrix[1][1], draw.texMatrix[1][2], draw.texMatrix[1][3],
			draw.alphaTest[0], draw.alphaTest[1],
			draw.deform[0], draw.deform[1], draw.deform[2], draw.deform[3] );

		if ( draw.numBones || draw.animation[0] || draw.animation[1] || draw.animation[2] )
			ri.Printf( PRINT_ALL, "eacp draw: animated on the GPU: frames (%g %g) lerp %g bones %d\n",
				draw.animation[0], draw.animation[1], draw.animation[2], draw.numBones );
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

int RHI_CreateProgram( shaderProgram_t *program, int attribs )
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

/*
====================================================================

RENDER TARGETS

FBOs (5d). An FBO is a record of what was attached to it (eacpFbo_t, by
FBO_t::frameBuffer, which is the FBO's index + 1): its colour attachment 0 -
an image, or a renderbuffer, which is a texture slot of its own here - and
its depth, an image or a renderbuffer.

A colour image becomes an eacp render target the first time an FBO draws into
it (EacpTargetEnsure), and every target has a depth plane of its own. A depth
image is not a texture: it is the depth plane of the first target it was
attached beside (eacpTexture_t::depthOwner), and an FBO that attaches it
with another colour image draws with that target's plane
(RenderPassDescriptor::depthTarget), so FBOs sharing a depth image share it
here too (tr.renderFbo and tr.screenScratchFbo share tr.renderDepthImage).

Only colour attachment 0 is drawn into; no FBO of the engine has more.

====================================================================
*/

static eacpFbo_t *EacpFbo( const FBO_t *fbo )
{
	if ( !fbo || fbo->frameBuffer == 0 || fbo->frameBuffer > MAX_FBOS )
		return NULL;

	return &eacp.fbos[fbo->frameBuffer];
}

/*
** EacpFboTarget
**
** The texture an FBO draws into, made a target if it is not one yet, and the
** one whose depth plane it takes. qfalse when it has no colour to draw into
** (a depth-only FBO: the shadow maps' are 5e/5f's).
*/
static qboolean EacpFboTarget( const FBO_t *fbo, GLuint *color, GLuint *depth )
{
	eacpFbo_t *f = EacpFbo( fbo );
	eacpTexture_t *t;

	*color = *depth = 0;

	if ( !f || !f->color )
		return qfalse;

	t = EacpTexture( f->color );
	*color = EacpTargetEnsure( f->color, t ? t->samples : 1 );

	if ( !*color )
		return qfalse;

	*depth = *color;

	if ( f->depthImage && !f->depthBuffer )
	{
		eacpTexture_t *d = EacpTexture( f->depthImage );

		if ( d && d->depthOwner && d->depthOwner != *color && EacpTargetEnsure( d->depthOwner, 1 ) )
			*depth = d->depthOwner;
	}

	return qtrue;
}

void RHI_CreateFramebuffer( FBO_t *fbo )
{
	fbo->frameBuffer = fbo->index + 1;

	if ( fbo->frameBuffer <= MAX_FBOS )
		Com_Memset( &eacp.fbos[fbo->frameBuffer], 0, sizeof( eacp.fbos[0] ) );
}

void RHI_DeleteFramebuffer( FBO_t *fbo )
{
	eacpFbo_t *f = EacpFbo( fbo );
	int i;

	// the renderbuffers are texture slots of the FBO's own
	for ( i = 0; i < 16; i++ )
	{
		if ( fbo->colorBuffers[i] )
		{
			GLuint texture = fbo->colorBuffers[i];
			RHI_DeleteTexture( &texture );
			fbo->colorBuffers[i] = 0;
		}
	}

	if ( f )
		Com_Memset( f, 0, sizeof( *f ) );

	fbo->frameBuffer = 0;
}

qboolean RHI_CheckFramebuffer( const FBO_t *fbo )
{
	return EacpFbo( fbo ) != NULL;
}

void RHI_FramebufferCreateBuffer( FBO_t *fbo, int format, int index, int multisample )
{
	eacpFbo_t *f = EacpFbo( fbo );
	eacpTexture_t *t;

	if ( !f )
		return;

	if ( EacpIsDepthFormat( format ) || format == GL_STENCIL_INDEX8 )
	{
		// a depth (or packed depth-stencil) renderbuffer is the colour
		// target's own plane; stencil alone is r_measureOverdraw's. 5e: its
		// plane may be blitted out (the MSAA tr.renderFbo's depth resolve),
		// which reads it, so it is sampleable
		f->depthBuffer = qtrue;

		if ( f->color )
			EacpWantDepthSampling( f->color );
		return;
	}

	if ( index < 0 || index >= 16 )
		return;

	// a colour renderbuffer: a texture slot that is a target from the start,
	// multisampled when asked (the MSAA tr.renderFbo)
	if ( !fbo->colorBuffers[index] )
		RHI_CreateTexture( &fbo->colorBuffers[index] );

	t = EacpTexture( fbo->colorBuffers[index] );

	if ( !t )
		return;

	if ( t->defined && ( t->width != fbo->width || t->height != fbo->height || t->format != EacpFormat( format )
		|| t->samples != ( multisample > 1 ? multisample : 1 ) ) )
		t->defined = qfalse;

	t->width = fbo->width;
	t->height = fbo->height;
	t->levels = 1;
	t->internalFormat = format;
	t->format = EacpFormat( format );
	t->renderTarget = qtrue;
	t->samples = multisample > 1 ? multisample : 1;
	t->linear = qfalse;
	t->repeat = qfalse;

	fbo->colorFormat = format;

	if ( index == 0 )
	{
		f->color = fbo->colorBuffers[index];

		if ( f->depthBuffer || f->depthImage )
			EacpWantDepthSampling( f->color );
	}
}

void RHI_FramebufferAttachImage( FBO_t *fbo, image_t *image, GLenum attachment, GLuint cubemapside )
{
	eacpFbo_t *f = EacpFbo( fbo );
	int index = attachment - GL_COLOR_ATTACHMENT0;

	if ( index >= 0 && index <= 15 )
		fbo->colorImage[index] = image;

	if ( !f || !image )
		return;

	if ( attachment == GL_DEPTH_ATTACHMENT )
	{
		eacpTexture_t *d = EacpTexture( image->texnum );

		f->depthImage = image->texnum;

		// the first target it is attached beside owns its plane, which (5e)
		// is sampleable: a depth image is there to be read (the sun's
		// cascades, the view's depth under the shadow mask)
		if ( d && !d->depthOwner && f->color )
		{
			d->depthOwner = f->color;
			EacpWantDepthSampling( f->color );
		}

		return;
	}

	if ( index != 0 )
		return;

	f->color = image->texnum;

	// 5f-B: a cube face (r_cubeMapping's tr.renderCubeFbo, re-attached for
	// each face's view by RB_BeginDrawingView and RB_ExportCubemaps), drawn
	// into with the face's own depth plane (the FBO's depth renderbuffer)
	f->cubeFace = ( image->flags & IMGFLAG_CUBEMAP ) ? qtrue : qfalse;
	f->face = (int)cubemapside;

	// GL draws into what is attached now, the FBO being bound or not
	if ( f->cubeFace && glState.currentFBO == fbo )
		RHI_BindFramebuffer( fbo );
}

// QEacpR_BindTarget, remembered (5e: the depth copy reads the bound
// framebuffer's plane)
static void EacpBindTarget( GLuint color, GLuint depth )
{
	eacp.boundColor = color;
	eacp.boundDepth = depth;
	eacp.boundFace = -1;
	QEacpR_BindTarget( color, depth );
}

void RHI_BindFramebuffer( FBO_t *fbo )
{
	eacpFbo_t *f = fbo ? EacpFbo( fbo ) : NULL;
	GLuint color, depth;

	// 5f-B: a face of a cube, with a depth plane per face
	if ( f && f->cubeFace )
	{
		if ( EacpCubeEnsure( f->color, qtrue ) )
		{
			eacp.boundColor = f->color;
			eacp.boundDepth = 0;
			eacp.boundFace = f->face;
			QEacpR_BindCubeFace( f->color, f->face );
		}
		else
		{
			EacpBindTarget( 0, 0 );
		}
		return;
	}

	if ( fbo && EacpFboTarget( fbo, &color, &depth ) )
		EacpBindTarget( color, depth );
	else
		EacpBindTarget( 0, 0 );
}

void RHI_BlitFramebuffer( const FBO_t *src, ivec4_t srcBox, const FBO_t *dst, ivec4_t dstBox, int buffers, int filter )
{
	GLuint srcColor = 0, srcDepth = 0, dstColor = 0, dstDepth = 0;
	const qboolean srcOk = !src || EacpFboTarget( src, &srcColor, &srcDepth );
	const qboolean dstOk = !dst || EacpFboTarget( dst, &dstColor, &dstDepth );

	if ( ( buffers & GL_COLOR_BUFFER_BIT ) && srcOk && dstOk )
		QEacpR_BlitTarget( srcColor, srcBox, dstColor, dstDepth, dstBox, filter == GL_LINEAR );

	// 5e: depth, the MSAA depth resolve (tr.renderFbo into tr.msaaResolveFbo
	// after the depth prepass), read by the sun's shadow mask and SSAO through
	// tr.renderDepthImage: whole planes of one size, as the engine blits them,
	// skipped when nothing will read it
	if ( ( buffers & GL_DEPTH_BUFFER_BIT ) && srcOk && dstOk && EacpViewDepthIsRead()
		&& srcBox[0] == 0 && srcBox[1] == 0 && dstBox[0] == 0 && dstBox[1] == 0
		&& srcBox[2] == dstBox[2] && srcBox[3] == dstBox[3] )
	{
		QEacpR_CopyDepth( srcDepth ? srcDepth : srcColor, dstColor, dstDepth );
		eacp.depthCopies++;
	}

	// glBlitFramebuffer leaves the window bound (FBO_FastBlit says so)
	EacpBindTarget( 0, 0 );
}

int RHI_GetMaxSamples( void )
{
	return QEacpR_MaxSamples();
}

int RHI_GetSupportedSamples( int requested )
{
	return QEacpR_SupportedSamples( requested );
}

/*
====================================================================

READBACK AND QUERIES

====================================================================
*/

qboolean RHI_SupportsReadback( void )
{
	return QEacpR_SupportsReadback() ? qtrue : qfalse;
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
	else if ( eacp.boundFace >= 0 )
		eacp.cubeFaceReads++;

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

/*
** 5f-A: GL's occlusion queries, which only the sun rays ask for (R_InitQueries
** with r_drawSunRays: two, one per frame, each read the frame after it was
** recorded). glRefConfig.occlusionQuery says whether eacp has them; each id is
** a query set of its own in the C++ half (QEacpR_BeginQuery).
*/
void RHI_CreateQueries( int count, GLuint *queries )
{
	int i;

	for ( i = 0; i < count; i++ )
		queries[i] = ++eacp.nextQuery;
}

void RHI_DeleteQueries( int count, GLuint *queries )
{
	int i;

	for ( i = 0; i < count; i++ )
	{
		if ( queries[i] )
			QEacpR_DeleteQuery( queries[i] );

		queries[i] = 0;
	}
}

void RHI_BeginOcclusionQuery( GLuint query )
{
	if ( !query )
		return;

	QEacpR_BeginQuery( query );
	eacp.queriesRecorded++;
}

void RHI_EndOcclusionQuery( void )
{
	QEacpR_EndQuery();
}

// QEacpR_QueryResult waits for the frame that wrote the query, as GL's
// glGetQueryObjectuiv(GL_QUERY_RESULT) does

GLuint RHI_GetQueryResult( GLuint query )
{
	return query ? QEacpR_QueryResult( query ) : 0;
}

// 5c: the flares, through occlusion queries rather than the depth readback
// (which RHI_ReadPixels cannot do: the depth plane is not readable)
qboolean RHI_TestDepths( int count, const int *xy, const float *depths, qboolean *visible )
{
	static int answers[256];
	int i, done;

	for ( done = 0; done < count; done += ARRAY_LEN( answers ) )
	{
		const int n = MIN( count - done, (int)ARRAY_LEN( answers ) );

		if ( !QEacpR_TestDepths( n, xy + done * 2, depths + done, answers ) )
			return qfalse;

		for ( i = 0; i < n; i++ )
			visible[done + i] = answers[i] ? qtrue : qfalse;
	}

	eacp.flareTests += count;
	return qtrue;
}

qboolean RHI_TestFlaresOnGpu( int count, const int *slots, const int *xy, const float *depths,
	const float *steps, const qboolean *resets, float startStep )
{
	static int resetAnswers[256];
	int i;

	if ( count <= 0 || count > (int)ARRAY_LEN( resetAnswers ) )
		return qfalse;

	for ( i = 0; i < count; i++ )
		resetAnswers[i] = resets[i] ? 1 : 0;

	if ( !QEacpR_TestFlaresOnGpu( count, slots, xy, depths, steps, resetAnswers, startStep ) )
		return qfalse;

	eacp.gpuFlareTests += count;
	return qtrue;
}

void RHI_SetFlareSlot( int slot )
{
	eacp.flareSlotPlusOne = slot >= 0 ? slot + 1 : 0;
}
