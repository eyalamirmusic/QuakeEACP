/*
===========================================================================
tr_eacp_bridge.h - the door between renderergl2's eacp backend halves.

The renderer is C, and its headers (tr_local.h, q_shared.h, qgl.h) are never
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
} qeacpVertex_t;

/* Programs the backend can draw with; anything else is skipped. */
enum {
	QEACP_PROGRAM_GENERIC,		/* tr.genericShader[] (no deforms, fog, rgbagen) */
	QEACP_PROGRAM_TEXTURECOLOR,	/* tr.textureColorShader */
	QEACP_PROGRAM_COUNT
};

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

/*
One indexed draw, complete: the C half has resolved the program, its uniform
cache, the bound texture and the GL state into this, so the C++ half needs
nothing else.

stateBits are the GLS_* bits as tr_local.h defines them, ATEST excluded (the
alpha test is alphaTest below). They are read by the C++ half through the
QEACP_GLS_* copies further down, checked against tr_local.h in the C half.
*/
typedef struct {
	int				program;		/* QEACP_PROGRAM_* */
	int				sampling;		/* QEACP_SAMPLING_* bits for texture 0 */
	unsigned int	texture;		/* RHI texture handle on TB_DIFFUSEMAP, 0 for none */

	uint32_t		stateBits;		/* GLS_* less GLS_ATEST_BITS */
	int				cull;			/* QEACP_CULL_* */
	int				polygonOffset;
	float			offsetFactor;
	float			offsetUnits;
	int				colorMask;		/* bit 0 red .. bit 3 alpha */

	float			mvp[16];		/* column-major, clip z already in [0, 1] */

	/* generic */
	float			baseColor[4];
	float			vertColor[4];
	float			texMatrix[8][4];	/* u_DiffuseTexMatrix0..7, identity when unused */
	float			tcGen[4];		/* 1/0: x texture, y lightmap, z environment, w vector */
	float			tcGenVector0[4];
	float			tcGenVector1[4];
	float			localViewOrigin[4];
	float			alphaTest[4];	/* discard when alpha * x + y < 0 */

	/* texturecolor */
	float			color[4];

	const qeacpVertex_t	*vertices;
	int					numVertices;
	const uint32_t		*indices;
	int					numIndices;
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

/* RHI_Finish / the end of an engine frame: close the pass and submit what was
   recorded so far. Presenting is the view's, at the end of its render. */
void	QEacpR_Submit( void );

/* glReadPixels of the frame target: rgba receives width x height RGBA8
   pixels, bottom row first (GL's order), tightly packed. Returns 0 if there
   is nothing to read (no frame, no target). Blocks on the GPU. */
int		QEacpR_ReadPixels( int x, int y, int width, int height, void *rgba );

/* Counters for r_speeds-like diagnostics: draws and pipelines built. */
void	QEacpR_GetStats( int *draws, int *pipelines );

/* The C half's end of an engine frame (tr_rhi_eacp.c, for GLimp_EndFrame):
   counts down r_eacpLogDraws. */
void	RHI_EacpEndFrame( void );

#ifdef __cplusplus
}
#endif

#endif /* TR_EACP_BRIDGE_H */
