// ioquake3-eacp: the window's contents, and the engine's host (View.h).

#include "View.h"
#include "FallbackTimer.h"
#include "Host.h"
#include "Input.h"
#include "eacp_bridge.h"

#include <eacp/Core/App/App.h>
#include <eacp/Core/App/AppEnvironment.h>
#include <eacp/Graphics/Window/Window.h>

namespace QEACP
{
View::View()
{
    // A game redraws every refresh, whether or not anything the platform can
    // see has changed.
    setContinuous(true);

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
    // included: Sys_HostStartup is main() up to its loop.
    arguments.assign(Apps::commandLineArgs().begin(), Apps::commandLineArgs().end());

    if (arguments.empty())
        arguments.emplace_back("ioquake3-eacp");

    for (auto& argument: arguments)
        argv.push_back(argument.data());

    argv.push_back(nullptr);

    QEACP_Init(static_cast<int>(arguments.size()), argv.data());
}

void View::update(Threads::FrameTime)
{
    FallbackTimer::updateCalled();

    if (quitting)
        return;

    if (auto* window = getWindow())
        Input::syncModifiers(window->getModifiers());

    Host::pollGameInput();

    if (!engineStarted)
        startEngine();
    else
        QEACP_Frame();

    // The engine quit itself - the console's quit, a fatal error, nextdemo
    // quit - and has already shut down: the app follows, with its exit code.
    if (QEACP_QuitRequested())
    {
        quitting = true;
        setContinuous(false);
        Apps::quit(QEACP_ExitCode());
    }
}

void View::render(GPU::Frame& frame)
{
    // The null renderer draws nothing; the window shows black.
    auto pass = frame.beginPass({Graphics::Color {0.f, 0.f, 0.f}});
    (void) pass;
}

void View::keyDown(const Graphics::KeyEvent& event)
{
    Input::keyEvent(event, true);
}

void View::keyUp(const Graphics::KeyEvent& event)
{
    Input::keyEvent(event, false);
}

void View::mouseDown(const Graphics::MouseEvent& event)
{
    Input::mouseButton(event, true);
}

void View::mouseUp(const Graphics::MouseEvent& event)
{
    Input::mouseButton(event, false);
}

void View::mouseMoved(const Graphics::MouseEvent& event)
{
    Input::mouseMotion(event);
}

void View::mouseDragged(const Graphics::MouseEvent& event)
{
    Input::mouseMotion(event);
}

void View::mouseWheel(const Graphics::MouseEvent& event)
{
    Input::mouseWheel(event);
}
} // namespace QEACP
