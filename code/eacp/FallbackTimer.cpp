// ioquake3-eacp: the engine's step while the display link is stopped (FallbackTimer.h).

#include "FallbackTimer.h"
#include "eacp_bridge.h"

#include <eacp/Core/Threads/Timer.h>

#include <chrono>
#include <optional>

namespace QEACP
{
namespace
{
using Clock = std::chrono::steady_clock;

// How long update may go uncalled before the timer takes over: a few display
// refreshes even at 30 Hz, so a frame that is merely late never doubles up.
constexpr auto stallThreshold = std::chrono::milliseconds(100);

// The timer's rate, which is the engine's while the display link is stopped.
constexpr int fallbackHz = 60;

Clock::time_point lastDisplayUpdate {};
bool displayHasTicked = false;
bool insideFallback = false;
bool fallbackActive = false;
} // namespace

struct FallbackTimer::Native
{
    explicit Native(eacp::GPU::GPUView& viewToUse)
        : view(viewToUse)
    {
#if !defined(_WIN32)
        timer.emplace([this] { tick(); }, fallbackHz);
#endif
    }

    void tick()
    {
        // Never before the display link's first tick: the engine starts on
        // that one, when the window is certainly there and sized.
        if (!displayHasTicked || Clock::now() - lastDisplayUpdate < stallThreshold)
            return;

        if (!fallbackActive && !QEACP_QuitRequested())
            QEACP_Print("The display link stopped: the engine runs on a timer\n");

        fallbackActive = true;
        insideFallback = true;
        view.update({});
        insideFallback = false;
    }

    eacp::GPU::GPUView& view;
    std::optional<eacp::Threads::Timer> timer;
};

FallbackTimer::FallbackTimer(eacp::GPU::GPUView& view)
    : impl(std::make_unique<Native>(view))
{
}

FallbackTimer::~FallbackTimer() = default;

void FallbackTimer::updateCalled()
{
    if (insideFallback)
        return;

    lastDisplayUpdate = Clock::now();
    displayHasTicked = true;

    if (fallbackActive && !QEACP_QuitRequested())
        QEACP_Print("The display link resumed\n");

    fallbackActive = false;
}
} // namespace QEACP
