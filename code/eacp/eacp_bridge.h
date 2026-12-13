/*
===========================================================================
eacp_bridge.h - the only door between ioq3's C engine and the C++ in code/eacp/.

ioq3's headers have no __cplusplus guards, and q_shared.h's macros (DotProduct,
VectorCopy, min/max-style helpers, ...) collide with eacp's headers. So no
engine header is ever included into C++. Everything the eacp platform layer
needs from the engine - and everything the engine needs from it - is declared
here, in plain C types, and implemented on whichever side owns it.

Two directions:
  - QEACP_*       implemented in C (code/sys/sys_main.c, code/eacp/in_eacp.c),
                  called by the eacp app.
  - QEACP_Host_*  implemented in C++ (code/eacp/*.cpp), called by the engine.

The one engine header this file pulls in is client/keycodes.h: a leaf header
holding nothing but the keyNum_t enum (no includes, no macros beyond its own
guard and K_CHAR_FLAG). It is the vocabulary of the key events below, and the
C++ key table (Input.cpp) is checked against it by the compiler rather than
against a copy of its numbers.
===========================================================================
*/

#ifndef EACP_BRIDGE_H
#define EACP_BRIDGE_H

#include <stddef.h>
#include <stdint.h>

#include "../client/keycodes.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
-----------------------------------------------------------------------------
Engine lifecycle (C, code/sys/sys_main.c, QEACP_HOST only) - Phase 4

eacp owns the loop: the app calls QEACP_Init once there is a window, then
QEACP_Frame from GPUView::update once per display refresh, the way Emscripten
already drives Com_Frame. QEACP_Frame does not block: com_maxfps defaults to 0
and NET_Sleep never sleeps in this build.

The engine leaves through Sys_Exit (quit, a fatal error). In this build that
does not exit() the process from inside the frame: it unwinds back out of
QEACP_Init/QEACP_Frame (longjmp, C frames only), QEACP_QuitRequested turns
nonzero and the app quits with QEACP_ExitCode. QEACP_Shutdown is the other way
out - the window was closed - and runs the console's "quit" path.
-----------------------------------------------------------------------------
*/
void QEACP_Init( int argc, char **argv );	/* Sys/Com init, no main loop */
void QEACP_Frame( void );					/* one Com_Frame */
void QEACP_Shutdown( void );				/* the app is going away: quit the engine */
int  QEACP_QuitRequested( void );			/* nonzero once the engine has quit */
int  QEACP_ExitCode( void );				/* Sys_Exit's code, once it has */

/*
-----------------------------------------------------------------------------
Input in (C, code/eacp/in_eacp.c) - Phase 4

All of these run on the main thread - eacp's view callbacks and
GPUView::update both do - and queue through Com_QueueEvent, which the next
Com_Frame's Com_EventLoop drains. Each is a no-op until the input system is up
(IN_Init, which the renderer calls once it has the window).
-----------------------------------------------------------------------------
*/

/* A key, already translated by position to a Q3 key (Input.cpp). The console
   key, the repeat policy and the Ctrl/backspace characters are applied here,
   as sdl_input.c does. */
void QEACP_KeyEvent( keyNum_t key, int down, int isRepeat );

/* A typed character (UTF-32), from the platform's text for a key press. */
void QEACP_CharEvent( int utf32 );

/* Relative mouse movement in device counts. Dropped unless the mouse is
   active (locked to the game). */
void QEACP_MouseMotion( int dx, int dy );

/* Focus gained or lost: com_unfocused, and every held key released on loss. */
void QEACP_FocusChanged( int focused );

/* The first gamepad's state, polled once a frame by IN_Frame through
   QEACP_Host_GetGamepad. Axes are SDL GameController's: sticks -32768..32767
   with y down, triggers 0..32767. Buttons are a bitmask in eacp GamepadButton
   order (QEACP_PAD_*). */
enum {
	QEACP_PAD_SOUTH, QEACP_PAD_EAST, QEACP_PAD_WEST, QEACP_PAD_NORTH,
	QEACP_PAD_LEFTSHOULDER, QEACP_PAD_RIGHTSHOULDER,
	QEACP_PAD_LEFTSTICK, QEACP_PAD_RIGHTSTICK,
	QEACP_PAD_START, QEACP_PAD_BACK, QEACP_PAD_HOME,
	QEACP_PAD_DPAD_UP, QEACP_PAD_DPAD_DOWN, QEACP_PAD_DPAD_LEFT, QEACP_PAD_DPAD_RIGHT,
	QEACP_PAD_BUTTON_COUNT
};
enum {
	QEACP_AXIS_LEFTX, QEACP_AXIS_LEFTY, QEACP_AXIS_RIGHTX, QEACP_AXIS_RIGHTY,
	QEACP_AXIS_TRIGGERLEFT, QEACP_AXIS_TRIGGERRIGHT,
	QEACP_AXIS_COUNT
};
typedef struct {
	int			connected;
	int			id;					/* stable while connected */
	uint32_t	buttons;			/* 1 << QEACP_PAD_* */
	int			axes[QEACP_AXIS_COUNT];
} qeacpGamepad_t;

/*
-----------------------------------------------------------------------------
Self-check capture (C, in_eacp.c): while on, QEACP_KeyEvent/QEACP_CharEvent
record what they would have queued instead of queueing it. Used by
QEACP_Host_InputSelfTest.
-----------------------------------------------------------------------------
*/
typedef struct {
	int		type;		/* 1 key, 2 char */
	int		value;		/* keyNum_t / utf32 */
	int		down;
} qeacpCaptured_t;

void QEACP_CaptureBegin( void );
int  QEACP_CaptureEnd( qeacpCaptured_t *out, int max );	/* returns the count */

/* For the C++ side: Com_Printf of a finished string. */
void QEACP_Print( const char *text );

/*
-----------------------------------------------------------------------------
Host services (C++, code/eacp/View.cpp and Input.cpp) - Phase 4
-----------------------------------------------------------------------------
*/
typedef struct {
	int		width;			/* drawable size in pixels */
	int		height;
	float	pixelRatio;		/* pixels per point */
	int		focused;		/* the window has key focus */
	int		fullscreen;
} qeacpWindowInfo_t;

/* The window's current state. Zeroes before there is a window. */
void QEACP_Host_GetWindowInfo( qeacpWindowInfo_t *info );

/* The opaque handle the renderer hands to refimport_t.IN_Init (its
   windowData): the host, which owns the window. NULL before there is one. */
void *QEACP_Host_Window( void );

void QEACP_Host_SetFullscreen( int fullscreen );

/* Lock the pointer to the window and hide it (relative mouse), or release it. */
void QEACP_Host_SetMouseLocked( int locked );

/* Fills *pad from the first connected gamepad; connected = 0 if there is none. */
void QEACP_Host_GetGamepad( qeacpGamepad_t *pad );

/* The clipboard's text, UTF-8, valid until the next call. "" when empty. */
const char *QEACP_Host_GetClipboardText( void );

/* The key-table self-check (console command in_eacpSelfTest): pushes a
   synthetic eacp event for every table entry through the view's own dispatch
   and compares what reaches QEACP_KeyEvent/QEACP_CharEvent with the Q3 key
   expected. Prints a line per failure and a summary; returns the failures. */
int QEACP_Host_InputSelfTest( void );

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
creating it: QEACP_Host_GetWindowInfo for glconfig_t, QEACP_Host_Window for
refimport_t.IN_Init. The backend interface itself (the seam under
renderergl2's GL calls) is defined in Phase 2; until then the eacp client links
the null renderer, code/eacp/tr_null.c.
-----------------------------------------------------------------------------
*/

#ifdef __cplusplus
}
#endif

#endif /* EACP_BRIDGE_H */
