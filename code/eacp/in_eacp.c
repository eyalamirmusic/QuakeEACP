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
in_eacp.c - the engine half of ioquake3-eacp's input (sdl_input.c's job).

eacp pushes input: its view callbacks (code/eacp/Input.cpp) translate each key
by position to a Q3 key and call in here, on the main thread, between frames.
This file applies what sdl_input.c applied to SDL's events - the console key,
the auto-repeat policy, Ctrl and backspace characters, the mouse being active
or not - and queues the result with Com_QueueEvent, which the next
Com_EventLoop drains. Nothing is polled except the gamepad, whose state is
read once a frame and turned into keys and axes exactly as IN_GamepadMove does.

IN_Frame keeps the mouse-lock policy (console down, loading, unfocused: let
the pointer go) and the deferred vid_restart after a window resize.
*/

#include "../client/client.h"
#include "../sys/sys_local.h"
#include "eacp_bridge.h"

#define CTRL(a) ((a)-'a'+1)
#define MAX_CONSOLE_KEYS 16

static cvar_t *in_keyboardDebug     = NULL;

static cvar_t *in_mouse             = NULL;
static cvar_t *in_nograb            = NULL;

static cvar_t *in_joystick          = NULL;
static cvar_t *in_joystickThreshold = NULL;
static cvar_t *in_joystickUseAnalog = NULL;

static qboolean inputActive = qfalse;	// between IN_Init and IN_Shutdown
static qboolean mouseAvailable = qfalse;
static qboolean mouseActive = qfalse;
static qboolean windowFocused = qtrue;

static int vidRestartTime = 0;
static keyNum_t lastKeyDown = 0;

// What this file has pressed and not yet released, so losing focus can
// release it: the key-ups go to whichever window took focus.
static qboolean heldKeys[ MAX_KEYS ];

// The self-check (QEACP_Host_InputSelfTest)
#define MAX_CAPTURED 1024
static qboolean capturing = qfalse;
static qeacpCaptured_t captured[ MAX_CAPTURED ];
static int numCaptured = 0;

/*
===============
IN_QueueKey / IN_QueueChar

The two places an event leaves for the engine, or for the self-check.
===============
*/
static void IN_QueueKey( keyNum_t key, qboolean down )
{
	if( capturing )
	{
		if( numCaptured < MAX_CAPTURED )
		{
			captured[ numCaptured ].type = 1;
			captured[ numCaptured ].value = key;
			captured[ numCaptured ].down = down;
			numCaptured++;
		}
		return;
	}

	if( key > 0 && key < MAX_KEYS )
		heldKeys[ key ] = down;

	Com_QueueEvent( 0, SE_KEY, key, down, 0, NULL );
}

static void IN_QueueChar( int character )
{
	if( capturing )
	{
		if( numCaptured < MAX_CAPTURED )
		{
			captured[ numCaptured ].type = 2;
			captured[ numCaptured ].value = character;
			captured[ numCaptured ].down = 0;
			numCaptured++;
		}
		return;
	}

	Com_QueueEvent( 0, SE_CHAR, character, 0, 0, NULL );
}

void QEACP_CaptureBegin( void )
{
	capturing = qtrue;
	numCaptured = 0;
	lastKeyDown = 0;
}

int QEACP_CaptureEnd( qeacpCaptured_t *out, int max )
{
	int count = numCaptured < max ? numCaptured : max;

	Com_Memcpy( out, captured, count * sizeof( *out ) );
	capturing = qfalse;
	numCaptured = 0;
	lastKeyDown = 0;

	return count;
}

void QEACP_Print( const char *text )
{
	Com_Printf( "%s", text );
}

/*
===============
IN_IsConsoleKey

sdl_input.c's, unchanged: cl_consoleKeys lists Q3 key names and characters
(hex) that open the console instead of being bound or typed.
===============
*/
static qboolean IN_IsConsoleKey( keyNum_t key, int character )
{
	typedef struct consoleKey_s
	{
		enum
		{
			QUAKE_KEY,
			CHARACTER
		} type;

		union
		{
			keyNum_t key;
			int character;
		} u;
	} consoleKey_t;

	static consoleKey_t consoleKeys[ MAX_CONSOLE_KEYS ];
	static int numConsoleKeys = 0;
	int i;

	// Only parse the variable when it changes
	if( cl_consoleKeys->modified )
	{
		char *text_p, *token;

		cl_consoleKeys->modified = qfalse;
		text_p = cl_consoleKeys->string;
		numConsoleKeys = 0;

		while( numConsoleKeys < MAX_CONSOLE_KEYS )
		{
			consoleKey_t *c = &consoleKeys[ numConsoleKeys ];
			int charCode = 0;

			token = COM_Parse( &text_p );
			if( !token[ 0 ] )
				break;

			charCode = Com_HexStrToInt( token );

			if( charCode > 0 )
			{
				c->type = CHARACTER;
				c->u.character = charCode;
			}
			else
			{
				c->type = QUAKE_KEY;
				c->u.key = Key_StringToKeynum( token );

				// 0 isn't a key
				if( c->u.key <= 0 )
					continue;
			}

			numConsoleKeys++;
		}
	}

	// If the character is the same as the key, prefer the character
	if( key == character )
		key = 0;

	for( i = 0; i < numConsoleKeys; i++ )
	{
		consoleKey_t *c = &consoleKeys[ i ];

		switch( c->type )
		{
			case QUAKE_KEY:
				if( key && c->u.key == key )
					return qtrue;
				break;

			case CHARACTER:
				if( c->u.character == character )
					return qtrue;
				break;
		}
	}

	return qfalse;
}

/*
===============
QEACP_KeyEvent

SDL_KEYDOWN / SDL_KEYUP in sdl_input.c's IN_ProcessEvents.
===============
*/
void QEACP_KeyEvent( keyNum_t key, int down, int isRepeat )
{
	if( !inputActive && !capturing )
		return;

	if( key <= 0 || key >= MAX_KEYS )
	{
		if( down )
			lastKeyDown = 0;
		return;
	}

	if( in_keyboardDebug && in_keyboardDebug->integer )
		Com_Printf( "  Key %d (%s) %s%s\n", key, Key_KeynumToString( key ),
			down ? "down" : "up", isRepeat ? " (repeat)" : "" );

	if( IN_IsConsoleKey( key, 0 ) )
	{
		// Console keys can't be bound or generate characters
		key = K_CONSOLE;
	}

	if( down )
	{
		// Auto-repeat only reaches the console, the menus and chat
		if( isRepeat && Key_GetCatcher( ) == 0 )
			return;

		IN_QueueKey( key, qtrue );

		if( key == K_BACKSPACE )
			IN_QueueChar( CTRL('h') );
		else if( keys[K_CTRL].down && key >= 'a' && key <= 'z' )
			IN_QueueChar( CTRL(key) );

		lastKeyDown = key;
	}
	else
	{
		IN_QueueKey( key, qfalse );
		lastKeyDown = 0;
	}
}

/*
===============
QEACP_CharEvent

SDL_TEXTINPUT. The platform's text carries control characters too (Enter,
Tab, Escape, Backspace, Ctrl+letter) which SDL's never did: the keys above
already account for those, so they are dropped here.
===============
*/
void QEACP_CharEvent( int utf32 )
{
	if( !inputActive && !capturing )
		return;

	if( lastKeyDown == K_CONSOLE )
		return;

	if( utf32 < ' ' || utf32 == 0x7F )
		return;

	if( IN_IsConsoleKey( 0, utf32 ) )
	{
		IN_QueueKey( K_CONSOLE, qtrue );
		IN_QueueKey( K_CONSOLE, qfalse );
	}
	else
		IN_QueueChar( utf32 );
}

/*
===============
QEACP_MouseMotion
===============
*/
void QEACP_MouseMotion( int dx, int dy )
{
	if( !inputActive || !mouseActive )
		return;

	if( !dx && !dy )
		return;

	Com_QueueEvent( 0, SE_MOUSE, dx, dy, 0, NULL );
}

/*
===============
QEACP_FocusChanged
===============
*/
void QEACP_FocusChanged( int focused )
{
	int i;

	windowFocused = focused ? qtrue : qfalse;

	if( !inputActive )
		return;

	Cvar_SetValue( "com_unfocused", !windowFocused );

	if( windowFocused )
		return;

	for( i = 1; i < MAX_KEYS; i++ )
	{
		if( heldKeys[ i ] )
			IN_QueueKey( i, qfalse );
	}
	lastKeyDown = 0;
}

/*
===============
IN_ActivateMouse / IN_DeactivateMouse
===============
*/
static void IN_ActivateMouse( qboolean isFullscreen )
{
	if( !mouseAvailable )
		return;

	// in_nograb makes no sense in fullscreen mode
	if( !isFullscreen && in_nograb->integer )
	{
		if( mouseActive )
			QEACP_Host_SetMouseLocked( 0 );
		mouseActive = qfalse;
		return;
	}

	if( !mouseActive )
		QEACP_Host_SetMouseLocked( 1 );

	mouseActive = qtrue;
}

static void IN_DeactivateMouse( void )
{
	if( mouseActive )
		QEACP_Host_SetMouseLocked( 0 );

	mouseActive = qfalse;
}

/*
===============
The gamepad: sdl_input.c's IN_GamepadMove on eacp's GameInput state
===============
*/
static struct
{
	int id;
	uint32_t buttons;
	int oldaaxes[ QEACP_AXIS_COUNT ];
} padState = { -1 };

static qboolean KeyToAxisAndSign(int keynum, int *outAxis, int *outSign)
{
	char *bind;

	if (!keynum)
		return qfalse;

	bind = Key_GetBinding(keynum);

	if (!bind || *bind != '+')
		return qfalse;

	*outSign = 0;

	if (Q_stricmp(bind, "+forward") == 0)
	{
		*outAxis = j_forward_axis->integer;
		*outSign = j_forward->value > 0.0f ? 1 : -1;
	}
	else if (Q_stricmp(bind, "+back") == 0)
	{
		*outAxis = j_forward_axis->integer;
		*outSign = j_forward->value > 0.0f ? -1 : 1;
	}
	else if (Q_stricmp(bind, "+moveleft") == 0)
	{
		*outAxis = j_side_axis->integer;
		*outSign = j_side->value > 0.0f ? -1 : 1;
	}
	else if (Q_stricmp(bind, "+moveright") == 0)
	{
		*outAxis = j_side_axis->integer;
		*outSign = j_side->value > 0.0f ? 1 : -1;
	}
	else if (Q_stricmp(bind, "+lookup") == 0)
	{
		*outAxis = j_pitch_axis->integer;
		*outSign = j_pitch->value > 0.0f ? -1 : 1;
	}
	else if (Q_stricmp(bind, "+lookdown") == 0)
	{
		*outAxis = j_pitch_axis->integer;
		*outSign = j_pitch->value > 0.0f ? 1 : -1;
	}
	else if (Q_stricmp(bind, "+left") == 0)
	{
		*outAxis = j_yaw_axis->integer;
		*outSign = j_yaw->value > 0.0f ? 1 : -1;
	}
	else if (Q_stricmp(bind, "+right") == 0)
	{
		*outAxis = j_yaw_axis->integer;
		*outSign = j_yaw->value > 0.0f ? -1 : 1;
	}
	else if (Q_stricmp(bind, "+moveup") == 0)
	{
		*outAxis = j_up_axis->integer;
		*outSign = j_up->value > 0.0f ? 1 : -1;
	}
	else if (Q_stricmp(bind, "+movedown") == 0)
	{
		*outAxis = j_up_axis->integer;
		*outSign = j_up->value > 0.0f ? -1 : 1;
	}

	return *outSign != 0;
}

static const keyNum_t padKeys[ QEACP_PAD_BUTTON_COUNT ] =
{
	K_PAD0_A,				// South
	K_PAD0_B,				// East
	K_PAD0_X,				// West
	K_PAD0_Y,				// North
	K_PAD0_LEFTSHOULDER,
	K_PAD0_RIGHTSHOULDER,
	K_PAD0_LEFTSTICK_CLICK,
	K_PAD0_RIGHTSTICK_CLICK,
	K_PAD0_START,
	K_PAD0_BACK,
	K_PAD0_GUIDE,			// Home
	K_PAD0_DPAD_UP,
	K_PAD0_DPAD_DOWN,
	K_PAD0_DPAD_LEFT,
	K_PAD0_DPAD_RIGHT
};

static void IN_ReleaseGamepad( void )
{
	int i;

	for( i = 0; i < QEACP_PAD_BUTTON_COUNT; i++ )
	{
		if( padState.buttons & ( 1u << i ) )
			IN_QueueKey( padKeys[ i ], qfalse );
	}

	padState.buttons = 0;
	Com_Memset( padState.oldaaxes, 0, sizeof( padState.oldaaxes ) );
	padState.id = -1;
}

static void IN_GamepadMove( void )
{
	qeacpGamepad_t pad;
	int i;
	int translatedAxes[MAX_JOYSTICK_AXIS];
	qboolean translatedAxesSet[MAX_JOYSTICK_AXIS];

	if( !in_joystick->integer )
	{
		if( padState.id >= 0 )
			IN_ReleaseGamepad( );
		return;
	}

	Com_Memset( &pad, 0, sizeof( pad ) );
	QEACP_Host_GetGamepad( &pad );

	if( !pad.connected || pad.id != padState.id )
	{
		if( padState.id >= 0 )
		{
			Com_Printf( "Gamepad %d disconnected\n", padState.id );
			IN_ReleaseGamepad( );
		}

		if( !pad.connected )
			return;

		Com_Printf( "Gamepad %d connected\n", pad.id );
		padState.id = pad.id;
	}

	// check buttons
	for (i = 0; i < QEACP_PAD_BUTTON_COUNT; i++)
	{
		uint32_t bit = 1u << i;
		qboolean pressed = ( pad.buttons & bit ) != 0;

		if (pressed != ( ( padState.buttons & bit ) != 0 ))
		{
			IN_QueueKey( padKeys[ i ], pressed );
			padState.buttons ^= bit;
		}
	}

	// must defer translated axes until all real axes are processed
	// must be done this way to prevent a later mapped axis from zeroing out a previous one
	if (in_joystickUseAnalog->integer)
	{
		for (i = 0; i < MAX_JOYSTICK_AXIS; i++)
		{
			translatedAxes[i] = 0;
			translatedAxesSet[i] = qfalse;
		}
	}

	// check axes
	for (i = 0; i < QEACP_AXIS_COUNT; i++)
	{
		int axis = pad.axes[ i ];
		int oldAxis = padState.oldaaxes[i];

		// Smoothly ramp from dead zone to maximum value
		float f = ((float)abs(axis) / 32767.0f - in_joystickThreshold->value) / (1.0f - in_joystickThreshold->value);

		if (f < 0.0f)
			f = 0.0f;

		axis = (int)(32767 * ((axis < 0) ? -f : f));

		if (axis != oldAxis)
		{
			const int negMap[QEACP_AXIS_COUNT] = { K_PAD0_LEFTSTICK_LEFT,  K_PAD0_LEFTSTICK_UP,   K_PAD0_RIGHTSTICK_LEFT,  K_PAD0_RIGHTSTICK_UP, 0, 0 };
			const int posMap[QEACP_AXIS_COUNT] = { K_PAD0_LEFTSTICK_RIGHT, K_PAD0_LEFTSTICK_DOWN, K_PAD0_RIGHTSTICK_RIGHT, K_PAD0_RIGHTSTICK_DOWN, K_PAD0_LEFTTRIGGER, K_PAD0_RIGHTTRIGGER };

			qboolean posAnalog = qfalse, negAnalog = qfalse;
			int negKey = negMap[i];
			int posKey = posMap[i];

			if (in_joystickUseAnalog->integer)
			{
				int posAxis = 0, posSign = 0, negAxis = 0, negSign = 0;

				// get axes and axes signs for keys if available
				posAnalog = KeyToAxisAndSign(posKey, &posAxis, &posSign);
				negAnalog = KeyToAxisAndSign(negKey, &negAxis, &negSign);

				// positive to negative/neutral -> keyup if axis hasn't yet been set
				if (posAnalog && !translatedAxesSet[posAxis] && oldAxis > 0 && axis <= 0)
				{
					translatedAxes[posAxis] = 0;
					translatedAxesSet[posAxis] = qtrue;
				}

				// negative to positive/neutral -> keyup if axis hasn't yet been set
				if (negAnalog && !translatedAxesSet[negAxis] && oldAxis < 0 && axis >= 0)
				{
					translatedAxes[negAxis] = 0;
					translatedAxesSet[negAxis] = qtrue;
				}

				// negative/neutral to positive -> keydown
				if (posAnalog && axis > 0)
				{
					translatedAxes[posAxis] = axis * posSign;
					translatedAxesSet[posAxis] = qtrue;
				}

				// positive/neutral to negative -> keydown
				if (negAnalog && axis < 0)
				{
					translatedAxes[negAxis] = -axis * negSign;
					translatedAxesSet[negAxis] = qtrue;
				}
			}

			// keyups first so they get overridden by keydowns later

			// positive to negative/neutral -> keyup
			if (!posAnalog && posKey && oldAxis > 0 && axis <= 0)
				IN_QueueKey( posKey, qfalse );

			// negative to positive/neutral -> keyup
			if (!negAnalog && negKey && oldAxis < 0 && axis >= 0)
				IN_QueueKey( negKey, qfalse );

			// negative/neutral to positive -> keydown
			if (!posAnalog && posKey && oldAxis <= 0 && axis > 0)
				IN_QueueKey( posKey, qtrue );

			// positive/neutral to negative -> keydown
			if (!negAnalog && negKey && oldAxis >= 0 && axis < 0)
				IN_QueueKey( negKey, qtrue );

			padState.oldaaxes[i] = axis;
		}
	}

	// set translated axes
	if (in_joystickUseAnalog->integer)
	{
		for (i = 0; i < MAX_JOYSTICK_AXIS; i++)
		{
			if (translatedAxesSet[i])
				Com_QueueEvent(0, SE_JOYSTICK_AXIS, i, translatedAxes[i], 0, NULL);
		}
	}
}

/*
===============
IN_SelfTest_f
===============
*/
static void IN_SelfTest_f( void )
{
	int failures = QEACP_Host_InputSelfTest( );

	Com_Printf( "in_eacpSelfTest: %s\n", failures ? "FAILED" : "passed" );
}

/*
===============
IN_Frame
===============
*/
void IN_Frame( void )
{
	qboolean loading;
	qeacpWindowInfo_t window;

	if( !inputActive )
		return;

	IN_GamepadMove( );

	QEACP_Host_GetWindowInfo( &window );

	// If not DISCONNECTED (main menu) or ACTIVE (in game), we're loading
	loading = ( clc.state != CA_DISCONNECTED && clc.state != CA_ACTIVE );

	cls.glconfig.isFullscreen = window.fullscreen ? qtrue : qfalse;

	if( !cls.glconfig.isFullscreen && ( Key_GetCatcher( ) & KEYCATCH_CONSOLE ) )
	{
		// Console is down in windowed mode
		IN_DeactivateMouse( );
	}
	else if( !cls.glconfig.isFullscreen && loading )
	{
		// Loading in windowed mode
		IN_DeactivateMouse( );
	}
	else if( !windowFocused )
	{
		// Window not got focus
		IN_DeactivateMouse( );
	}
	else
		IN_ActivateMouse( cls.glconfig.isFullscreen );

	// The window was resized (the user, or full screen): the renderer reads its
	// size from the window at registration, so restart it once the size has
	// settled, as sdl_input.c does after SDL_WINDOWEVENT_RESIZED.
	if( window.width > 0 && window.height > 0 &&
		( window.width != cls.glconfig.vidWidth || window.height != cls.glconfig.vidHeight ) )
	{
		if( vidRestartTime == 0 )
			vidRestartTime = Sys_Milliseconds( ) + 1000;
	}
	else
		vidRestartTime = 0;

	if( ( vidRestartTime != 0 ) && ( vidRestartTime < Sys_Milliseconds( ) ) )
	{
		vidRestartTime = 0;

		// Only r_mode -2 takes the window's size. A fixed mode draws at the
		// mode's size and stretches it over the window, and a restart would
		// only ask for the mode's size again: ask for it without one. On
		// Wayland the renderer's first request can be undone by a configure
		// that still names the window's old size, and the restart that
		// followed reloaded the renderer in the middle of a timedemo.
		if( Cvar_VariableIntegerValue( "r_mode" ) == -2 )
			Cbuf_AddText( "vid_restart\n" );
		else if( !window.fullscreen )
			QEACP_Host_SetWindowSize( cls.glconfig.vidWidth, cls.glconfig.vidHeight );
	}
}

/*
===============
IN_Init

Called by the renderer once it has the window (refimport_t.IN_Init); under
eacp windowData is the host (QEACP_Host_Window), which already owns it.
===============
*/
void IN_Init( void *windowData )
{
	qeacpWindowInfo_t window;

	if( !windowData )
	{
		Com_Error( ERR_FATAL, "IN_Init called without the eacp host's window" );
		return;
	}

	Com_DPrintf( "\n------- Input Initialization -------\n" );

	in_keyboardDebug = Cvar_Get( "in_keyboardDebug", "0", CVAR_ARCHIVE );

	// mouse variables
	in_mouse = Cvar_Get( "in_mouse", "1", CVAR_ARCHIVE );
	in_nograb = Cvar_Get( "in_nograb", "0", CVAR_ARCHIVE );

	in_joystick = Cvar_Get( "in_joystick", "0", CVAR_ARCHIVE|CVAR_LATCH );
	in_joystickThreshold = Cvar_Get( "joy_threshold", "0.15", CVAR_ARCHIVE );
	in_joystickUseAnalog = Cvar_Get( "in_joystickUseAnalog", "0", CVAR_ARCHIVE );

	Cmd_AddCommand( "in_eacpSelfTest", IN_SelfTest_f );

	mouseAvailable = ( in_mouse->value != 0 );
	mouseActive = qfalse;
	QEACP_Host_SetMouseLocked( 0 );

	QEACP_Host_GetWindowInfo( &window );
	windowFocused = window.focused ? qtrue : qfalse;
	Cvar_SetValue( "com_unfocused", !windowFocused );
	Cvar_SetValue( "com_minimized", 0 );

	Com_Memset( heldKeys, 0, sizeof( heldKeys ) );
	lastKeyDown = 0;
	padState.id = -1;
	padState.buttons = 0;
	Com_Memset( padState.oldaaxes, 0, sizeof( padState.oldaaxes ) );

	inputActive = qtrue;

	Com_DPrintf( "------------------------------------\n" );
}

/*
===============
IN_Shutdown
===============
*/
void IN_Shutdown( void )
{
	if( !inputActive )
		return;

	IN_DeactivateMouse( );
	mouseAvailable = qfalse;

	Cmd_RemoveCommand( "in_eacpSelfTest" );

	inputActive = qfalse;
}

/*
===============
IN_Restart
===============
*/
void IN_Restart( void )
{
	void *window = QEACP_Host_Window( );

	if( !inputActive || !window )
	{
		Com_Printf( "in_restart: Cannot restart input while video is shutdown\n" );
		return;
	}

	IN_Shutdown( );
	IN_Init( window );
}
