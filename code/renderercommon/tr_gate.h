/*
===========================================================================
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
// tr_gate.h -- regression gate frame capture (see regression/README.md)
//
// r_gateCapture <dir>      hash every frame that drew the 3D world and append
//                          "frame,xxh64" to <dir>/hashes.txt
// r_gateCaptureEvery <n>   also write <dir>/frameNNNNNN.png every n-th such
//                          frame (0 = never)
// r_gateCaptureAll <0|1>   while 1, capture frames without the world too
//                          (menus, console; wall-clock, so for perceptual
//                          comparison only)
//
// The renderer calls R_GateMarkWorldScene() from RE_RenderScene for scenes
// with a world model and R_GateEndFrame() from RB_SwapBuffers, after the
// final image is in the default framebuffer and before the swap. With
// r_gateCapture empty both cost one flag store / one string test.

#ifndef TR_GATE_H
#define TR_GATE_H

#include "tr_common.h"

extern cvar_t *r_gateCapture;

void R_GateRegister( void );
void R_GateShutdown( void );
void R_GateMarkWorldScene( void );

// readPixels is the renderer's RB_ReadPixels (RGB, bottom-up, rows padded
// to GL_PACK_ALIGNMENT; free with ri.Hunk_FreeTempMemory).
typedef byte *( *gateReadPixels_t )( int x, int y, int width, int height, size_t *offset, int *padlen );
void R_GateEndFrame( gateReadPixels_t readPixels );

// defined by each renderer in its tr_init.c
byte *RB_ReadPixels( int x, int y, int width, int height, size_t *offset, int *padlen );

#endif
