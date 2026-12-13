#pragma once

#include "FallbackTimer.h"
#include "GameData.h"
#include "Host.h"
#include "Input.h"
#include "View.h"
#include "eacp_bridge.h"

#include <eacp/Graphics/Input/GameInput.h>
#include <eacp/Graphics/Window/Window.h>

namespace QEACP
{
inline Graphics::WindowOptions windowOptions()
{
    auto options = Graphics::WindowOptions {};
    options.width = 1280;
    options.height = 720;
    options.title = "ioquake3 (eacp)";
    return options;
}

// What Apps::run builds and keeps alive. The window is the primary one, so
// closing it quits the app.
//
// Members are destroyed in reverse: the view first, then GameInput, then the
// window, which both of the others need while they exist. The engine is shut
// down before any of them, in ~App, so that on its way out (input letting go
// of the pointer, the renderer's shutdown) it still finds all three.
struct App
{
    App()
    {
        // With game data to start on (or the setup turned off), the window
        // holds the game from the start, as it always has. Without, it holds
        // the setup's view until the setup is done (GameData.h); the engine
        // does not start before then (View::render).
        const auto ready = GameData::prepare();

        if (ready)
            showGame();
        else
            window.setContentView(setup.view());

        window.events.onActivationChanged = [](bool isKey)
        { Input::setFocus(isKey); };

        Host::attach(window, gameInput, view);

        if (!ready)
            setup.begin([this] { showGame(); });
    }

    void showGame()
    {
        window.setContentView(view);
        view.focus();
    }

    ~App()
    {
        // The window was closed, or the OS asked the app to quit: the
        // console's quit path. A no-op when the engine quit first.
        QEACP_Shutdown();
        Host::detach();
    }

    Graphics::Window window {windowOptions()};

    // Gamepads only (Input.h); keys and the mouse come from the view.
    Graphics::GameInput gameInput {window};

    View view;

    // The game data setup and its view, before the engine starts
    GameData::Setup setup {window};

    // Steps the engine while the display link does not (G10). Destroyed
    // first, so it never calls into a view that is going away.
    FallbackTimer fallbackTimer {view};
};
} // namespace QEACP
