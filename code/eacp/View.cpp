// ioquake3-eacp: the window's contents, and the engine's host (View.h).

#include "View.h"
#include "FallbackTimer.h"
#include "GameData.h"
#include "Host.h"
#include "Input.h"
#include "eacp_bridge.h"

#include <eacp/Core/App/App.h>
#include <eacp/Core/App/AppEnvironment.h>
#include <eacp/Graphics/Window/Window.h>

#if QEACP_RENDERER_GL2
#include "RendererEacp.h"
#endif

namespace QEACP
{
View::View()
{
    // A game redraws every refresh, whether or not anything the platform can
    // see has changed.
    setContinuous(true);

    // The engine renders into a target of its own (RendererEacp.h); the
    // drawable only receives it, so multisampling it would buy nothing.
    setSampleCount(1);

    // Neither is a widget's default, and both are a game's: the mouse, and
    // key focus on a click.
    setHandlesMouseEvents(true);
    setGrabsFocusOnMouseDown(true);
}

View::~View() = default;

void View::startEngine()
{
    engineStarted = true;

    // As main() received them (eacp snapshots argv in Main.cpp), argv[0]
    // included: Sys_HostStartup is main() up to its loop. The game data
    // setup adds its own right after argv[0] (GameData.h).
    arguments = GameData::engineArguments();

    if (arguments.empty())
        arguments.emplace_back("ioquake3-eacp");

    for (auto& argument: arguments)
        argv.push_back(argument.data());

    argv.push_back(nullptr);

    QEACP_Init(static_cast<int>(arguments.size()), argv.data());
}

void View::update(Threads::FrameTime)
{
    if (quitting)
        return;

    if (auto* window = getWindow())
        Input::syncModifiers(window->getModifiers());

    Host::pollGameInput();

    quitIfEngineHas();
}

void View::stepWithoutFrame()
{
    if (quitting || !engineStarted)
        return;

    // what update() does ahead of a displayed frame
    update({});

    if (quitting)
        return;

    // No Renderer::beginFrame: with no frame open the backend records
    // nothing, so this frame's draws are dropped and nothing is presented.
    QEACP_Frame();

    // Outside any render, so the app can be followed out right away.
    quitIfEngineHas();
}

void View::render(GPU::Frame& frame)
{
#if QEACP_RENDERER_GL2
    // renderergl2 draws into this frame for as long as the engine's frame runs
    Renderer::beginFrame(frame, sampleCount());
#endif

    // Not before the host has the window: a first paint can come while the
    // App is still being built (setContentView), before Host::attach, and
    // the renderer's GLimp_Init needs the window.
    // Nor before the game data setup has finished (GameData.h).
    if (!quitting && QEACP_Host_Window() != nullptr)
    {
        if (!engineStarted)
        {
            if (GameData::isReady())
                startEngine();
        }
        else
            QEACP_Frame();
    }

#if QEACP_RENDERER_GL2
    // the engine's last finished frame onto the drawable
    Renderer::endFrame();
#else
    // The null renderer draws nothing; the window shows black.
    auto pass = frame.beginPass({Graphics::Color {0.f, 0.f, 0.f}});
    (void) pass;
#endif

    // An engine that quit in this frame is followed out by the next update():
    // Apps::quit from inside a render does not end the app's loop.

    // Stamped at the end, so that a long frame (the engine's start, a map
    // load) is not taken for a stopped display link.
    FallbackTimer::renderCalled();
}

void View::quitIfEngineHas()
{
    // The engine quit itself - the console's quit, a fatal error, nextdemo
    // quit - and has already shut down: the app follows, with its exit code.
    if (!quitting && engineStarted && QEACP_QuitRequested())
    {
        quitting = true;

        // No setContinuous(false) here: this runs inside the display link's
        // tick (update), and on Linux stopping the link replaces the very
        // callback that is running, which then renders through a destroyed
        // closure (G24). render() does nothing once quitting, and the app's
        // loop ends at Apps::quit's async step anyway.
        Apps::quit(QEACP_ExitCode());
    }
}

void View::keyDown(const Graphics::KeyEvent& event)
{
    Input::keyEvent(event, true);
}

void View::keyUp(const Graphics::KeyEvent& event)
{
    Input::keyEvent(event, false);
}

// A finger (event.fromTouch) has a position and no device movement: it goes
// to Input::touchAsMouse, which places the menu's cursor under it.
void View::mouseDown(const Graphics::MouseEvent& event)
{
    if (event.fromTouch)
        touchAsMouse(event);
    else
        Input::mouseButton(event, true);
}

void View::mouseUp(const Graphics::MouseEvent& event)
{
    if (event.fromTouch)
        touchAsMouse(event);
    else
        Input::mouseButton(event, false);
}

void View::mouseMoved(const Graphics::MouseEvent& event)
{
    Input::mouseMotion(event);
}

void View::mouseDragged(const Graphics::MouseEvent& event)
{
    if (event.fromTouch)
        touchAsMouse(event);
    else
        Input::mouseMotion(event);
}

void View::touchAsMouse(const Graphics::MouseEvent& event)
{
    const auto bounds = getLocalBounds();
    Input::touchAsMouse(event, bounds.w, bounds.h);
}

void View::mouseWheel(const Graphics::MouseEvent& event)
{
    Input::mouseWheel(event);
}
} // namespace QEACP
