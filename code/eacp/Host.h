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

// The view's render() is running (View::render), and with it the GPU::Frame
// eacp keeps open on the drawable. The engine's window size and full-screen
// requests (r_mode at GLimp_Init, r_fullscreen, the resize check in IN_Frame)
// come from inside it, and a window that changes size there has its
// swapchain resized under that open frame: on D3D12 the frame then records
// into a back buffer ResizeBuffers replaced, and the debug layer stops it
// (#904 COMMAND_LIST_MULTIPLE_SWAPCHAIN_BUFFER_REFERENCES). So while it runs
// they are held, and applyWindowRequests() makes them, in order, from
// View::update, where no frame is open.
void setRendering(bool rendering);
void applyWindowRequests();
} // namespace Host
} // namespace QEACP
