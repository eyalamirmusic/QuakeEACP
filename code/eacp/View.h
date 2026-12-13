#pragma once

#include <eacp/GPU/GPU.h>

namespace QEACP
{
using namespace eacp;

// The game's window contents. Phase 0: clears to a constant colour, which is
// enough to prove the window, the device and the swap chain come up. The engine
// is stepped from update() and drawn from render() once it is linked (Phase 3).
struct View final : GPU::GPUView
{
    void render(GPU::Frame& frame) override
    {
        auto pass = frame.beginPass({Graphics::Color {0.10f, 0.12f, 0.16f}});
        (void) pass;
    }
};
} // namespace QEACP
