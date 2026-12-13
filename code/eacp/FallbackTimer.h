#pragma once

// ioquake3-eacp: keeps the engine stepping while the display link does not
// (plan.md G10).
//
// The engine runs one Com_Frame per GPUView::render (View.h), and render is
// driven by the display link. On macOS the display link stops while the
// window is minimised, ordered out or fully covered, and a Wayland compositor
// stops sending frame callbacks to a hidden surface the same way. A stopped
// engine is a stopped server, network and sound mixer: a listen server's
// clients time out, the music runs dry. So while render has not been called
// for a while, a plain timer on the main thread steps the engine instead
// (View::stepWithoutFrame), at about the display rate; the moment the display
// link renders again the timer goes quiet.
//
// A fallback step has no GPU::Frame open, so renderergl2's eacp backend drops
// its draws (RendererEacp.h) while uploads still land. The rest of the
// engine's frame runs as on a displayed one, input polling and the quit
// check included. Nothing is on screen to draw into anyway.
//
// Windows has none: D3D12's GPUView keeps rendering while the window is
// minimised (checked in Phases 4 and 5a), so the timer is compiled out there.

#include <memory>

namespace QEACP
{
struct View;

class FallbackTimer
{
public:
    explicit FallbackTimer(View& view);
    ~FallbackTimer();

    // From the top of View::render: the display link is stepping the
    // engine now.
    static void renderCalled();

private:
    struct Native;
    std::unique_ptr<Native> impl;
};
} // namespace QEACP
