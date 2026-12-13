/*
===========================================================================
eacp_bridge.h - the only door between ioq3's C engine and the C++ in code/eacp/.

ioq3's headers have no __cplusplus guards, and q_shared.h's macros (DotProduct,
VectorCopy, min/max-style helpers, ...) collide with eacp's headers. So no
engine header is ever included into C++. Everything the eacp platform layer
needs from the engine - and everything the engine needs from it - is declared
here, in plain C types, and implemented on whichever side owns it.

Phase 0: the shape only. Nothing here is linked yet; the ioquake3-eacp stub
just opens a window. Each block is filled in by the phase named beside it.
===========================================================================
*/

#ifndef EACP_BRIDGE_H
#define EACP_BRIDGE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
-----------------------------------------------------------------------------
Engine lifecycle (implemented in C, called from the eacp app) - Phase 3

eacp owns the loop: the app calls QEACP_Init once, then QEACP_Frame from
GPUView::update once per display refresh, the way Emscripten already drives
Com_Frame. QEACP_Frame must not block (Com_Frame's NET_Sleep pacing is
neutralised under eacp).
-----------------------------------------------------------------------------
*/
void QEACP_Init( int argc, char **argv );	/* Sys/Com init, no main loop */
void QEACP_Frame( void );					/* one Com_Frame */
void QEACP_Shutdown( void );
int  QEACP_QuitRequested( void );			/* nonzero once the engine wants out */

/*
-----------------------------------------------------------------------------
Events in (implemented in C, called from the eacp input layer) - Phase 3

Com_QueueEvent-shaped. Key codes are already translated to Q3 keyNum_t values
on the C++ side; the values are passed as int so no engine enum is needed here.
-----------------------------------------------------------------------------
*/
typedef enum {
	QEACP_EV_NONE = 0,
	QEACP_EV_KEY,		/* value = keyNum, value2 = down (1) / up (0) */
	QEACP_EV_CHAR,		/* value = character */
	QEACP_EV_MOUSE,		/* value = dx, value2 = dy */
	QEACP_EV_JOYSTICK_AXIS,	/* value = axis, value2 = position */
	QEACP_EV_CONSOLE	/* ptr = text, ptrLength = bytes */
} qeacpEventType_t;

void QEACP_QueueEvent( int evTime, qeacpEventType_t type, int value, int value2,
	int ptrLength, void *ptr );

/*
-----------------------------------------------------------------------------
Sound: the SNDDMA ring (implemented in C++ on MakeASound, called by the C
mixer through snd_eacp.c) - Phase 4

The mixer paints into the dma_t ring; the device callback pulls from it.
-----------------------------------------------------------------------------
*/
typedef struct {
	int		channels;
	int		samples;		/* mono samples in buffer */
	int		samplebits;
	int		isfloat;
	int		speed;			/* sample rate */
	uint8_t	*buffer;
} qeacpDmaFormat_t;

int  QEACP_SND_Init( qeacpDmaFormat_t *format );	/* 1 on success */
int  QEACP_SND_GetDMAPos( void );
void QEACP_SND_Shutdown( void );
void QEACP_SND_BeginPainting( void );
void QEACP_SND_Submit( void );

/* VoIP capture */
void QEACP_SND_StartCapture( void );
int  QEACP_SND_AvailableCaptureSamples( void );
void QEACP_SND_Capture( int samples, uint8_t *data );
void QEACP_SND_StopCapture( void );
void QEACP_SND_MasterGain( float gain );

/*
-----------------------------------------------------------------------------
Renderer backend (implemented in C++ on eacp's GPU module) - Phase 2

The window belongs to the app, so the renderer receives it rather than
creating it. The backend interface itself (the seam under renderergl2's GL
calls) is defined in Phase 2; this block only reserves the place.
-----------------------------------------------------------------------------
*/
typedef struct {
	int		width;			/* drawable size in pixels */
	int		height;
	float	pixelRatio;
} qeacpWindowInfo_t;

void QEACP_GetWindowInfo( qeacpWindowInfo_t *info );

#ifdef __cplusplus
}
#endif

#endif /* EACP_BRIDGE_H */
