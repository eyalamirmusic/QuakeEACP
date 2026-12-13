#pragma once

// ioquake3-eacp: keeps the engine stepping while the display link does not
// (plan.md G10).
//
// The engine runs one Com_Frame per GPUView::update, and update is driven by
// the display link. On macOS the display link stops while the window is
// minimised, ordered out or fully covered, and a Wayland compositor stops
// sending frame callbacks to a hidden surface the same way. A stopped engine
// is a stopped server, network and sound mixer: a listen server's clients
// time out, the music runs dry. So while update has not been called for a
// while, a plain timer on the main thread calls it instead, at about the
// display rate; the moment the display link ticks again the timer goes quiet.
//
// Windows has none: D3D12's GPUView::update was checked to keep ticking while
// the window is minimised (Phase 4).
//
// The view's update() is the one way the engine is stepped, so input polling
// and the quit check run on fallback frames exactly as on display frames.
// Phase 5 note: once Com_Frame moves into render() (to draw into eacp's open
// Frame), a fallback frame has no Frame to draw into, and the renderer will
// have to skip drawing on it.

#include <eacp/GPU/GPU.h>

#include <memory>

namespace QEACP
{
class FallbackTimer
{
public:
    explicit FallbackTimer(eacp::GPU::GPUView& view);
    ~FallbackTimer();

    // From the top of View::update: the display link (or this timer) is
    // stepping the engine now.
    static void updateCalled();

private:
    struct Native;
    std::unique_ptr<Native> impl;
};
} // namespace QEACP
