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
** tr_rhi_window.h -- the window/context half of the renderergl2 RHI.
**
** These are the only calls renderergl2 makes into the platform layer for
** its window and rendering context. Today they are implemented by
** code/sdl/sdl_glimp.c; the eacp host supplies its own implementation
** (Phase 4). The prototypes match the ones in renderercommon/tr_common.h,
** which renderergl1 keeps using unchanged.
**
** GLimp_Init creates the window and context and fills glConfig (vidWidth,
** vidHeight, colorBits, depthBits, stencilBits, stereoEnabled,
** deviceSupportsGamma, displayFrequency, the vendor/renderer/version
** strings). Everything GPU-side after that goes through tr_rhi.h.
*/

#ifndef TR_RHI_WINDOW_H
#define TR_RHI_WINDOW_H

// create the window and the rendering context, fill glConfig
void		GLimp_Init( qboolean fixedFunction );

// destroy the context and the window
void		GLimp_Shutdown( void );

// present the back buffer
void		GLimp_EndFrame( void );

// write a line to the r_logFile log, if one is open
void		GLimp_LogComment( char *comment );

// minimize the window ("minimize" console command)
void		GLimp_Minimize( void );

// set the hardware gamma ramp (only when glConfig.deviceSupportsGamma)
void		GLimp_SetGamma( unsigned char red[256],
		unsigned char green[256],
		unsigned char blue[256] );

#endif // TR_RHI_WINDOW_H
