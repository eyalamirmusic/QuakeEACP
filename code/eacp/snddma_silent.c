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
snddma_silent.c - ioquake3-eacp's sound device until the MakeASound backend
(snd_makeasound.c, Phase 3, another branch) is merged.

code/null/null_snddma.c cannot be linked beside the real sound system: it
also defines S_RegisterSound, S_StartLocalSound and S_ClearSoundBuffer, which
snd_main.c owns. And it reports no device, so the mixer would never run.

This is a device that nobody hears: a ring the software mixer paints into,
whose read position advances with the clock as a real device's would. So
snd_dma.c, snd_mix.c and the codecs all run - sounds load, channels spatialise
and mix, the ring wraps - and only the speaker is missing.
*/

#include "../client/snd_local.h"

#define SILENT_SPEED		22050
#define SILENT_CHANNELS		2
#define SILENT_SAMPLES		( 16384 * SILENT_CHANNELS )	// a power of two

static int silentStartTime;

qboolean SNDDMA_Init( void )
{
	dma.samplebits = 16;
	dma.isfloat = qfalse;
	dma.channels = SILENT_CHANNELS;
	dma.samples = SILENT_SAMPLES;
	dma.fullsamples = dma.samples / dma.channels;
	dma.submission_chunk = 1;
	dma.speed = SILENT_SPEED;
	dma.buffer = calloc( 1, dma.samples * ( dma.samplebits / 8 ) );

	if( !dma.buffer )
		return qfalse;

	silentStartTime = Sys_Milliseconds( );

	Com_Printf( "SNDDMA_Init: silent device (no audio output until MakeASound), "
		"%d Hz, %d channels\n", dma.speed, dma.channels );

	return qtrue;
}

int SNDDMA_GetDMAPos( void )
{
	// Where a device playing since Init would be reading now, in samples
	// (one per channel), wrapped to the ring
	long long frames = (long long)( Sys_Milliseconds( ) - silentStartTime ) * dma.speed / 1000;

	if( !dma.buffer )
		return 0;

	return (int)( ( frames * dma.channels ) & ( dma.samples - 1 ) );
}

void SNDDMA_Shutdown( void )
{
	free( dma.buffer );
	dma.buffer = NULL;
}

void SNDDMA_BeginPainting( void )
{
}

void SNDDMA_Submit( void )
{
}

#ifdef USE_VOIP
void SNDDMA_StartCapture( void )
{
}

int SNDDMA_AvailableCaptureSamples( void )
{
	return 0;
}

void SNDDMA_Capture( int samples, byte *data )
{
	(void)samples;
	(void)data;
}

void SNDDMA_StopCapture( void )
{
}

void SNDDMA_MasterGain( float val )
{
	(void)val;
}
#endif
