/*
===========================================================================
tr_eacp_bridge.h - the door between renderergl2's eacp backend halves.

The renderer is C, and its headers (tr_local.h, q_shared.h, tr_gltypes.h) are never
included into C++: they have no __cplusplus guards and their macros collide
with eacp's. So the eacp backend is two halves with this plain-C interface
between them, the same rule code/eacp/eacp_bridge.h applies to the engine:

  - tr_rhi_eacp.c (C) implements tr_rhi.h. It sees the engine - vao_t,
    shaderProgram_t, glState, the GL enums - and turns each RHI call into
    what the GPU needs: GL texture formats become RGBA8 rows, vertex
    attributes become qeacpVertex_t, the program in use and its uniform
    cache become one qeacpDraw_t, GL's bottom-left rectangles stay as they
    are (the C++ half flips them).
  - tr_rhi_eacp.cpp (C++) owns the eacp objects: the textures, the frame
    target, the passes, the shader programs and their pipelines.

Every function here is implemented in C++ and called from C. Nothing in this
file is GL: rectangles are GL's (origin bottom-left, as the engine computes
them) because that is what the engine has, and the conversion to eacp's
top-left origin is the C++ half's single job in that direction.
===========================================================================
*/
#ifndef TR_EACP_BRIDGE_H
#define TR_EACP_BRIDGE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
-----------------------------------------------------------------------------
The one vertex format every eacp program reads. The C half gathers it out of
the bound vao's buffers, whatever their layout (tess's separate arrays, a
static vao's interleaved srfVert_t, VaoCache), converting the packed types
(normalised shorts, unsigned short colours) to float. Attributes the vao has
disabled read GL's default current value, (0, 0, 0, 1).
-----------------------------------------------------------------------------
*/
typedef struct {
	float	xyz[3];
	float	st0[2];		/* attr_TexCoord0 */
	float	st1[2];		/* attr_TexCoord1 (lightmap) */
	float	color[4];	/* attr_Color, 0..1 */
	float	normal[3];	/* attr_Normal */
	float	tangent[4];	/* attr_Tangent, w the bitangent's sign */
	float	lightdir[3];	/* attr_LightDirection */
} qeacpVertex_t;

/* Programs the backend can draw with; anything else is skipped. */
enum {
	QEACP_PROGRAM_GENERIC,		/* tr.genericShader[], and unlit tr.lightallShader[] */
	QEACP_PROGRAM_TEXTURECOLOR,	/* tr.textureColorShader */
	QEACP_PROGRAM_LIGHTALL,		/* lit tr.lightallShader[]: lightmap, vector, vertex */
	QEACP_PROGRAM_FOGPASS,		/* tr.fogShader[] */
	QEACP_PROGRAM_DLIGHT,		/* tr.dlightShader[] */
	QEACP_PROGRAM_TONEMAP,		/* tr.tonemapShader (5d) */
	QEACP_PROGRAM_CALCLEVELS,	/* tr.calclevels4xShader[] (5d) */
	QEACP_PROGRAM_SHADOWMASK,	/* tr.shadowmaskShader (5e) */

	/* 5f-A: ids from 8 up, in ascending order (5f-B numbers its programs
	   from the top of the key's range, QEACP_PROGRAM_COUNT - 1, down) */
	QEACP_PROGRAM_DEPTHBLUR = 8,	/* tr.depthBlurShader[]: SSAO's and the sun mask's blurs */
	QEACP_PROGRAM_SSAO = 9,			/* tr.ssaoShader */
	QEACP_PROGRAM_PSHADOW = 10,		/* tr.pshadowShader: r_shadows 4's projection */
	QEACP_PROGRAM_BOKEH = 11,		/* tr.bokehShader */
	QEACP_PROGRAM_GREYSCALE = 12,	/* tr.greyscaleShader: r_greyscale */

	/* a flare (tr.flareShader's generic stage) scaled by its slot's
	   intensity in the GPU's visibility state (QEacpR_TestFlaresOnGpu) */
	QEACP_PROGRAM_FLARE = 13,

	/* what the pipeline key's 7 program bits hold (tr_rhi_eacp.cpp's
	   pipelineKey): ids are any of 0 .. QEACP_PROGRAM_COUNT - 1 */
	QEACP_PROGRAM_COUNT = 128
};

/*
Each program's permutations: what the GLSL decides with #ifdefs, the EDSL
program decides with a C++ if while define() records the graph (plan.md
section 4), so each set of bits is a program of its own. Values that change
from draw to draw are uniforms instead.
*/

/* generic */
#define QEACP_GENERIC_DEFORM		0x0001	/* USE_DEFORM_VERTEXES */
#define QEACP_GENERIC_RGBAGEN		0x0002	/* USE_RGBAGEN */
#define QEACP_GENERIC_FOG			0x0004	/* USE_FOG */

/* lightall: the light type is LIGHTDEF_LIGHTTYPE_MASK's, the rest is what
   GLSL_InitGPUShaders turns latched cvars into */
#define QEACP_LIGHTALL_LIGHTMAP		0x0001	/* USE_LIGHTMAP */
#define QEACP_LIGHTALL_VECTOR		0x0002	/* USE_LIGHT_VECTOR */
#define QEACP_LIGHTALL_VERTEX		0x0003	/* USE_LIGHT_VERTEX */
#define QEACP_LIGHTALL_LIGHT_MASK	0x0003
#define QEACP_LIGHTALL_MODELMATRIX	0x0004	/* USE_MODELMATRIX (any entity but the world) */
#define QEACP_LIGHTALL_FASTLIGHT	0x0008	/* USE_FAST_LIGHT: no normal nor specular mapping */
#define QEACP_LIGHTALL_NORMALMAP	0x0010	/* USE_NORMALMAP */
#define QEACP_LIGHTALL_SPECULARMAP	0x0020	/* USE_SPECULARMAP */
#define QEACP_LIGHTALL_DELUXEMAP	0x0040	/* USE_DELUXEMAP */
#define QEACP_LIGHTALL_DELUXESPEC	0x0080	/* r_deluxeSpecular > 0 (its value is a uniform) */
#define QEACP_LIGHTALL_PBR			0x0100	/* USE_PBR */
#define QEACP_LIGHTALL_GLOSS_SHIFT	9		/* GLOSS_IS_*: r_glossType 0..3 */
#define QEACP_LIGHTALL_GLOSS_MASK	0x0600

/* fogpass and dlight */
#define QEACP_FOG_DEFORM			0x0001
#define QEACP_DLIGHT_DEFORM			0x0001

/* tonemap and calclevels4x (5d) */
#define QEACP_TONEMAP_PBR			0x0001	/* USE_PBR */
#define QEACP_CALCLEVELS_PBR		0x0001	/* USE_PBR */
#define QEACP_CALCLEVELS_FIRSTPASS	0x0002	/* FIRST_PASS: calclevels4xShader[0] */

/* GPU animation (5c), on the programs that animate: MD3 frames lerped from
   the static geometry's frame buffer (USE_VERTEX_ANIMATION), or IQM skinning
   with the draw's bones (USE_BONE_ANIMATION). See qeacpDraw_t's animation. */
#define QEACP_GENERIC_VERTEXANIM	0x0008
#define QEACP_GENERIC_BONEANIM		0x0010
#define QEACP_LIGHTALL_VERTEXANIM	0x0800
#define QEACP_LIGHTALL_BONEANIM		0x1000
#define QEACP_FOG_VERTEXANIM		0x0002
#define QEACP_FOG_BONEANIM			0x0004

/* Sun shadows (5e). */

/* A depth-fill draw of a VPF_DEPTHCLAMP view (the sun's cascades, drawn by
   the depth prepass's generic programs, not by shadowfill): GL's depth clamp
   (RHI_SetDepthClamp), which eacp pipelines have no field for (plan.md G1).
   The vertex keeps clip z inside the volume, so nothing is clipped at the
   near or far plane, and the fragment writes its true depth clamped to
   [0, 1], which is what GL_DEPTH_CLAMP does. */
#define QEACP_GENERIC_DEPTHCLAMP	0x0020

/* lightall's LIGHTDEF_USE_SHADOWMAP (the main view under the sun): the
   screen-space shadow mask modulates the light (r_sunlightMode 1,
   SHADOWMAP_MODULATE) and the sun adds its specular; with PRIMARYLIGHT
   (r_sunlightMode 2, USE_PRIMARY_LIGHT) the sun adds its diffuse too and the
   light is not modulated. Only on lit, not fast-light, variants. */
#define QEACP_LIGHTALL_SHADOWMAP	0x2000
#define QEACP_LIGHTALL_PRIMARYLIGHT	0x4000

/* shadowmask: r_shadowFilter >= 1, >= 2, and r_shadowCascadeZFar != 0 */
#define QEACP_SHADOWMASK_FILTER		0x0001
#define QEACP_SHADOWMASK_FILTER2	0x0002
#define QEACP_SHADOWMASK_CASCADE	0x0004

/* 5f-A: SSAO, pshadows and the post effects. */

/* depthBlur: tr.depthBlurShader[i]'s defines, i & 1 USE_VERTICAL_BLUR (else
   USE_HORIZONTAL_BLUR), i & 2 no USE_DEPTH */
#define QEACP_DEPTHBLUR_VERTICAL	0x0001
#define QEACP_DEPTHBLUR_NODEPTH		0x0002

/* texturecolor sampling a depth image (FBO_BlitFromTexture of
   tr.renderDepthImage into tr.hdrDepthImage, the linear-filterable copy of
   the view's depth SSAO and the depth blurs read): the plane is
   depthTextures[QEACP_DEPTH_SCREEN] */
#define QEACP_TEXTURECOLOR_DEPTH	0x0001

/* 5f-B: cube maps (r_cubeMapping). lightall's USE_CUBEMAP, set only on a draw
   that has a cube on TB_CUBEMAP and u_EnableTextures.w on (the GL program
   with USE_CUBEMAP adds the cube times that w, so a draw without either adds
   exactly nothing and is the variant without the bit); with BOXPARALLAX
   (r_cubeMapping 2, USE_BOX_CUBEMAP_PARALLAX) the reflection is intersected
   with the cube's box. BOXPARALLAX is the 17th lightall bit: the pipeline
   key keeps it apart from the 16-bit variant field (tr_rhi_eacp.cpp). */
#define QEACP_LIGHTALL_CUBEMAP		0x8000
#define QEACP_LIGHTALL_BOXPARALLAX	0x10000

/* Parallax mapping: lightall's USE_PARALLAXMAP (r_parallaxMapping 1, on a
   LIGHTDEF_USE_PARALLAXMAP stage: an _nh normal map or a normalParallaxMap
   stage, its height in the alpha), with RELIEF the binary search
   USE_RELIEFMAP adds (r_parallaxMapping 2), and with PARALLAXSHADOWS
   USE_PARALLAXMAP_SHADOWS (r_parallaxMapShadows). Only with NORMALMAP, and
   never on an animated entity, as tr_glsl.c defines them.
   r_parallaxMapOffset is a uniform (lightInfo's w). Bits 17-19 of the
   variant: the pipeline key puts them in its bits 56-58. */
#define QEACP_LIGHTALL_PARALLAX			0x20000
#define QEACP_LIGHTALL_RELIEF			0x40000
#define QEACP_LIGHTALL_PARALLAXSHADOWS	0x80000

/* The per-vertex records of a static geometry's side buffer
   (QEacpR_GeometryDefineExtra), in float4s: an MD3's frames are
   position, normal and tangent per vertex per frame (frame-major); an IQM's
   skin is the bone indexes and the weights per vertex. A bone of the draw's
   bones is the three rows of its 3x4 matrix. */
#define QEACP_FRAME_RECORDS			3
#define QEACP_SKIN_RECORDS			2
#define QEACP_BONE_RECORDS			3
#define QEACP_MAX_BONES				128	/* IQM_MAX_JOINTS */

/* u_DeformGen's values (tr_local.h's deformGen_t, checked in the C half) */
#define QEACP_DGEN_NONE				0
#define QEACP_DGEN_WAVE_SIN			1
#define QEACP_DGEN_WAVE_SQUARE		2
#define QEACP_DGEN_WAVE_TRIANGLE	3
#define QEACP_DGEN_WAVE_SAWTOOTH	4
#define QEACP_DGEN_WAVE_INVERSE_SAWTOOTH	5
#define QEACP_DGEN_BULGE			7

/* Sampling, baked into the program variant (eacp gap G13: samplers are
   static on D3D12). Two bits: filter and address mode. */
#define QEACP_SAMPLING_LINEAR	0x1
#define QEACP_SAMPLING_REPEAT	0x2
#define QEACP_SAMPLING_COUNT	4

/* Cull modes, in GL's sense: which faces glCullFace would discard. */
enum {
	QEACP_CULL_NONE,
	QEACP_CULL_FRONT,
	QEACP_CULL_BACK
};

/* The texture units a draw reads, tr_local.h's TB_* that these programs
   sample. */
enum {
	QEACP_TEXTURE_DIFFUSE,		/* TB_DIFFUSEMAP / TB_COLORMAP */
	QEACP_TEXTURE_LIGHTMAP,		/* TB_LIGHTMAP */
	QEACP_TEXTURE_NORMAL,		/* TB_NORMALMAP */
	QEACP_TEXTURE_DELUXE,		/* TB_DELUXEMAP */
	QEACP_TEXTURE_SPECULAR,		/* TB_SPECULARMAP */
	QEACP_TEXTURE_SHADOWMAP,	/* TB_SHADOWMAP: lightall's screen-space sun shadow mask (5e) */
	QEACP_TEXTURE_COUNT
};

/* The depth planes the shadow mask samples (5e), in qeacpDraw_t's
   depthTextures: the view's depth, then the four cascades. */
enum {
	QEACP_DEPTH_SCREEN,			/* TB_COLORMAP: tr.renderDepthImage */
	QEACP_DEPTH_CASCADE1,		/* TB_SHADOWMAP .. TB_SHADOWMAP4: tr.sunShadowDepthImage[] */
	QEACP_DEPTH_CASCADE2,
	QEACP_DEPTH_CASCADE3,
	QEACP_DEPTH_CASCADE4,
	QEACP_DEPTH_COUNT
};

/*
One indexed draw, complete: the C half has resolved the program, its uniform
cache, the bound textures and the GL state into this, so the C++ half needs
nothing else.

stateBits are the GLS_* bits as tr_local.h defines them, ATEST excluded (the
alpha test is alphaTest below). They are read by the C++ half through the
QEACP_GLS_* copies further down, checked against tr_local.h in the C half.

The uniforms are the union of what every program reads, in the GLSL's terms;
each program takes its own.

Geometry is one of two kinds:
  - static (geometry != 0): a vao whose buffers were put on the GPU once
    (QEacpR_GeometryDefine), drawn by its own indices from firstIndex;
  - streamed (geometry == 0): vertices and rebased 32-bit indices gathered for
    this draw, written to the frame's streaming buffers - or, with
    reuseStream, the ones the previous streamed draw wrote (the stages of one
    tess flush all draw the same geometry).
*/
typedef struct {
	int				program;		/* QEACP_PROGRAM_* */
	int				variant;		/* the program's QEACP_<PROGRAM>_* bits */
	int				sampling;		/* QEACP_SAMPLING_* bits of the diffuse texture */
	unsigned int	textures[QEACP_TEXTURE_COUNT];	/* RHI texture handles, 0 for none */

	uint32_t		stateBits;		/* GLS_* less GLS_ATEST_BITS */
	int				cull;			/* QEACP_CULL_* */
	int				polygonOffset;
	float			offsetFactor;
	float			offsetUnits;
	int				colorMask;		/* bit 0 red .. bit 3 alpha */

	float			mvp[16];		/* column-major, clip z already in [0, 1] */
	float			modelMatrix[16];

	float			baseColor[4];
	float			vertColor[4];
	float			texMatrix[8][4];	/* u_DiffuseTexMatrix0..7, identity when unused */
	float			tcGen[4];		/* 1/0: x texture, y lightmap, z environment, w vector */
	float			tcGenVector0[4];
	float			tcGenVector1[4];
	float			localViewOrigin[4];
	float			viewOrigin[4];
	float			alphaTest[4];	/* discard when alpha * x + y < 0 */

	float			deform[4];		/* u_DeformGen, u_Time, spread (u_DeformParams[4]), u_FogEyeT */
	float			deformParams[4];	/* u_DeformParams[0..3]: base, amplitude, phase, frequency */

	float			rgbaGen[4];		/* 1/0: x CGEN_LIGHTING_DIFFUSE, y AGEN_LIGHTING_SPECULAR, z AGEN_PORTAL; w u_PortalRange */
	float			ambientLight[4];
	float			directedLight[4];
	float			modelLightDir[4];

	float			fogDistance[4];
	float			fogDepth[4];
	float			fogColorMask[4];

	float			color[4];		/* u_Color: texturecolor, fogpass, dlight */
	float			dlightInfo[4];

	float			lightOrigin[4];
	float			lightInfo[4];	/* u_LightRadius, r_deluxeSpecular, ROUGHNESS_MIPS, r_parallaxMapOffset */
	float			normalScale[4];
	float			specularScale[4];
	float			enableTextures[4];

	unsigned int		geometry;	/* static geometry id, 0 to stream */
	int					firstIndex;	/* static: the first of the vao's indices */
	int					indexSize;	/* static: 2 or 4 */

	const qeacpVertex_t	*vertices;	/* streamed */
	int					numVertices;
	const uint32_t		*indices;
	int					numIndices;	/* both kinds */
	int					reuseStream;

	/* 5d: the post-processing programs (and texturecolor's FBO_Blit) */
	float			texFlip[4];		/* the diffuse texture's t is t * x + y: (-1, 1) for a render
									   target, whose row 0 is GL's top row, (1, 0) otherwise */
	float			invTexRes[4];	/* u_InvTexRes */
	float			autoExposureMinMax[4];	/* u_AutoExposureMinMax */
	float			toneMinAvgMaxLinear[4];	/* u_ToneMinAvgMaxLinear */

	/* GPU animation (a *_VERTEXANIM or *_BONEANIM variant; static geometry
	   only, whose side buffer holds the frames or the skin):
	     vertex: x the current frame's first record / QEACP_FRAME_RECORDS
	             (frame * vertices), y the old frame's, z u_VertexLerp
	     bone:   bones holds numBones * QEACP_BONE_RECORDS float4s */
	float				animation[4];
	const float			*bones;
	int					numBones;

	/* 5e: sun shadows */
	unsigned int	depthTextures[QEACP_DEPTH_COUNT];	/* shadowmask: the targets whose depth
														   planes it samples (QEACP_DEPTH_*), 0 for none */
	float			shadowMvp[4][16];	/* u_ShadowMvp..4, GL's (clip z in [-1, 1]), column-major */
	float			viewForward[4];		/* u_ViewForward, u_ViewLeft, u_ViewUp */
	float			viewLeft[4];
	float			viewUp[4];
	float			viewInfo[4];		/* u_ViewInfo: zfar / znear, zfar */
	float			shadowInfo[4];		/* x: 2 / r_shadowMapSize (the PCF taps' spread) */

	float			primaryLightOrigin[4];	/* lightall with the sun: u_PrimaryLightOrigin */
	float			primaryLightColor[4];	/* u_PrimaryLightColor */
	float			primaryLightAmbient[4];	/* u_PrimaryLightAmbient */
	float			fbufScale[4];			/* r_FBufScale: 1 / vidWidth, 1 / vidHeight */

	/* 5f-A: ssao and depthBlur read viewInfo (zfar / znear, zfar, then the
	   texel sizes), bokeh invTexRes and color; the pshadow's depth plane is
	   depthTextures[QEACP_DEPTH_SCREEN], its light lightOrigin and
	   lightInfo.x (u_LightRadius) and the three axes below */
	float			lightForward[4];		/* u_LightForward, u_LightRight, u_LightUp */
	float			lightRight[4];
	float			lightUp[4];
	float			greyscale[4];			/* x: u_Greyscale */

	/* 5f-B: cube maps (lightall with QEACP_LIGHTALL_CUBEMAP) */
	unsigned int	cubeTexture;		/* TB_CUBEMAP: a cube texture (QEacpR_TextureDefineCube);
										   lightInfo.z is ROUGHNESS_MIPS (from r_cubemapSize) */
	float			cubeMapInfo[4];		/* u_CubeMapInfo: (cube origin - view origin, 1) / parallax radius */

	/* QEACP_PROGRAM_FLARE: x the flare's slot in the visibility state
	   (QEacpR_TestFlaresOnGpu) */
	float			flare[4];
} qeacpDraw_t;

/* GLS_* bits, as the C++ half reads stateBits. tr_rhi_eacp.c checks each
   against tr_local.h at compile time. */
#define QEACP_GLS_SRCBLEND_BITS			0x0000000f
#define QEACP_GLS_DSTBLEND_BITS			0x000000f0
#define QEACP_GLS_DEPTHMASK_TRUE		0x00000100
#define QEACP_GLS_POLYMODE_LINE			0x00001000
#define QEACP_GLS_DEPTHTEST_DISABLE		0x00010000
#define QEACP_GLS_DEPTHFUNC_EQUAL		0x00020000
#define QEACP_GLS_DEPTHFUNC_GREATER		0x00040000

/*
-----------------------------------------------------------------------------
Lifecycle
-----------------------------------------------------------------------------
*/

/* Nonzero once eacp has a device. Called from RHI_InitCapabilities. */
int		QEacpR_Init( void );
/* Drops every texture, pipeline and the frame target (vid_restart, quit). */
void	QEacpR_Shutdown( void );
/* A short description of the GPU backend for glConfig.renderer_string. */
const char *QEacpR_DeviceName( void );
int		QEacpR_MaxTextureSize( void );

/* The size the engine renders at, glConfig.vidWidth/vidHeight. The frame
   target follows it. */
void	QEacpR_SetTargetSize( int width, int height );

/*
-----------------------------------------------------------------------------
Textures. Pixels are always RGBA8, rows tightly packed, row 0 first as the
engine stores them (GL's convention; images are not flipped).
-----------------------------------------------------------------------------
*/

/* (Re)creates texture `id` as width x height with `levels` mip levels
   (1 for none); its contents are undefined until uploaded. */
void	QEacpR_TextureDefine( unsigned int id, int width, int height, int levels );
void	QEacpR_TextureUpload( unsigned int id, int level, int x, int y, int width, int height, const void *rgba );
void	QEacpR_TextureDelete( unsigned int id );

/* Hardware gamma (GLimp_SetGamma): applied when the frame reaches the
   screen, as a display ramp is - not in what ReadPixels sees. */
void	QEacpR_SetGamma( const unsigned char red[256], const unsigned char green[256], const unsigned char blue[256] );

/*
-----------------------------------------------------------------------------
Frame. Rectangles in GL's window coordinates, origin bottom-left.
-----------------------------------------------------------------------------
*/
void	QEacpR_SetViewport( int x, int y, int width, int height );
void	QEacpR_SetScissor( int x, int y, int width, int height );
void	QEacpR_SetDepthRange( float zNear, float zFar );

/* glClear: of the scissor rectangle, as GL's is. */
void	QEacpR_Clear( int color, int depth, const float rgba[4], float depthValue );

void	QEacpR_Draw( const qeacpDraw_t *draw );

/*
-----------------------------------------------------------------------------
Static geometry: a vao's vertices (in qeacpVertex_t) and its index buffer as
the engine wrote it (indexBytes of 16-bit glIndex_t), on the GPU once. Define
again to replace (the previous buffers live on until the frames that read
them are done: eacp keeps a replaced buffer alive for its encoder).
-----------------------------------------------------------------------------
*/
void	QEacpR_GeometryDefine( unsigned int id, const qeacpVertex_t *vertices, int numVertices, const void *indices, int indexBytes );
void	QEacpR_GeometryDelete( unsigned int id );

/* The static geometry's side buffer for GPU animation (an MD3's frames, an
   IQM's skin; see QEACP_FRAME_RECORDS), read by vertexId in the shader: given
   after QEacpR_GeometryDefine, which drops the previous one. */
void	QEacpR_GeometryDefineExtra( unsigned int id, const float *data, int numFloats );

/* The flares' depth test through occlusion queries (RHI_TestDepths): for each
   point (GL window coordinates, xy[2i], xy[2i + 1]), whether a probe at
   depths[i] passes a LEQUAL depth test there. Waits for the GPU. Returns 0
   when it cannot answer (no frame, no target, no queries). */
int		QEacpR_TestDepths( int count, const int *xy, const float *depths, int *visible );

/* The flares' depth test on the GPU alone, where there are no occlusion
   queries (WebGPU) or r_flareGpuTest asks for it: nothing is read back. A
   pass over a 256-texel visibility state, one texel per flare slot
   (slots[i], 0..255), tests each point as QEacpR_TestDepths does (xy[2i],
   xy[2i + 1] against depths[i], LEQUAL) and runs RB_TestFlare's fade:
   the progress since the answer last changed goes on by steps[i], a change
   starts it at startStep, resets[i] starts the slot as a finished fade out
   (see FlareTestProgram). The flares are then drawn with
   QEACP_PROGRAM_FLARE, which scales the colour by their slot's intensity.
   Returns 0 when it cannot (no frame or target, a target without a
   single-sampled sampleable depth plane, a cube face). */
int		QEacpR_TestFlaresOnGpu( int count, const int *slots, const int *xy, const float *depths,
			const float *steps, const int *resets, float startStep );

/* 5f-A: GL's occlusion queries (glBeginQuery(GL_SAMPLES_PASSED)), which the
   sun rays' visibility test is: the samples the draws between Begin and End
   pass, read back a frame later as GL reads them. Query `id` (1 or more) is
   a set of its own, so one frame's query can be read while the next frame
   writes the other. QueryResult waits for the frame that recorded it, and
   is 0 for a query whose last Begin..End drew nothing. */
int		QEacpR_SupportsOcclusionQueries( void );
void	QEacpR_BeginQuery( unsigned int id );
void	QEacpR_EndQuery( void );
unsigned int	QEacpR_QueryResult( unsigned int id );
void	QEacpR_DeleteQuery( unsigned int id );

/* Changes whenever streamed ranges stop being valid (each view frame), so the
   C half knows when reuseStream may not be asked for. */
unsigned int	QEacpR_StreamSerial( void );

/* RHI_Finish / the end of an engine frame: close the pass and submit what was
   recorded so far. Presenting is the view's, at the end of its render. */
void	QEacpR_Submit( void );

/* glReadPixels of the bound target (the frame target unless an FBO is bound):
   rgba receives width x height RGBA8 pixels, bottom row first (GL's order),
   tightly packed; a float target is clamped to [0, 1] and rounded, as GL
   converts it. Returns 0 if there is nothing to read (no frame, no target).
   Blocks on the GPU. A cube face bound (QEacpR_BindCubeFace, exportCubemaps)
   is read from its level 0, its texel row 0 first, as GL reads a face
   attached to an FBO. */
int		QEacpR_ReadPixels( int x, int y, int width, int height, void *rgba );

/* Whether QEacpR_ReadPixels can read back from where it is called: always on
   the desktops; never in the Web's animation frame, where the engine runs
   (eacp's Device::supportsReadback: the wait for the GPU needs main()'s
   stack), so QEacpR_ReadPixels returns 0 there. */
int		QEacpR_SupportsReadback( void );

/*
-----------------------------------------------------------------------------
Render targets (5d). The engine's FBOs, on eacp render-target textures.

A texture id is either the frame target (0, the "window": BGRA8 with depth,
QEacpR_SetTargetSize) or a texture slot defined with QEacpR_TextureDefineTarget.
Every target texture carries its own depth plane; a pass into one takes the
depth plane of `depth` (another target of the same size, single-sampled) when
it names one, which is how two GL FBOs sharing a depth image share it here.
A target is cleared to black (colour and depth) the first time a pass opens
on it, as its contents are otherwise undefined.

Rectangles and boxes are GL's (origin bottom-left) as everywhere in this
file. Pixels move in the texture's format: 4 bytes for RGBA8, 8 (half floats)
for RGBA16F, 4 (a float) for R32F.

The block-compressed formats (a DDS's blocks, kept as they are: BC1-BC7, by
their D3D names) are sampled only, never targets: their "pixels" are the
level's 4x4 blocks, tightly packed, block row 0 first, 8 bytes a block for
BC1 and BC4, 16 for the rest; an upload covers whole blocks or runs to the
level's edge. The sRGB DDS formats are kept in their linear twins, as an sRGB
RGBA8 image is kept in RGBA8 (G23).
-----------------------------------------------------------------------------
*/
enum {
	QEACP_FORMAT_RGBA8,
	QEACP_FORMAT_RGBA16F,
	QEACP_FORMAT_R32F,
	QEACP_FORMAT_BC1,		/* DXT1, with its one-bit alpha */
	QEACP_FORMAT_BC2,		/* DXT3 */
	QEACP_FORMAT_BC3,		/* DXT5 */
	QEACP_FORMAT_BC4,		/* RGTC1, sampled (r, 0, 0, 1) */
	QEACP_FORMAT_BC4S,
	QEACP_FORMAT_BC5,		/* RGTC2, sampled (r, g, 0, 1) */
	QEACP_FORMAT_BC5S,
	QEACP_FORMAT_BC6H,		/* BPTC unsigned float */
	QEACP_FORMAT_BC7		/* BPTC unorm */
};

/* QEacpR_TextureDefine in a format of the list above. A block-compressed
   texture of more than one level is created with every level for the uploads
   to fill (eacp builds no chain of blocks). */
void	QEacpR_TextureDefineFormat( unsigned int id, int width, int height, int levels, int format );

/* Whether a texture of `format` (QEACP_FORMAT_*) can be created and sampled on
   this device: always for the uncompressed ones; for the block-compressed ones
   Device::supportsTextureFormat (WebGPU's texture-compression-bc, Vulkan's
   textureCompressionBC). */
int		QEacpR_SupportsFormat( int format );

/* (Re)creates texture `id` as a render target with a depth plane, of
   `samples` samples (1 for none: a multisampled target resolves into itself
   at the end of every pass, so sampling it reads the resolved picture).
   5e: with sampleableDepth the depth plane can be sampled by a later pass (a
   shadow map, the view's depth under the sun's mask) and copied
   (QEacpR_CopyDepth); a multisampled one is resolved into a single-sampled
   twin at the end of every pass, and that is what is read (on a device that
   cannot, the multisampled plane is not sampleable, and copies out of it are
   skipped). */
void	QEacpR_TextureDefineTarget( unsigned int id, int width, int height, int format, int samples,
			int sampleableDepth );

/* 5e: glBlitFramebuffer / glCopyTexSubImage2D of depth: the depth plane of
   target `src` (0 the frame target) into the plane a pass on dstColor with
   dstDepth's plane writes (as QEacpR_BindTarget), the whole plane, nearest. The
   two must be the same size and src sampleable. Leaves the binding as it was. */
void	QEacpR_CopyDepth( unsigned int src, unsigned int dstColor, unsigned int dstDepth );

/* Where draws, clears and ReadPixels go from now on (glBindFramebuffer):
   0 the frame target, otherwise a target texture, with the depth plane of
   `depth` (0 or `color` for its own). */
void	QEacpR_BindTarget( unsigned int color, unsigned int depth );

/* glBlitFramebuffer of colour: box src (x0, y0, x1, y1) of texture `src` (0
   the frame target) onto box dst of target `dstColor` (with dstDepth's plane,
   as QEacpR_BindTarget), filtered linear or nearest, clipped by the scissor.
   Leaves `dstColor` bound. */
void	QEacpR_BlitTarget( unsigned int src, const int srcBox[4], unsigned int dstColor, unsigned int dstDepth,
			const int dstBox[4], int linear );

/* glGenerateMipmap: every level below 0 from level 0, on the GPU. */
void	QEacpR_GenerateMipmaps( unsigned int id );

/* The largest sample count a target can have (GL_MAX_SAMPLES), 0 for none. */
int		QEacpR_MaxSamples( void );

/* The sample count a target asked for `requested` gets: the largest one the
   device takes at or below it, else the smallest above it, 0 for none. GL
   takes any count up to GL_MAX_SAMPLES; WebGPU only 1 and 4. */
int		QEacpR_SupportedSamples( int requested );

/*
-----------------------------------------------------------------------------
Cube targets (5f-B): r_cubeMapping's environment cubes, which views render
into face by face (tr.renderCubeFbo), and r_dlightMode 2's shadow cubes,
which faces are copied into (RB_CapShadowMap).

A cube texture is a render target of six size x size faces in the order GL
names them (GL_TEXTURE_CUBE_MAP_POSITIVE_X + face: +X, -X, +Y, -Y, +Z, -Z,
which is eacp's order too). GL renders a face with its texel row 0 at the
bottom of the viewport and eacp at the top, so a draw into a face goes out
with clip y negated (the C half does it on the MVP) and the pipeline's front
face reversed to match (the key's top bit): the face's texels are then GL's,
and sampling it with GL's directions reads what GL reads.
-----------------------------------------------------------------------------
*/

/* (Re)creates texture `id` as a cube render target of `levels` mip levels
   (filled by QEacpR_GenerateMipmaps), with a depth plane per face when
   `depth` is set. A block-compressed cube (a DDS's) is no target and has no
   depth plane: its faces and levels are what QEacpR_TextureUploadFace puts in
   them. */
void	QEacpR_TextureDefineCube( unsigned int id, int size, int levels, int format, int depth );

/* glBindFramebuffer of an FBO whose colour attachment is face `face` of cube
   target `cube` (tr.renderCubeFbo): draws, clears go there, with the face's
   own depth plane. Any QEacpR_BindTarget leaves the face. */
void	QEacpR_BindCubeFace( unsigned int cube, int face );

/* glCopyTexSubImage2D into face `face` of cube target `cube`: the box (x, y,
   width, height) of the bound target, GL window coordinates, onto the face's
   texels from (0, 0), as GL copies rows (the box's bottom row into texel row
   0); nearest, and where the box leaves the bound target (GL leaves those
   texels undefined) the target's edge. Leaves the binding as it was. */
void	QEacpR_CopyToCubeFace( unsigned int cube, int face, int x, int y, int width, int height );

/* glTexSubImage2D of GL_TEXTURE_CUBE_MAP_POSITIVE_X + face: pixels (in the
   cube's format, as QEacpR_TextureUpload takes them; blocks for a compressed
   one) into level `level` of face `face` of cube target `cube`, texel row 0
   first, as GL's (a DDS from cubemaps/). */
void	QEacpR_TextureUploadFace( unsigned int cube, int face, int level, int x, int y, int width, int height,
			const void *pixels );

/* Counters for r_speeds-like diagnostics: draws, pipelines and program
   variants built, static geometry bytes on the GPU. */
void	QEacpR_GetStats( int *draws, int *pipelines, int *programs, int *staticKiB );

/* The C half's end of an engine frame (tr_rhi_eacp.c, for GLimp_EndFrame):
   counts down r_eacpLogDraws. */
void	RHI_EacpEndFrame( void );

#ifdef __cplusplus
}
#endif

#endif /* TR_EACP_BRIDGE_H */
