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
tr_null.c - a renderer that draws nothing, for ioquake3-eacp until the eacp
backend of renderergl2 exists (plan.md Phase 4's "null RHI", one level up).

It is linked statically in place of renderergl2 (GetRefAPI is called
directly; USE_RENDERER_DLOPEN is off for the eacp client) and answers the
whole refexport_t the way a real renderer would answer it for the engine's
sake, without a GPU:

  - glconfig_t comes from the eacp window (drawable size, pixel ratio), and
    BeginRegistration hands the host's window to input through
    refimport_t.IN_Init, as GLimp_Init does on SDL - the plumbing a real
    eacp renderer will keep.
  - Registration returns stable non-zero handles per name, so the cgame and
    ui never fall back or error out on a missing model, skin or shader.
  - LoadWorld keeps the BSP's entity string for GetEntityToken; LerpTag,
    MarkFragments, LightForPoint and ModelBounds answer "nothing there".
  - BeginFrame/EndFrame swap nothing: what the window shows is the view's
    clear (code/eacp/View.cpp).

So the engine boots, runs the console and menus (invisibly), loads maps,
plays demos and runs timedemo, which is what Phase 4 checks before any pixel.
*/

#include "../qcommon/q_shared.h"
#include "../qcommon/qfiles.h"
#include "../renderercommon/tr_public.h"
#include "eacp_bridge.h"

static refimport_t ri;
static refexport_t re;

static qboolean nullInitialised = qfalse;
static cvar_t *r_fullscreen;

/*
=============================================================================

Handles: one name table per kind. A handle is the slot's index plus one, and
the same name always gets the same handle until the renderer is shut down,
which is what the real registration functions promise.

=============================================================================
*/

#define NULL_MAX_HANDLES	8192	// a power of two

typedef struct {
	const char	*kind;
	char		*names[ NULL_MAX_HANDLES ];	// open addressing, by hash
	int			count;
} nameTable_t;

static nameTable_t models = { "model" };
static nameTable_t skins = { "skin" };
static nameTable_t shaders = { "shader" };

static unsigned int R_NullHash( const char *name )
{
	unsigned int hash = 2166136261u;

	for( ; *name; name++ )
	{
		int c = tolower( *(const unsigned char *)name );

		if( c == '\\' )
			c = '/';
		hash = ( hash ^ (unsigned int)c ) * 16777619u;
	}

	return hash;
}

static qhandle_t R_NullRegister( nameTable_t *table, const char *name )
{
	unsigned int slot;
	int probes;
	size_t length;

	if( !name || !name[ 0 ] )
		return 0;

	if( strlen( name ) >= MAX_QPATH )
	{
		ri.Printf( PRINT_WARNING, "R_Register%s: \"%s\" is too long\n", table->kind, name );
		return 0;
	}

	slot = R_NullHash( name ) & ( NULL_MAX_HANDLES - 1 );

	for( probes = 0; probes < NULL_MAX_HANDLES; probes++ )
	{
		char *existing = table->names[ slot ];

		if( !existing )
			break;

		if( !Q_stricmp( existing, name ) )
			return (qhandle_t)slot + 1;

		slot = ( slot + 1 ) & ( NULL_MAX_HANDLES - 1 );
	}

	if( probes == NULL_MAX_HANDLES || table->count >= NULL_MAX_HANDLES - 1 )
	{
		ri.Printf( PRINT_WARNING, "R_Register%s: too many %ss\n", table->kind, table->kind );
		return 0;
	}

	length = strlen( name ) + 1;
	table->names[ slot ] = ri.Malloc( (int)length );
	Com_Memcpy( table->names[ slot ], name, length );
	table->count++;

	return (qhandle_t)slot + 1;
}

static void R_NullClearTable( nameTable_t *table )
{
	int i;

	for( i = 0; i < NULL_MAX_HANDLES; i++ )
	{
		if( table->names[ i ] )
		{
			ri.Free( table->names[ i ] );
			table->names[ i ] = NULL;
		}
	}

	table->count = 0;
}

static qhandle_t RE_RegisterModel( const char *name )		{ return R_NullRegister( &models, name ); }
static qhandle_t RE_RegisterSkin( const char *name )		{ return R_NullRegister( &skins, name ); }
static qhandle_t RE_RegisterShader( const char *name )		{ return R_NullRegister( &shaders, name ); }
static qhandle_t RE_RegisterShaderNoMip( const char *name )	{ return R_NullRegister( &shaders, name ); }

/*
=============================================================================

The world: only the entity string, which the cgame parses through
GetEntityToken.

=============================================================================
*/

static char *entityString = NULL;		// on the hunk, like s_worldData's
static char *entityParsePoint = NULL;

static void RE_LoadWorld( const char *name )
{
	union {
		byte *b;
		void *v;
	} buffer;
	dheader_t *header;
	int length, offset, size;

	entityString = NULL;
	entityParsePoint = NULL;

	length = ri.FS_ReadFile( name, &buffer.v );
	if( !buffer.b )
		ri.Error( ERR_DROP, "RE_LoadWorldMap: %s not found", name );

	header = (dheader_t *)buffer.b;
	offset = LittleLong( header->lumps[ LUMP_ENTITIES ].fileofs );
	size = LittleLong( header->lumps[ LUMP_ENTITIES ].filelen );

	if( length < (int)sizeof( *header ) || LittleLong( header->version ) != BSP_VERSION ||
		offset < 0 || size < 0 || offset + size > length )
	{
		ri.FS_FreeFile( buffer.v );
		ri.Error( ERR_DROP, "RE_LoadWorldMap: %s is not a version %i BSP", name, BSP_VERSION );
	}

	entityString = ri.Hunk_Alloc( size + 1, h_low );
	Com_Memcpy( entityString, buffer.b + offset, size );
	entityString[ size ] = '\0';
	entityParsePoint = entityString;

	ri.FS_FreeFile( buffer.v );
}

static qboolean RE_GetEntityToken( char *buffer, int size )
{
	const char *s;

	if( !entityString )
	{
		if( size > 0 )
			buffer[ 0 ] = '\0';
		return qfalse;
	}

	s = COM_Parse( &entityParsePoint );
	Q_strncpyz( buffer, s, size );
	if( !entityParsePoint && !s[0] )
	{
		entityParsePoint = entityString;
		return qfalse;
	}

	return qtrue;
}

static void RE_SetWorldVisData( const byte *vis )			{ (void)vis; }

/*
=============================================================================

Fonts: the pre-rendered fontImage_<size>.dat files, as RE_RegisterFont reads
them without FreeType, with the glyph shaders registered by name.

=============================================================================
*/

static int R_NullReadInt( const byte *data, int *offset )
{
	int value;

	Com_Memcpy( &value, data + *offset, sizeof( value ) );
	*offset += sizeof( value );
	return LittleLong( value );
}

static float R_NullReadFloat( const byte *data, int *offset )
{
	float value;

	Com_Memcpy( &value, data + *offset, sizeof( value ) );
	*offset += sizeof( value );
	return LittleFloat( value );
}

static void RE_RegisterFont( const char *fontName, int pointSize, fontInfo_t *font )
{
	union {
		byte *b;
		void *v;
	} data;
	char name[ MAX_QPATH ];
	int i, offset = 0;

	Com_Memset( font, 0, sizeof( *font ) );

	if( !fontName )
		return;

	if( pointSize <= 0 )
		pointSize = 12;

	Com_sprintf( name, sizeof( name ), "fonts/fontImage_%i.dat", pointSize );
	Q_strncpyz( font->name, name, sizeof( font->name ) );

	if( ri.FS_ReadFile( name, NULL ) != sizeof( fontInfo_t ) )
		return;

	ri.FS_ReadFile( name, &data.v );

	for( i = 0; i < GLYPHS_PER_FONT; i++ )
	{
		glyphInfo_t *glyph = &font->glyphs[ i ];

		glyph->height      = R_NullReadInt( data.b, &offset );
		glyph->top         = R_NullReadInt( data.b, &offset );
		glyph->bottom      = R_NullReadInt( data.b, &offset );
		glyph->pitch       = R_NullReadInt( data.b, &offset );
		glyph->xSkip       = R_NullReadInt( data.b, &offset );
		glyph->imageWidth  = R_NullReadInt( data.b, &offset );
		glyph->imageHeight = R_NullReadInt( data.b, &offset );
		glyph->s           = R_NullReadFloat( data.b, &offset );
		glyph->t           = R_NullReadFloat( data.b, &offset );
		glyph->s2          = R_NullReadFloat( data.b, &offset );
		glyph->t2          = R_NullReadFloat( data.b, &offset );
		glyph->glyph       = R_NullReadInt( data.b, &offset );
		Q_strncpyz( glyph->shaderName, (const char *)data.b + offset, sizeof( glyph->shaderName ) );
		offset += sizeof( glyph->shaderName );
	}

	font->glyphScale = R_NullReadFloat( data.b, &offset );

	for( i = GLYPH_START; i <= GLYPH_END; i++ )
		font->glyphs[ i ].glyph = RE_RegisterShaderNoMip( font->glyphs[ i ].shaderName );

	ri.FS_FreeFile( data.v );
}

/*
=============================================================================

Registration and the window

=============================================================================
*/

static void R_NullFillConfig( glconfig_t *config )
{
	qeacpWindowInfo_t window;

	QEACP_Host_GetWindowInfo( &window );

	Com_Memset( config, 0, sizeof( *config ) );

	Q_strncpyz( config->renderer_string, "eacp null renderer", sizeof( config->renderer_string ) );
	Q_strncpyz( config->vendor_string, "ioquake3-eacp", sizeof( config->vendor_string ) );
	Q_strncpyz( config->version_string, "0", sizeof( config->version_string ) );

	config->maxTextureSize = 4096;
	config->numTextureUnits = 8;
	config->colorBits = 32;
	config->depthBits = 24;
	config->stencilBits = 8;
	config->driverType = GLDRV_ICD;
	config->hardwareType = GLHW_GENERIC;
	config->deviceSupportsGamma = qfalse;
	config->textureCompression = TC_NONE;
	config->textureEnvAddAvailable = qfalse;

	// Before there is a drawable (or while minimised), the size the window was
	// opened at: the cgame and ui divide by these
	config->vidWidth = window.width > 0 ? window.width : 1280;
	config->vidHeight = window.height > 0 ? window.height : 720;
	config->windowAspect = (float)config->vidWidth / (float)config->vidHeight;
	config->displayFrequency = 60;
	config->isFullscreen = window.fullscreen ? qtrue : qfalse;
	config->stereoEnabled = qfalse;
}

static void RE_BeginRegistration( glconfig_t *config )
{
	if( !nullInitialised )
	{
		void *window = QEACP_Host_Window( );

		ri.Printf( PRINT_ALL, "----- R_Init (eacp null renderer) -----\n" );

		if( !window )
			ri.Error( ERR_FATAL, "R_Init: the eacp host has no window" );

		// r_fullscreen maps to the window's full-screen state. Off by default
		// here, unlike renderergl2: the window is the app's, and it opened
		// windowed.
		r_fullscreen = ri.Cvar_Get( "r_fullscreen", "0", CVAR_ARCHIVE | CVAR_LATCH );
		QEACP_Host_SetFullscreen( r_fullscreen->integer );

		// What GLimp_Init does on SDL once the window is up: input gets it
		ri.IN_Init( window );

		nullInitialised = qtrue;
	}

	R_NullFillConfig( config );

	ri.Printf( PRINT_ALL, "GL_RENDERER: %s, %dx%d%s\n", config->renderer_string,
		config->vidWidth, config->vidHeight, config->isFullscreen ? " fullscreen" : "" );
}

static void RE_EndRegistration( void )
{
}

static void RE_Shutdown( qboolean destroyWindow )
{
	ri.Printf( PRINT_ALL, "RE_Shutdown( %i )\n", destroyWindow );

	R_NullClearTable( &models );
	R_NullClearTable( &skins );
	R_NullClearTable( &shaders );

	entityString = NULL;
	entityParsePoint = NULL;

	if( destroyWindow && nullInitialised )
	{
		// The window stays the app's; only input lets go of it
		ri.IN_Shutdown( );
		nullInitialised = qfalse;
	}
}

/*
=============================================================================

The scene and the frame: accepted and dropped

=============================================================================
*/

static void RE_ClearScene( void )										{ }
static void RE_AddRefEntityToScene( const refEntity_t *ent )			{ (void)ent; }
static void RE_AddPolyToScene( qhandle_t hShader, int numVerts, const polyVert_t *verts, int num )
{
	(void)hShader; (void)numVerts; (void)verts; (void)num;
}
static void RE_AddLightToScene( const vec3_t org, float intensity, float r, float g, float b )
{
	(void)org; (void)intensity; (void)r; (void)g; (void)b;
}
static void RE_RenderScene( const refdef_t *fd )						{ (void)fd; }
static void RE_SetColor( const float *rgba )							{ (void)rgba; }

static void RE_StretchPic( float x, float y, float w, float h,
	float s1, float t1, float s2, float t2, qhandle_t hShader )
{
	(void)x; (void)y; (void)w; (void)h; (void)s1; (void)t1; (void)s2; (void)t2; (void)hShader;
}

static void RE_StretchRaw( int x, int y, int w, int h, int cols, int rows,
	const byte *data, int client, qboolean dirty )
{
	(void)x; (void)y; (void)w; (void)h; (void)cols; (void)rows; (void)data; (void)client; (void)dirty;
}

static void RE_UploadCinematic( int w, int h, int cols, int rows,
	const byte *data, int client, qboolean dirty )
{
	(void)w; (void)h; (void)cols; (void)rows; (void)data; (void)client; (void)dirty;
}

static void RE_BeginFrame( stereoFrame_t stereoFrame )					{ (void)stereoFrame; }

static void RE_EndFrame( int *frontEndMsec, int *backEndMsec )
{
	if( frontEndMsec )
		*frontEndMsec = 0;
	if( backEndMsec )
		*backEndMsec = 0;
}

static int RE_LightForPoint( vec3_t point, vec3_t ambientLight, vec3_t directedLight, vec3_t lightDir )
{
	(void)point;
	VectorClear( ambientLight );
	VectorClear( directedLight );
	VectorSet( lightDir, 0, 0, 1 );
	return qfalse;
}

static int RE_MarkFragments( int numPoints, const vec3_t *points, const vec3_t projection,
	int maxPoints, vec3_t pointBuffer, int maxFragments, markFragment_t *fragmentBuffer )
{
	(void)numPoints; (void)points; (void)projection; (void)maxPoints;
	(void)pointBuffer; (void)maxFragments; (void)fragmentBuffer;
	return 0;
}

static int RE_LerpTag( orientation_t *tag, qhandle_t model, int startFrame, int endFrame,
	float frac, const char *tagName )
{
	(void)model; (void)startFrame; (void)endFrame; (void)frac; (void)tagName;

	// What R_LerpTag answers for a tag it cannot find
	AxisClear( tag->axis );
	VectorClear( tag->origin );
	return qfalse;
}

static void RE_ModelBounds( qhandle_t model, vec3_t mins, vec3_t maxs )
{
	(void)model;
	VectorClear( mins );
	VectorClear( maxs );
}

static void RE_RemapShader( const char *oldShader, const char *newShader, const char *offsetTime )
{
	(void)oldShader; (void)newShader; (void)offsetTime;
}

static qboolean RE_inPVS( const vec3_t p1, const vec3_t p2 )
{
	(void)p1; (void)p2;
	return qtrue;
}

static void RE_TakeVideoFrame( int width, int height, byte *captureBuffer, byte *encodeBuffer, qboolean motionJpeg )
{
	(void)width; (void)height; (void)captureBuffer; (void)encodeBuffer; (void)motionJpeg;
}

/*
=============================================================================

GetRefAPI

=============================================================================
*/

refexport_t *GetRefAPI( int apiVersion, refimport_t *rimp )
{
	ri = *rimp;

	Com_Memset( &re, 0, sizeof( re ) );

	if( apiVersion != REF_API_VERSION )
	{
		ri.Printf( PRINT_ALL, "Mismatched REF_API_VERSION: expected %i, got %i\n",
			REF_API_VERSION, apiVersion );
		return NULL;
	}

	re.Shutdown = RE_Shutdown;
	re.BeginRegistration = RE_BeginRegistration;
	re.RegisterModel = RE_RegisterModel;
	re.RegisterSkin = RE_RegisterSkin;
	re.RegisterShader = RE_RegisterShader;
	re.RegisterShaderNoMip = RE_RegisterShaderNoMip;
	re.LoadWorld = RE_LoadWorld;
	re.SetWorldVisData = RE_SetWorldVisData;
	re.EndRegistration = RE_EndRegistration;

	re.ClearScene = RE_ClearScene;
	re.AddRefEntityToScene = RE_AddRefEntityToScene;
	re.AddPolyToScene = RE_AddPolyToScene;
	re.LightForPoint = RE_LightForPoint;
	re.AddLightToScene = RE_AddLightToScene;
	re.AddAdditiveLightToScene = RE_AddLightToScene;
	re.RenderScene = RE_RenderScene;

	re.SetColor = RE_SetColor;
	re.DrawStretchPic = RE_StretchPic;
	re.DrawStretchRaw = RE_StretchRaw;
	re.UploadCinematic = RE_UploadCinematic;

	re.BeginFrame = RE_BeginFrame;
	re.EndFrame = RE_EndFrame;

	re.MarkFragments = RE_MarkFragments;
	re.LerpTag = RE_LerpTag;
	re.ModelBounds = RE_ModelBounds;

	re.RegisterFont = RE_RegisterFont;
	re.RemapShader = RE_RemapShader;
	re.GetEntityToken = RE_GetEntityToken;
	re.inPVS = RE_inPVS;

	re.TakeVideoFrame = RE_TakeVideoFrame;

	return &re;
}
