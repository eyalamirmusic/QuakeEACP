#pragma once

#include <eacp/GPU/GPU.h>

#include <string>
#include <vector>

namespace QEACP
{
using namespace eacp;

// The game's window contents, and the engine's host.
//
// update() is the main loop: the engine is started on the first refresh -
// the first moment there is certainly a window, sized, for the renderer to
// read - and stepped one Com_Frame per refresh after that, the way Emscripten
// steps it from requestAnimationFrame. The display link paces it; the engine
// does not sleep on top of that (com_maxfps 0, non-blocking NET_Sleep).
//
// render() only clears: the null renderer (tr_null.c) draws nothing. When the
// eacp backend of renderergl2 arrives, Com_Frame moves into render(), around
// which eacp keeps open the Frame the backend draws into - dhewm3 had to make
// the same move (its sys/eacp/View.cpp).
//
// The view's key and mouse callbacks go to Input.h.
struct View final : GPU::GPUView
{
    View();
    ~View() override;

    void update(Threads::FrameTime) override;
    void render(GPU::Frame& frame) override;

    void keyDown(const Graphics::KeyEvent& event) override;
    void keyUp(const Graphics::KeyEvent& event) override;

    void mouseDown(const Graphics::MouseEvent& event) override;
    void mouseUp(const Graphics::MouseEvent& event) override;
    void mouseMoved(const Graphics::MouseEvent& event) override;
    void mouseDragged(const Graphics::MouseEvent& event) override;
    void mouseWheel(const Graphics::MouseEvent& event) override;

private:
    void startEngine();

    bool engineStarted = false;
    bool quitting = false;

    // main()'s arguments, kept alive for the engine, which holds on to argv.
    std::vector<std::string> arguments;
    std::vector<char*> argv;
};
} // namespace QEACP
