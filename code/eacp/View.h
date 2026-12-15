#pragma once

#include <eacp/GPU/GPU.h>

#include <string>
#include <vector>

namespace QEACP
{
using namespace eacp;

// The game's window contents, and the engine's host.
//
// render() is the main loop: the engine is started on the first refresh -
// the first moment there is certainly a window, sized, for the renderer to
// read - and stepped one Com_Frame per refresh after that, the way Emscripten
// steps it from requestAnimationFrame. The display link paces it; the engine
// does not sleep on top of that (com_maxfps 0, non-blocking NET_Sleep).
//
// It runs in render() rather than update() because renderergl2's eacp backend
// draws into the GPU::Frame eacp keeps open only there (RendererEacp.h) -
// the move dhewm3 made too (its sys/eacp/View.cpp). update() polls input
// ahead of it and follows the engine out when it has quit. With the null
// renderer (QEACP_RENDERER=NULL) render() runs the engine the same way and
// the frame is only cleared.
//
// The view's key and mouse callbacks go to Input.h.
struct View final : GPU::GPUView
{
    View();
    ~View() override;

    void update(Threads::FrameTime) override;
    void render(GPU::Frame& frame) override;

    // One engine frame with no GPU::Frame open, for FallbackTimer.h while the
    // display link has stopped rendering (G10): input, Com_Frame (whose
    // draws the backend drops) and the quit check. Never starts the engine.
    void stepWithoutFrame();

    void keyDown(const Graphics::KeyEvent& event) override;
    void keyUp(const Graphics::KeyEvent& event) override;

    void mouseDown(const Graphics::MouseEvent& event) override;
    void mouseUp(const Graphics::MouseEvent& event) override;
    void mouseMoved(const Graphics::MouseEvent& event) override;
    void mouseDragged(const Graphics::MouseEvent& event) override;
    void mouseWheel(const Graphics::MouseEvent& event) override;

private:
    void startEngine();
    void quitIfEngineHas();
    void touchAsMouse(const Graphics::MouseEvent& event);

    bool engineStarted = false;
    bool quitting = false;

    // main()'s arguments, kept alive for the engine, which holds on to argv.
    std::vector<std::string> arguments;
    std::vector<char*> argv;
};
} // namespace QEACP
