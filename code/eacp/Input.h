#pragma once

// ioquake3-eacp: the platform's input, as the view receives it, on its way to
// the engine (code/eacp/in_eacp.c, through eacp_bridge.h).
//
// The view's callbacks are the one feed for the keyboard, the mouse and the
// wheel, in every mode - console, menus and game alike. Q3 routes keys by its
// own key catchers rather than by which device delivered them, so there is no
// mode to split feeds by, and a character typed into the console reaches it in
// the same stream, and the same order, as the Enter after it. GameInput is used
// for gamepads only (Host.cpp), which nothing else reports.
//
// Keys are translated by *position*: eacp's KeyCode names the physical key
// (macOS virtual key numbering, the same on every platform), and the table in
// Input.cpp gives it the Q3 key a US layout prints on it. What the key types on
// the user's layout arrives separately, as characters, for the console and
// chat. That is what binds want - WASD stays WASD on AZERTY - and it is what
// makes the console key the key left of 1 everywhere.

#include <eacp/Graphics/Graphics/Keyboard.h>
#include <eacp/Graphics/View/View.h>

namespace QEACP::Input
{
void keyEvent(const eacp::Graphics::KeyEvent& event, bool down);
void mouseButton(const eacp::Graphics::MouseEvent& event, bool down);
void mouseMotion(const eacp::Graphics::MouseEvent& event);
void mouseWheel(const eacp::Graphics::MouseEvent& event);

// A finger eacp hands over as the left button (event.fromTouch): Down,
// Dragged or Up, at event.pos in a view width x height points.
void touchAsMouse(const eacp::Graphics::MouseEvent& event, float width, float height);
void setFocus(bool focused);

// macOS's view callbacks report Shift, Ctrl, Alt and Command only as modifier
// state, never as key events (plan.md §5, G8), so on macOS they are polled once
// a frame and the changes become key events. Elsewhere eacp delivers them as
// keys and this does nothing.
void syncModifiers(const eacp::Graphics::ModifierKeys& modifiers);
} // namespace QEACP::Input
