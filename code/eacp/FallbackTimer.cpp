// ioquake3-eacp: the engine's step while the display link is stopped (FallbackTimer.h).

#include "FallbackTimer.h"
#include "View.h"
#include "eacp_bridge.h"

#include <eacp/Core/Threads/Timer.h>

#include <chrono>
#include <optional>

namespace QEACP
{
namespace
{
using Clock = std::chrono::steady_clock;

// How long render may go uncalled before the timer takes over: a few display
// refreshes even at 30 Hz, so a frame that is merely late never doubles up.
constexpr auto stallThreshold = std::chrono::milliseconds(100);

// The timer's rate, which is the engine's while the display link is stopped.
constexpr int fallbackHz = 60;

Clock::time_point lastRender {};
bool displayHasRendered = false;
bool fallbackActive = false;
} // namespace

struct FallbackTimer::Native
{
    explicit Native(View& viewToUse)
        : view(viewToUse)
    {
#if !defined(_WIN32)
        timer.emplace([this] { tick(); }, fallbackHz);
#endif
    }

    void tick()
    {
        // Never before the display link's first render: the engine starts on
        // that one, when the window is certainly there and sized.
        if (!displayHasRendered || Clock::now() - lastRender < stallThreshold)
            return;

        if (!fallbackActive && !QEACP_QuitRequested())
            QEACP_Print("The display link stopped: the engine runs on a timer\n");

        fallbackActive = true;
        view.stepWithoutFrame();
    }

    View& view;
    std::optional<eacp::Threads::Timer> timer;
};

FallbackTimer::FallbackTimer(View& view)
    : impl(std::make_unique<Native>(view))
{
}

FallbackTimer::~FallbackTimer() = default;

void FallbackTimer::renderCalled()
{
    lastRender = Clock::now();
    displayHasRendered = true;

    if (fallbackActive && !QEACP_QuitRequested())
        QEACP_Print("The display link resumed\n");

    fallbackActive = false;
}
} // namespace QEACP
