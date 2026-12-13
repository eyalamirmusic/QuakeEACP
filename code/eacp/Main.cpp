// ioquake3-eacp entry point.
//
// eacp owns main() and the loop: Apps::run builds the App (App.h) - the
// window, GameInput and the view - and the view starts the engine on its first
// refresh and steps it once per refresh after that (View.cpp). What ioq3's
// main() did before its loop is Sys_HostStartup in code/sys/sys_main.c,
// reached through QEACP_Init (eacp_bridge.h). No engine header is included
// into C++ apart from the key enum (see eacp_bridge.h).

#include "App.h"

int main(int argc, char** argv)
{
    eacp::Apps::setCommandLineArgs(argc, argv);
    return eacp::Apps::run<QEACP::App>();
}
