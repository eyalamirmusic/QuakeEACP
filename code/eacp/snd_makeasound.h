/*
===========================================================================
Copyright (C) 1999-2005 Id Software, Inc.

This file is part of Quake III Arena source code.

Quake III Arena source code is free software; you can redistribute it
and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation; either version 2 of the License,
or (at your option) any later version.
===========================================================================
*/

// The engine as snd_makeasound.cpp sees it: the handful of C symbols it uses,
// declared here so that the C++ includes no engine header (q_shared.h's
// macros - min/max-style helpers, `byte`, `qboolean` - would collide with
// MakeASound's and the standard library's).
//
// Everything here must match its C definition exactly:
//   dma_t           client/snd_local.h
//   SNDDMA_*        client/snd_local.h
//   Com_Printf, Cvar_*  qcommon/qcommon.h
// Engine types are spelled out as what they are on every target: qboolean is
// an int-sized enum, byte is unsigned char, cvar_t is only ever passed around.

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// The mixer's ring buffer description: a field-for-field mirror of dma_t.
typedef struct
{
	int				channels;
	int				samples;			// mono samples in buffer
	int				fullsamples;		// samples with all channels (samples / channels)
	int				submission_chunk;	// don't mix less than this #
	int				samplebits;
	int				isfloat;
	int				speed;
	unsigned char	*buffer;
} qeacp_dma_t;

// Defined in client/snd_dma.c as `dma_t dma;`.
extern qeacp_dma_t dma;

typedef struct cvar_s qeacp_cvar_t;

#define QEACP_CVAR_ARCHIVE	0x0001
#define QEACP_CVAR_LATCH	0x0020

void			Com_Printf( const char *fmt, ... );
void			Com_DPrintf( const char *fmt, ... );
qeacp_cvar_t	*Cvar_Get( const char *var_name, const char *value, int flags );
void			Cvar_SetDescription( qeacp_cvar_t *var, const char *var_description );
int				Cvar_VariableIntegerValue( const char *var_name );

// What this backend implements (client/snd_local.h); qboolean returned as int.
int		SNDDMA_Init( void );
int		SNDDMA_GetDMAPos( void );
void	SNDDMA_Shutdown( void );
void	SNDDMA_BeginPainting( void );
void	SNDDMA_Submit( void );

#ifdef USE_VOIP
void	SNDDMA_StartCapture( void );
int		SNDDMA_AvailableCaptureSamples( void );
void	SNDDMA_Capture( int samples, unsigned char *data );
void	SNDDMA_StopCapture( void );
void	SNDDMA_MasterGain( float val );
#endif

#ifdef __cplusplus
}
#endif
