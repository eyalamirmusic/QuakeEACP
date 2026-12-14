// ioquake3-eacp: the QEACP_Host_* half of eacp_bridge.h - the window, the
// pointer lock, full screen, the clipboard and the gamepad, as the engine asks
// for them.

#include "Host.h"
#include "View.h"
#include "eacp_bridge.h"

#include <eacp/Core/App/Clipboard.h>

#ifdef __EMSCRIPTEN__
#include "Web.h"
#endif

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace QEACP::Host
{
namespace
{
eacp::Graphics::Window* hostWindow = nullptr;
eacp::Graphics::GameInput* hostGameInput = nullptr;
View* hostView = nullptr;

// A window opens with key focus; WindowEvents::onActivationChanged keeps it
// right from then on.
bool focused = true;

qeacpGamepad_t gamepad {};

// setRendering (Host.h): the window requests made while the view renders,
// in the order they were made, and the full-screen state the last of them
// asks for, which is what the engine is told the window is.
bool rendering = false;
std::vector<std::function<void(eacp::Graphics::Window&)>> windowRequests;
std::optional<bool> requestedFullscreen;

int toAxis(float value)
{
    const auto scaled = std::lround(std::clamp(value, -1.0f, 1.0f) * 32767.0f);
    return static_cast<int>(scaled);
}
} // namespace

void attach(eacp::Graphics::Window& window,
            eacp::Graphics::GameInput& gameInput,
            View& view)
{
    hostWindow = &window;
    hostGameInput = &gameInput;
    hostView = &view;
}

void detach()
{
    hostWindow = nullptr;
    hostGameInput = nullptr;
    hostView = nullptr;
    windowRequests.clear();
    requestedFullscreen.reset();
}

void setRendering(bool isRendering)
{
    rendering = isRendering;
}

void applyWindowRequests()
{
    auto requests = std::move(windowRequests);
    windowRequests.clear();
    requestedFullscreen.reset();

    if (hostWindow == nullptr)
        return;

    for (auto& request: requests)
        request(*hostWindow);
}

namespace
{
// Made now, or held until applyWindowRequests when the view is rendering.
void requestWindow(std::function<void(eacp::Graphics::Window&)> request)
{
    if (hostWindow == nullptr)
        return;

    if (rendering)
        windowRequests.push_back(std::move(request));
    else
        request(*hostWindow);
}

// The window's full-screen state as the engine asked for it last
bool isFullScreen()
{
    if (requestedFullscreen)
        return *requestedFullscreen;

    return hostWindow != nullptr && hostWindow->isFullScreen();
}

void requestFullScreen(bool fullScreen)
{
    if (hostWindow == nullptr || isFullScreen() == fullScreen)
        return;

    if (rendering)
        requestedFullscreen = fullScreen;

    requestWindow(
        [fullScreen](eacp::Graphics::Window& window)
        {
            if (window.isFullScreen() != fullScreen)
                window.setFullScreen(fullScreen);
        });
}
} // namespace

eacp::Graphics::Window* window()
{
    return hostWindow;
}

View* view()
{
    return hostView;
}

void setFocused(bool isFocused)
{
    focused = isFocused;
}

bool isFocused()
{
    return focused;
}

void pollGameInput()
{
    using eacp::Graphics::GamepadAxis;
    using eacp::Graphics::GamepadButton;

    gamepad = {};

    if (hostGameInput == nullptr)
        return;

    // Drained every frame, gamepad or not, so GameInput's queue (which also
    // records the window's keys and mouse) never fills up.
    const auto& frame = hostGameInput->snapshot();

    if (frame.gamepads().empty())
        return;

    const auto& pad = frame.gamepads().front();

    gamepad.connected = 1;
    gamepad.id = pad.id();

    for (int i = 0; i < QEACP_PAD_BUTTON_COUNT; ++i)
        if (pad.isDown(static_cast<GamepadButton>(i)))
            gamepad.buttons |= 1u << i;

    // eacp's sticks are y up and its triggers 0..1; SDL GameController's,
    // which IN_GamepadMove is written against, are y down and 0..32767.
    gamepad.axes[QEACP_AXIS_LEFTX] = toAxis(pad.axis(GamepadAxis::LeftX));
    gamepad.axes[QEACP_AXIS_LEFTY] = toAxis(-pad.axis(GamepadAxis::LeftY));
    gamepad.axes[QEACP_AXIS_RIGHTX] = toAxis(pad.axis(GamepadAxis::RightX));
    gamepad.axes[QEACP_AXIS_RIGHTY] = toAxis(-pad.axis(GamepadAxis::RightY));
    gamepad.axes[QEACP_AXIS_TRIGGERLEFT] =
        toAxis(pad.axis(GamepadAxis::LeftTrigger));
    gamepad.axes[QEACP_AXIS_TRIGGERRIGHT] =
        toAxis(pad.axis(GamepadAxis::RightTrigger));
}
} // namespace QEACP::Host

// The GamepadButton order QEACP_PAD_* mirrors.
static_assert((int) eacp::Graphics::GamepadButton::South == QEACP_PAD_SOUTH);
static_assert((int) eacp::Graphics::GamepadButton::Home == QEACP_PAD_HOME);
static_assert((int) eacp::Graphics::GamepadButton::DpadRight == QEACP_PAD_DPAD_RIGHT);
static_assert((int) eacp::Graphics::GamepadButton::Count == QEACP_PAD_BUTTON_COUNT);

using namespace QEACP;

extern "C" void QEACP_Host_GetWindowInfo(qeacpWindowInfo_t* info)
{
    *info = {};

    auto* view = Host::view();
    auto* window = Host::window();

    if (view == nullptr || window == nullptr)
        return;

    const auto bounds = view->getLocalBounds();
    const auto scale = view->backingScale() > 0.f ? view->backingScale() : 1.f;

    info->width = static_cast<int>(std::lround(bounds.w * scale));
    info->height = static_cast<int>(std::lround(bounds.h * scale));
    info->pixelRatio = scale;
    info->focused = Host::isFocused() ? 1 : 0;

    // as asked for, when the request waits for the view's render to end
    // (Host::setRendering): GLimp_Init sizes only a window that is not
    info->fullscreen = Host::isFullScreen() ? 1 : 0;
}

extern "C" void* QEACP_Host_Window(void)
{
    return Host::window();
}

extern "C" void QEACP_Host_SetFullscreen(int fullscreen)
{
    Host::requestFullScreen(fullscreen != 0);
}

extern "C" void QEACP_Host_SetWindowSize(int width, int height)
{
    auto* view = Host::view();

    if (view == nullptr || Host::window() == nullptr || width <= 0 || height <= 0)
        return;

    // The engine counts pixels, the window points
    const auto scale = view->backingScale() > 0.f ? view->backingScale() : 1.f;
    const auto size = eacp::Graphics::Point {(float) width / scale, (float) height / scale};

    Host::requestWindow([size](eacp::Graphics::Window& window) { window.setSize(size); });
}

extern "C" void QEACP_Host_SetMouseLocked(int locked)
{
#ifdef __EMSCRIPTEN__
    // The page takes the pointer on the next click when the lock asked for
    // here is refused for want of a user gesture (Web.h)
    Web::setPointerWanted(locked != 0);
#endif

    if (auto* window = Host::window())
        if (window->isMouseLocked() != (locked != 0))
            window->setMouseLocked(locked != 0);
}

#ifndef __EMSCRIPTEN__
// Only a page's audio keeps playing its last block while the main thread is
// busy (Web.cpp); a native device's callback runs on a thread of its own.
extern "C" void QEACP_Host_FadeOutSoundWhileBlocked(void)
{
}
#endif

extern "C" void QEACP_Host_GetGamepad(qeacpGamepad_t* pad)
{
    // pollGameInput's copy, taken this frame before the engine's
    *pad = Host::window() != nullptr ? Host::gamepad : qeacpGamepad_t {};
}

extern "C" const char* QEACP_Host_GetClipboardText(void)
{
    static std::string text;

    text = eacp::Clipboard::getText();
    return text.c_str();
}
