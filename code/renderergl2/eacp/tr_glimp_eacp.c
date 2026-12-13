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
** tr_glimp_eacp.c -- tr_rhi_window.h on the eacp host's window (Phase 5a)
**
** What sdl_glimp.c and sdl_gamma.c are to the SDL client: the renderer's view
** of the window. The window is the app's (code/eacp/App.h), so GLimp_Init
** creates nothing - it reads the window through eacp_bridge.h, sizes it to
** r_mode when there is a mode to size it to, and hands it to input.
**
** The size the engine renders at (glConfig.vidWidth/vidHeight) is r_mode's,
** or the window's drawable for r_mode -2. The frame target is that size and
** is scaled onto the drawable when the two differ (a user resize, a
** full-screen switch), so the engine never sees the window change under it.
*/
#include "../tr_local.h"
#include "eacp_bridge.h"
#include "tr_eacp_bridge.h"

// qgl.h's version globals, which sdl_glimp.c defines for GL. They describe
// the shading model the renderer may assume (QGL_VERSION_ATLEAST): a desktop
// GL 4.5 equivalent, not a context.
int qglMajorVersion = 4, qglMinorVersion = 5;
int qglesMajorVersion = 0, qglesMinorVersion = 0;

void GLimp_Init( qboolean fixedFunction )
{
	void *window = QEACP_Host_Window();
	qeacpWindowInfo_t info;
	int width = 0, height = 0;
	float aspect = 1.0f;

	ri.Printf( PRINT_DEVELOPER, "GLimp_Init( ) (eacp)\n" );

	if ( !window )
		ri.Error( ERR_FATAL, "GLimp_Init: the eacp host has no window" );

	if ( !QEacpR_Init() )
		ri.Error( ERR_FATAL, "GLimp_Init: eacp has no GPU device" );

	QEACP_Host_SetFullscreen( r_fullscreen->integer );
	QEACP_Host_GetWindowInfo( &info );

	if ( r_mode->integer != -2 && R_GetModeInfo( &width, &height, &aspect, r_mode->integer ) )
	{
		// a windowed mode is also the window's size; a full-screen window
		// keeps the display's and the frame is scaled onto it
		if ( !info.fullscreen )
			QEACP_Host_SetWindowSize( width, height );
	}
	else
	{
		width = info.width > 0 ? info.width : 1280;
		height = info.height > 0 ? info.height : 720;
		aspect = 1.0f;
	}

	glConfig.vidWidth = width;
	glConfig.vidHeight = height;
	glConfig.windowAspect = (float)width / (float)height * aspect;
	glConfig.isFullscreen = info.fullscreen ? qtrue : qfalse;
	glConfig.displayFrequency = 60;
	glConfig.colorBits = 32;
	glConfig.depthBits = 24;
	glConfig.stencilBits = 0;
	glConfig.stereoEnabled = qfalse;

	glConfig.driverType = GLDRV_ICD;
	glConfig.hardwareType = GLHW_GENERIC;

	// a ramp applied when the frame is presented (QEacpR_SetGamma)
	glConfig.deviceSupportsGamma = !r_ignorehwgamma->integer;

	Q_strncpyz( glConfig.vendor_string, "eacp", sizeof( glConfig.vendor_string ) );
	Q_strncpyz( glConfig.renderer_string, QEacpR_DeviceName(), sizeof( glConfig.renderer_string ) );
	Q_strncpyz( glConfig.version_string, "eacp", sizeof( glConfig.version_string ) );
	glConfig.extensions_string[0] = '\0';

	QEacpR_SetTargetSize( glConfig.vidWidth, glConfig.vidHeight );

	ri.Cvar_Get( "r_availableModes", "", CVAR_ROM );

	ri.Printf( PRINT_ALL, "eacp: rendering at %dx%d into a %dx%d%s window\n",
		glConfig.vidWidth, glConfig.vidHeight, info.width, info.height,
		info.fullscreen ? " full-screen" : "" );

	// what GLimp_Init does on SDL once the window is up
	ri.IN_Init( window );
}

void GLimp_Shutdown( void )
{
	ri.IN_Shutdown();

	// the window stays the app's; what was drawn into it goes
	QEacpR_Shutdown();
}

void GLimp_EndFrame( void )
{
	// the frame is presented when the view's render ends (code/eacp/View.cpp);
	// here what was recorded is submitted, which is what bounds a long load
	// that ends many engine frames inside one view frame
	QEacpR_Submit();
	RHI_EacpEndFrame();

	if ( r_fullscreen->modified )
	{
		QEACP_Host_SetFullscreen( r_fullscreen->integer );
		glConfig.isFullscreen = r_fullscreen->integer ? qtrue : qfalse;
		r_fullscreen->modified = qfalse;
	}
}

void GLimp_LogComment( char *comment )
{
}

void GLimp_Minimize( void )
{
}

void GLimp_SetGamma( unsigned char red[256], unsigned char green[256], unsigned char blue[256] )
{
	if ( !glConfig.deviceSupportsGamma || r_ignorehwgamma->integer > 0 )
		return;

	QEacpR_SetGamma( red, green, blue );
}
