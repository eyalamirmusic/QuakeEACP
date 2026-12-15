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
  - QEACP_Host_*  implemented in C++ (the .cpp files in code/eacp/), called
                  by the engine.

Sound is not in this file: code/eacp/snd_makeasound.cpp implements the
mixer's SNDDMA_* directly, against its own narrow declarations in
snd_makeasound.h, and is shared with the SDL client.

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

/* A finger on the game's view, which eacp hands over as the left button with
   no device movement (a touch screen has no relative motion to report). x, y
   are where the finger is, as a fraction (0..1) of the view; dx, dy how far it
   moved since the last call, in points. In a menu (KEYCATCH_UI) the menu's
   cursor is put under the finger and the finger is mouse 1, so a tap selects
   what it lands on; elsewhere a drag turns the view (QEACP_TouchLook). */
enum {
	QEACP_TOUCH_DOWN, QEACP_TOUCH_MOVE, QEACP_TOUCH_UP
};
void QEACP_TouchPointer( int phase, float x, float y, float dx, float dy );

/* A turn of the view by a finger's drag, in points (in_touchLook counts per
   point, then the usual sensitivity). Dropped in the menus and the console. */
void QEACP_TouchLook( float dx, float dy );

/* The page's on-screen controls (code/eacp/web/index.html): one of the
   actions below pressed or released. The movement and the buttons run their
   commands as a bound key would ("+forward <key> <time>"), with a key number
   of their own, so they never fight the keyboard's; Escape is the Escape key. */
enum {
	QEACP_TOUCH_FORWARD, QEACP_TOUCH_BACK, QEACP_TOUCH_MOVELEFT, QEACP_TOUCH_MOVERIGHT,
	QEACP_TOUCH_ATTACK, QEACP_TOUCH_JUMP, QEACP_TOUCH_CROUCH,
	QEACP_TOUCH_WEAPNEXT, QEACP_TOUCH_WEAPPREV, QEACP_TOUCH_ESCAPE, QEACP_TOUCH_SCORES,
	QEACP_TOUCH_ACTION_COUNT
};
void QEACP_TouchButton( int action, int down );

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
/* The engine is about to block the main thread for a while (a level load, a
   vid_restart): in a page the audio is faded out until it is free again, as
   the browser would otherwise loop the last block it was given (code/eacp/
   Web.cpp). Nothing on the desktops. */
void QEACP_Host_FadeOutSoundWhileBlocked( void );

/* Whether the game itself has the input (in a level, no menu, console or
   chat), called by IN_Frame when it changes: the page shows its on-screen
   controls only then, so a menu's taps reach the menu (code/eacp/Web.cpp).
   Nothing on the desktops. */
void QEACP_Host_SetGameplayInput( int gameplay );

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
Renderer backend - Phase 5a

The window belongs to the app, so the renderer receives it rather than
creating it: QEACP_Host_GetWindowInfo for glconfig_t, QEACP_Host_Window for
refimport_t.IN_Init, QEACP_Host_SetWindowSize for r_mode. The renderer is
renderergl2 on its eacp RHI (code/renderergl2/eacp/: GLimp_* in
tr_glimp_eacp.c, the RHI in tr_rhi_eacp.c/.cpp), or the null renderer
code/eacp/tr_null.c with -DQEACP_RENDERER=NULL. The view hands renderergl2
its GPU frame through code/renderergl2/eacp/RendererEacp.h.
-----------------------------------------------------------------------------
*/

/* Resize the window so its drawable is width x height pixels (r_mode). */
void QEACP_Host_SetWindowSize( int width, int height );

/*
-----------------------------------------------------------------------------
Game data setup (C, code/sys/sys_main.c and code/eacp/gamedata_extract.c),
called by code/eacp/GameData.cpp before QEACP_Init: when no Quake III data
is found, the app offers the Q3A demo or the user's own data before the
engine starts.
-----------------------------------------------------------------------------
*/
#define QEACP_DATA_PATH_MAX 1024

typedef struct {
	char	installPath[ QEACP_DATA_PATH_MAX ];		/* fs_basepath's default */
	char	homeDataPath[ QEACP_DATA_PATH_MAX ];	/* fs_homedatapath's default */
	char	steamPath[ QEACP_DATA_PATH_MAX ];
	char	gogPath[ QEACP_DATA_PATH_MAX ];
	char	microsoftStorePath[ QEACP_DATA_PATH_MAX ];
	char	appPath[ QEACP_DATA_PATH_MAX ];			/* macOS: fs_apppath */
} qeacpDataPaths_t;

/* The default search roots FS_Startup will use, for argv[0]. Empty strings
   for those the platform has none of. Must not be called when com_homepath
   is set on the command line (the home path does not follow it). */
void QEACP_GetDataPaths( const char *argv0, qeacpDataPaths_t *paths );

/* Writes the tar member `member` (no leading "./") of the gzip'd tarball
   starting `offset` bytes into `archivePath` to `outPath`. 0 on success. */
int QEACP_ExtractTarGzMember( const char *archivePath, long offset,
	const char *member, const char *outPath );

#ifdef __cplusplus
}
#endif

#endif /* EACP_BRIDGE_H */
