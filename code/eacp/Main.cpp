// ioquake3-eacp entry point.
//
// Phase 0: opens an eacp window, clears it every frame and returns when the
// window is closed. The engine is not linked yet; when it is, it is reached
// only through eacp_bridge.h (no engine header is included into C++).

#include "App.h"
#include "eacp_bridge.h"

int main(int argc, char** argv)
{
    eacp::Apps::setCommandLineArgs(argc, argv);
    return eacp::Apps::run<QEACP::App>();
}
