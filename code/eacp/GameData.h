#pragma once

// ioquake3-eacp: what happens before the engine starts when there is no
// Quake III Arena data to start it on.
//
// ioq3 itself stops with "Quake 3 data files are missing" (FS_CheckPak0) when
// baseq3/pak0.pk3 is nowhere on its search path. The eacp app looks first, in
// the same places FS_Startup will (QEACP_GetDataPaths), and when the retail
// pak is missing:
//
//   - with the Q3A demo already installed (<fs_homedatapath>/demoq3/pak0.pk3)
//     it starts in demo mode straight away;
//   - with a folder chosen earlier through "Load Game Data" (persisted in
//     <fs_homedatapath>/eacp-basepath.txt) it starts with that fs_basepath;
//   - otherwise it shows a dialog: "Download Demo" (the Q3A demo pak from
//     archive.org, with a progress bar, checked by size and SHA-256 - the
//     source and hashes of regression/fetch_demo_data.sh), "Load Game Data"
//     (a native picker for the user's own install), "Show EULA" (id's demo
//     licence, opened in the browser) and "Cancel" (on to ioq3's own
//     missing-data error).
//
// Demo mode is `+set com_basegame demoq3 +set sv_pure 0`, with the build's
// own QVMs copied into <fs_homedatapath>/demoq3/vm/: the ones inside the demo
// pak are 1.11-era and do not load (regression/README.md).
//
// The setup stands aside - the engine starts exactly as before - when
// `+set qeacp_dataSetup 0` is on the command line or QEACP_DATA_SETUP=0 is in
// the environment, and whenever the command line sets com_basegame,
// com_standalone or com_homepath (the regression gate sets com_basegame).
// `+set qeacp_dataSetup demo` (or QEACP_DATA_SETUP=demo) downloads the demo
// without asking, from `+set qeacp_demoUrl <url>` when that is given (the
// same pak, held to the same size and SHA-256). Linux has no native alert in
// eacp: there the dialog is answered "Cancel" at once, so only the explicit
// demo flag downloads.
//
// The Web asks nothing here: the page (code/eacp/web/) has chosen before the
// engine is loaded, and passes `+set qeacp_dataSetup demo` (the demo, kept in
// the browser's storage once downloaded) or `full` (the player's own paks,
// which code/eacp/web/Storage.js puts in /qeacp/full/baseq3 before main()).
// What the setup does is reported to the page (Web.h), which draws it.

#include <eacp/Core/Threads/Timer.h>
#include <eacp/Graphics/Graphics/GraphicsContext.h>
#include <eacp/Graphics/View/View.h>
#include <eacp/Graphics/Window/Window.h>

#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// eacp has fonts (Graphics::Font) on macOS and Windows only: on Linux the
// setup view draws the progress bar without its text.
#if defined(__APPLE__) || defined(_WIN32)
#define QEACP_SETUP_TEXT 1
#else
#define QEACP_SETUP_TEXT 0
#endif

namespace QEACP::GameData
{
// Looks for game data, for the command line eacp was given. True when the
// engine can start now (data found, demo mode, the setup turned off); false
// when the setup has to ask first (Setup::begin).
bool prepare();

// Whether the engine may start: prepare() said so, or the setup has finished.
bool isReady();

// main()'s arguments, with what the setup adds right after argv[0] (demo
// mode, a chosen fs_basepath), for QEACP_Init.
std::vector<std::string> engineArguments();

// The window's contents while the setup runs: what is going on, and the
// download's progress bar.
struct SetupView final : eacp::Graphics::View
{
    void paint(eacp::Graphics::Context& g) override;

    std::string heading;
    std::string detail;

    // 0..1, or negative for no bar
    float progress = -1.f;
    std::string progressText;

private:
#if QEACP_SETUP_TEXT
    eacp::Graphics::Font headingFont {eacp::Graphics::FontOptions().withSize(22.f)};
    eacp::Graphics::Font textFont {eacp::Graphics::FontOptions().withSize(14.f)};
#endif
};

// The dialog, the picker and the download. begin() returns at once; onReady
// is called on the main thread once the engine may start (isReady()).
class Setup
{
public:
    explicit Setup(eacp::Graphics::Window& windowToUse);
    ~Setup();

    void begin(std::function<void()> onReadyToUse);

    SetupView& view() { return setupView; }

private:
    void firstStep();
    void showMainDialog();
    void showLoadDialog();
    void useChosenData(const std::string& path);
    void showError(const std::string& title, const std::string& message, bool offerRetry);

    void startDownload();
    void downloadPak(int attempt);
    void downloadInstaller(size_t mirror);
    void downloadFailed(const std::string& why);
    void onPakDownloaded(int attempt, const std::string& error);
    void startTransferClock();
    void onInstallerDownloaded(size_t mirror, const std::string& error);
    void tick();
    void stopTicking();

    void showStatus(const std::string& heading, const std::string& detail);
    void finish();

    eacp::Graphics::Window& window;
    SetupView setupView;
    std::function<void()> onReady;
    std::unique_ptr<eacp::Threads::Timer> timer;

    // what the progress bar is measuring
    long long expectedBytes = 0;

    // When the current transfer last received a byte (or started): a server
    // that goes quiet is shown as such, rather than as a bar that stands still
    long long lastBytesSeen = -1;
    std::chrono::steady_clock::time_point lastBytesAt {};
    std::vector<std::string> failures;
    bool started = false;
    bool downloading = false;
    bool finished = false;

    // Cleared on destruction: an alert still up when the app quits is
    // answered after the App (and this) may be gone, so every callback that
    // can outlive it checks this first.
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
};
} // namespace QEACP::GameData
