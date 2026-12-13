#pragma once

// The eacp backend of renderergl2 as the app's view sees it (Phase 5a).
//
// The renderer draws only while a GPU::Frame is open: View::render opens the
// window's frame, hands it here, runs the engine's frame (Com_Frame, which
// is where every renderer call comes from) and closes it again. Outside that
// window the backend records nothing - draws are dropped, uploads still land.
//
// endFrame() puts what the engine drew - the frame target, at the engine's
// resolution - onto the drawable, scaled to fit and through the gamma ramp.
// The engine may end several of its own frames inside one view frame (a load
// screen); only the last one reaches the screen, which is what a display
// showing one image per refresh would have shown anyway.

namespace eacp::GPU
{
class Frame;
}

namespace QEACP::Renderer
{
void beginFrame(eacp::GPU::Frame& frame, int drawableSampleCount);
void endFrame();
} // namespace QEACP::Renderer
