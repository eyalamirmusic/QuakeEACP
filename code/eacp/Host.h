#pragma once

// ioquake3-eacp: what the engine reaches of the app (eacp_bridge.h's
// QEACP_Host_* functions, implemented in Host.cpp), and where the app tells
// it so.
//
// The engine is C and holds no C++ pointers; everything it needs goes through
// this one place, which App fills in when it is built and empties before it is
// torn down. Until then, and after, every QEACP_Host_* answers "no window".

#include <eacp/Graphics/Input/GameInput.h>
#include <eacp/Graphics/Window/Window.h>

namespace QEACP
{
struct View;

namespace Host
{
void attach(eacp::Graphics::Window& window,
            eacp::Graphics::GameInput& gameInput,
            View& view);
void detach();

eacp::Graphics::Window* window();
View* view();

// Key focus, as the window reports it (WindowEvents::onActivationChanged).
void setFocused(bool focused);
bool isFocused();

// Once a frame, before the engine's: drains GameInput and keeps the first
// gamepad's state for IN_Frame (QEACP_Host_GetGamepad).
void pollGameInput();
} // namespace Host
} // namespace QEACP
