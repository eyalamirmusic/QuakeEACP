#pragma once

#include "View.h"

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

// What Apps::run builds and keeps alive: the window and what it shows. The
// window is the primary one, so closing it quits the app. The view is built
// first and the window around it, so the window is destroyed first.
struct App
{
    View view;
    Graphics::Window window {view, windowOptions()};
};
} // namespace QEACP
