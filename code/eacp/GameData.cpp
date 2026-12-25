// ioquake3-eacp: the game data setup before the engine starts (GameData.h).

#include "GameData.h"
#include "eacp_bridge.h"

#include <eacp/Core/App/Alert.h>
#include <eacp/Core/App/App.h>
#include <eacp/Core/App/AppEnvironment.h>
#include <eacp/Core/App/AppShell.h>
#include <eacp/Core/App/FilePicker.h>
#include <eacp/Core/Utils/Sha256.h>
#include <eacp/Network/HTTP/HttpAsync.h>

#ifdef __EMSCRIPTEN__
#include "Web.h"
#endif

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <system_error>

namespace QEACP::GameData
{
namespace fs = std::filesystem;
using namespace eacp;

namespace
{
// regression/fetch_demo_data.sh's source and hashes: id's Q3A demo pak, alone
// from archive.org, else out of id's Linux demo installer.
constexpr long long demoPakSize = 46853694;
constexpr auto demoPakSha256 =
    "e77abad2466f45a0a7ea018445528f9b95a0fe7789fa1abc1a7718bbf0754b08";
constexpr auto demoPakUrl =
    "https://archive.org/download/Q3A-Demo/Quake%203%20Arena%20Demo.zip/"
    "Quake%203%20Arena%20Demo%2Fdemoq3%2Fpak0.pk3";

constexpr long long installerSize = 49289300;
constexpr auto installerSha256 =
    "64dee3f69b6e792d1da4fe0ac98fedc7eb1e37ea1027fb609a9fadd06150a4ec";
constexpr long installerHeaderSize = 5468;

// Where the installer is. A page can fetch only from a server that answers
// with CORS headers: archive.org's /download/ does; the Wayback Machine and
// GWDG's id Software mirror do not, so a browser would only ever fail on them
// (they are skipped there, and said so in the failure list).
struct InstallerMirror
{
    const char* url;
    bool allowsBrowsers;
};

const InstallerMirror installerUrls[] = {
    {"https://archive.org/download/ftp.idsoftware.com/ftp.idsoftware.com.tar/"
     "ftp.idsoftware.com%2Fidstuff%2Fquake3%2Flinux%2Flinuxq3ademo-1.11-6.x86.gz.sh",
     true},
    {"https://ftp.gwdg.de/pub/misc/ftp.idsoftware.com/idstuff/quake3/linux/"
     "linuxq3ademo-1.11-6.x86.gz.sh",
     false},
    {"https://web.archive.org/web/20151206215210id_/"
     "ftp://ftp.idsoftware.com/idstuff/quake3/linux/linuxq3ademo-1.11-6.x86.gz.sh",
     false},
};

// archive.org serves both the pak and the installer through view_archive.php,
// which unpacks them from their archives as it sends them: at times it sends
// a few hundred kB a second, at times it stops for a while. A transfer that
// receives nothing for stallTimeout is given up and started again (the
// server ignores Range, so from the start), up to pakAttempts times for the
// pak before the installer is tried.
constexpr int pakAttempts = 3;
constexpr long long connectTimeoutMs = 30000;
constexpr long long stallTimeoutMs = 25000;

// The progress line says the server has gone quiet once it has been for this
// long, so a bar that stands still is never mistaken for a page that froze.
constexpr long long quietAfterMs = 4000;

// The licence as the demo shipped it (Extras/Help in the same archive.org
// copy): shown, never bundled.
constexpr auto eulaUrl =
    "https://archive.org/download/Q3A-Demo/Quake%203%20Arena%20Demo.zip/"
    "Quake%203%20Arena%20Demo%2FExtras%2FHelp%2FQ3A%20Eula.htm";

constexpr auto baseGame = "baseq3";
constexpr auto demoGame = "demoq3";
constexpr auto basePathFile = "eacp-basepath.txt";

struct State
{
    std::vector<std::string> arguments;
    std::vector<std::string> extraArguments;
    bool ready = false;
    bool demoRequested = false;

    // The Web: why the game data the page chose cannot be used, for the page
    std::string webError;

    fs::path homeData;
    fs::path installPath;
    fs::path appPath;
    std::vector<fs::path> searchRoots;
};

State state;

// The demo download's progress block: eacp's asyncDownload fills it in, and
// its cancel flag stops the transfer (~Setup sets it). Static, never freed: a
// cancelled transfer may still be winding down, and writing to it, while the
// app is on its way out.
HTTP::DownloadProgress downloadProgress;

void log(const std::string& text)
{
    std::fprintf(stderr, "eacp game data: %s\n", text.c_str());
}

// An environment variable's value, if it is set. MSVC deprecates std::getenv
// (C4996), so Windows uses _dupenv_s.
std::optional<std::string> environment(const char* name)
{
#ifdef _WIN32
    char* value = nullptr;
    size_t length = 0;

    if (_dupenv_s(&value, &length, name) != 0 || value == nullptr)
        return std::nullopt;

    std::string result = value;
    std::free(value);
    return result;
#else
    if (const char* value = std::getenv(name))
        return std::string(value);

    return std::nullopt;
#endif
}

std::string lower(std::string text)
{
    std::transform(text.begin(),
                   text.end(),
                   text.begin(),
                   [](unsigned char c) { return (char) std::tolower(c); });
    return text;
}

// The value of `+set <name> <value>` (or set/seta/+seta) on the command line,
// the last one winning, as Com_StartupVariable has it.
const std::string* commandLineValue(const std::string& name)
{
    const std::string* found = nullptr;
    const auto& args = state.arguments;

    for (size_t i = 1; i + 2 < args.size(); ++i)
    {
        const auto word = lower(args[i]);

        if (word != "+set" && word != "+seta" && word != "set" && word != "seta")
            continue;

        if (lower(args[i + 1]) == lower(name))
            found = &args[i + 2];
    }

    return found;
}

std::string setupMode()
{
    if (auto* value = commandLineValue("qeacp_dataSetup"))
        return lower(*value);

    if (auto env = environment("QEACP_DATA_SETUP"))
        return lower(*env);

    return "ask";
}

bool isOff(const std::string& mode)
{
    return mode == "0" || mode == "off" || mode == "no" || mode == "false";
}

bool isRegularFile(const fs::path& path)
{
    std::error_code error;
    return fs::is_regular_file(path, error);
}

long long fileSize(const fs::path& path)
{
    std::error_code error;
    const auto size = fs::file_size(path, error);
    return error ? -1 : (long long) size;
}

// The file in `directory` whose name is `name` whatever its case, as ioq3's
// pak listing finds it.
fs::path findFileNoCase(const fs::path& directory, const std::string& name)
{
    std::error_code error;

    if (!fs::is_directory(directory, error))
        return {};

    for (auto it = fs::directory_iterator(directory, error);
         !error && it != fs::directory_iterator();
         it.increment(error))
    {
        if (lower(it->path().filename().string()) == name && isRegularFile(it->path()))
            return it->path();
    }

    return {};
}

bool hasRetailPak(const fs::path& root)
{
    return !root.empty() && !findFileNoCase(root / baseGame, "pak0.pk3").empty();
}

fs::path demoPakPath()
{
    return state.homeData / demoGame / "pak0.pk3";
}

bool isDemoPak(const fs::path& path)
{
    return fileSize(path) == demoPakSize
           && computeFileSha256Hex(FilePath(path.string())) == demoPakSha256;
}

bool hasDemoPak()
{
    // A size check on every launch; the hash was checked when it was installed
    return fileSize(demoPakPath()) == demoPakSize;
}

std::string readTextFile(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    std::string text {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};

    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' '))
        text.pop_back();

    return text;
}

bool writeTextFile(const fs::path& path, const std::string& text)
{
    std::error_code error;
    fs::create_directories(path.parent_path(), error);

    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << text << '\n';
    return (bool) out;
}

bool sameContents(const fs::path& a, const fs::path& b)
{
    if (fileSize(a) != fileSize(b))
        return false;

    std::ifstream first(a, std::ios::binary), second(b, std::ios::binary);
    return std::equal(std::istreambuf_iterator<char>(first),
                      std::istreambuf_iterator<char>(),
                      std::istreambuf_iterator<char>(second));
}

// Where this build's own QVMs are: inside the app bundle on macOS
// (Contents/Resources/baseq3/vm, cmake/eacp_client_qvms.cmake), else next to
// the executable as the build and install trees have them.
fs::path findBuildQvms()
{
    std::vector<fs::path> candidates;

    if (!state.appPath.empty())
        candidates.push_back(state.appPath.parent_path() / "Resources" / baseGame / "vm");

    if (!state.installPath.empty())
        candidates.push_back(state.installPath / baseGame / "vm");

    for (auto& candidate: candidates)
        if (!findFileNoCase(candidate, "ui.qvm").empty())
            return candidate;

    return {};
}

// The demo pak's own QVMs do not load (version 3 UI against the 6 the engine
// wants); the build's go into the home path's demoq3/vm, which is searched
// before the pak. Refreshed whenever the build's differ.
bool installQvms()
{
    const auto source = findBuildQvms();

    if (source.empty())
    {
        log("this build's QVMs were not found; the demo pak's own will not load");
        return false;
    }

    const auto target = state.homeData / demoGame / "vm";
    std::error_code error;
    fs::create_directories(target, error);

    auto ok = true;

    for (auto it = fs::directory_iterator(source, error);
         !error && it != fs::directory_iterator();
         it.increment(error))
    {
        if (lower(it->path().extension().string()) != ".qvm")
            continue;

        const auto destination = target / it->path().filename();

        if (sameContents(it->path(), destination))
            continue;

        std::error_code copyError;
        fs::copy_file(it->path(), destination, fs::copy_options::overwrite_existing, copyError);

        if (copyError)
        {
            log("could not copy " + it->path().string() + ": " + copyError.message());
            ok = false;
        }
    }

    return ok;
}

void useDemoMode()
{
    installQvms();

    state.extraArguments = {
        "+set", "com_basegame", demoGame, "+set", "sv_pure", "0"};
    log("starting on the Quake III Arena demo in " + (state.homeData / demoGame).string());
}

void useBasePath(const fs::path& basePath)
{
    state.extraArguments = {"+set", "fs_basepath", basePath.string()};
    log("starting with fs_basepath " + basePath.string());
}

std::string searchedList()
{
    std::string text;

    for (auto& root: state.searchRoots)
        text += "\n  " + (root / baseGame).string();

    return text;
}

std::string megabytes(long long bytes)
{
    char text[32];
    std::snprintf(text, sizeof(text), "%.1f MB", (double) bytes / (1024.0 * 1024.0));
    return text;
}

bool responseOk(const HTTP::Response& response)
{
    return response.error.empty()
           && (response.statusCode == 200 || response.statusCode == 206);
}

std::string responseError(const HTTP::Response& response)
{
    if (!response.error.empty())
        return response.error;

    return "HTTP status " + std::to_string(response.statusCode);
}

void removeFile(const fs::path& path)
{
    std::error_code error;
    fs::remove(path, error);
}

bool moveInto(const fs::path& from, const fs::path& to)
{
    std::error_code error;
    fs::rename(from, to, error);

    if (!error)
        return true;

    // across volumes, or onto a file Windows will not replace
    fs::copy_file(from, to, fs::copy_options::overwrite_existing, error);
    removeFile(from);
    return !error;
}
} // namespace

bool prepare()
{
#ifdef __EMSCRIPTEN__
    // ~/.config and ~/.local/state kept across visits, before anything
    // reads a home directory (Web.h)
    Web::prepareStorage();
#endif

    const auto& args = Apps::commandLineArgs();
    state.arguments.assign(args.begin(), args.end());

    if (state.arguments.empty())
        state.arguments.emplace_back("ioquake3-eacp");

    const auto mode = setupMode();

    if (isOff(mode))
    {
        log("setup off (qeacp_dataSetup / QEACP_DATA_SETUP)");
        return state.ready = true;
    }

    // Someone who picks the game or the home directory knows where the data is
    if (commandLineValue("com_basegame") || commandLineValue("com_standalone")
        || commandLineValue("com_homepath"))
        return state.ready = true;

    qeacpDataPaths_t paths;
    QEACP_GetDataPaths(state.arguments.front().c_str(), &paths);

    state.installPath = paths.installPath;
    state.appPath = paths.appPath;
    state.homeData = paths.homeDataPath;

    if (auto* value = commandLineValue("fs_homedatapath"))
        state.homeData = *value;

    if (auto* value = commandLineValue("fs_homepath"))
        state.homeData = *value;

    const auto* basePathArgument = commandLineValue("fs_basepath");
    const fs::path basePath = basePathArgument ? fs::path(*basePathArgument) : state.installPath;

    // FS_Startup's roots, as FS_InitPathVars lists them
    const fs::path roots[] = {state.homeData,
                              basePath,
                              fs::path(paths.appPath),
                              fs::path(paths.steamPath),
                              fs::path(paths.gogPath),
                              fs::path(paths.microsoftStorePath)};

    for (auto& root: roots)
        if (!root.empty())
            state.searchRoots.push_back(root);

#ifdef __EMSCRIPTEN__
    // The page chose before the engine was loaded (code/eacp/web/
    // GameData.js): the player's own game, which Storage.js put into
    // Web::fullGameBasePath before main(), or the demo, downloaded into the
    // home path (kept in the browser's storage) when it is not there yet.
    if (mode == "full")
    {
        if (hasRetailPak(Web::fullGameBasePath))
        {
            useBasePath(Web::fullGameBasePath);
            Web::reportGameData("ready", -1.0, "Starting Quake III Arena", "");
            return state.ready = true;
        }

        state.webError = "Your Quake III Arena files did not arrive: there is no "
                         "baseq3/pak0.pk3 among them.";
        log(state.webError);
        return false;
    }

    if (hasDemoPak())
    {
        useDemoMode();
        Web::reportGameData("ready", -1.0, "Starting the Quake III Arena demo", "");
        return state.ready = true;
    }

    state.demoRequested = true;
    return false;
#endif

    for (auto& root: state.searchRoots)
        if (hasRetailPak(root))
            return state.ready = true;

    if (state.homeData.empty())
    {
        log("no home directory to look in or install to");
        return state.ready = true;
    }

    // A folder chosen through "Load Game Data" on an earlier run
    const auto saved = readTextFile(state.homeData / basePathFile);

    if (!basePathArgument && !saved.empty() && hasRetailPak(saved))
    {
        useBasePath(saved);
        return state.ready = true;
    }

    if (hasDemoPak())
    {
        useDemoMode();
        return state.ready = true;
    }

    state.demoRequested = mode == "demo";
    log("no Quake III Arena data found in:" + searchedList());
    return false;
}

bool isReady()
{
    return state.ready;
}

std::vector<std::string> engineArguments()
{
    auto arguments = state.arguments;

    // after argv[0], so that the command line's own +set's still win
    arguments.insert(arguments.begin() + 1,
                     state.extraArguments.begin(),
                     state.extraArguments.end());
    return arguments;
}

void SetupView::paint(Graphics::Context& g)
{
    const auto bounds = getLocalBounds();

    g.setColor(Graphics::Color::fromRGB(0x15171a));
    g.fillRect({0.f, 0.f, bounds.w, bounds.h});

    const auto left = 40.f;
    const auto width = std::max(bounds.w - 2.f * left, 100.f);
    auto y = std::max(bounds.h * 0.5f - 60.f, 40.f);

#if QEACP_SETUP_TEXT
    g.setColor(Graphics::Color::white());
    g.drawText(heading, {left, y}, headingFont);
    y += 34.f;

    g.setColor(Graphics::Color::gray(0.75f));
    g.drawText(detail, {left, y}, textFont);
#endif
    y += 30.f;

    if (progress < 0.f)
        return;

    const auto barHeight = 18.f;

    g.setColor(Graphics::Color::gray(0.25f));
    g.fillRoundedRect({left, y, width, barHeight}, 4.f);

    g.setColor(Graphics::Color::fromRGB(0xc8641e));
    g.fillRoundedRect({left, y, width * std::clamp(progress, 0.f, 1.f), barHeight}, 4.f);

#if QEACP_SETUP_TEXT
    y += barHeight + 26.f;

    g.setColor(Graphics::Color::gray(0.75f));
    g.drawText(progressText, {left, y}, textFont);
#endif
}

Setup::Setup(Graphics::Window& windowToUse)
    : window(windowToUse)
{
}

Setup::~Setup()
{
    *alive = false;
    timer.reset();
    downloadProgress.cancel = true;
    HTTP::cancelAllAsyncRequests();
}

void Setup::begin(std::function<void()> onReadyToUse)
{
    onReady = std::move(onReadyToUse);

    // The first step waits for the timer's first tick: App is built before
    // the event loop is surely running, and an alert raised with no loop is
    // answered at once, unshown. The same timer drives the progress bar.
    timer = std::make_unique<Threads::Timer>([this] { tick(); }, 10);
}

void Setup::firstStep()
{
#ifdef __EMSCRIPTEN__
    // The page asked before the engine was loaded: no dialog here
    if (!state.webError.empty())
    {
        Web::reportGameData("error", -1.0, "Your game data cannot be used", state.webError);
        return;
    }
#endif

    if (state.demoRequested)
        startDownload();
    else
        showMainDialog();
}

void Setup::showStatus(const std::string& heading, const std::string& detail)
{
#ifdef __EMSCRIPTEN__
    Web::reportGameData("status", -1.0, heading, detail);
#endif

    setupView.heading = heading;
    setupView.detail = detail;
    setupView.progress = -1.f;
    setupView.progressText.clear();
    setupView.repaint();
}

void Setup::showMainDialog()
{
    showStatus("Quake III Arena data not found",
               "Choose how to get the game data in the dialog.");

    auto options = Apps::AlertOptions {};
    options.title = "Quake III Arena data not found";
    options.message =
        "ioquake3 needs the Quake III Arena game data (baseq3/pak0.pk3), and "
        "found none in:"
        + searchedList()
        + "\n\nDownload Demo: fetch id Software's free Quake III Arena demo ("
        + megabytes(demoPakSize)
        + ", from archive.org) into\n  "
        + (state.homeData / demoGame).string()
        + "\nThe demo is licensed under id Software's Limited Use Software "
          "License Agreement (Show EULA) for personal, non-commercial use; "
          "downloading it means you accept it."
          "\n\nLoad Game Data: choose your own Quake III Arena installation "
          "(the folder holding baseq3, or its pak0.pk3).";
    options.icon = Apps::AlertIcon::warning;
    options.buttons = {"Download Demo", "Load Game Data", "Show EULA", "Cancel"};
    options.defaultButton = 0;
    options.cancelButton = 3;

    Apps::showAlert(options,
                    [this, alive = alive](int button)
                    {
                        if (!*alive)
                            return;

                        switch (button)
                        {
                            case 0:
                                startDownload();
                                break;
                            case 1:
                                showLoadDialog();
                                break;
                            case 2:
                                Apps::openExternalURL(eulaUrl);
                                showMainDialog();
                                break;
                            default:
                                // ioq3's own missing-data error, as before
                                log("cancelled; starting without game data");
                                finish();
                                break;
                        }
                    });
}

void Setup::showLoadDialog()
{
    auto options = Apps::AlertOptions {};
    options.title = "Load Game Data";
    options.message =
        "Choose the folder of your Quake III Arena installation (the one "
        "holding the baseq3 folder), or the pak0.pk3 file inside its baseq3 "
        "folder.";
    options.buttons = {"Choose Folder...", "Choose pak0.pk3...", "Back"};
    options.defaultButton = 0;
    options.cancelButton = 2;

    Apps::showAlert(options,
                    [this, alive = alive](int button)
                    {
                        if (!*alive)
                            return;

                        auto onChosen = [this, alive](const std::optional<std::string>& path)
                        {
                            if (!*alive)
                                return;

                            if (path)
                                useChosenData(*path);
                            else
                                showMainDialog();
                        };

                        if (button == 0)
                        {
                            auto picker = Apps::FilePickerOptions {};
                            picker.title = "Choose your Quake III Arena folder";
                            Apps::chooseDirectoryAsync(picker, onChosen);
                        }
                        else if (button == 1)
                        {
                            auto picker = Apps::FilePickerOptions {};
                            picker.title = "Choose baseq3/pak0.pk3";
                            picker.allowedExtensions = {"pk3"};
                            Apps::chooseFileAsync(picker, onChosen);
                        }
                        else
                        {
                            showMainDialog();
                        }
                    });
}

void Setup::useChosenData(const std::string& chosen)
{
    auto directory = fs::path(chosen);

    if (isRegularFile(directory))
    {
        if (lower(directory.filename().string()) != "pak0.pk3")
        {
            showError("Not a Quake III Arena pak",
                      "Choose the pak0.pk3 file from the baseq3 folder of your "
                      "Quake III Arena installation.",
                      false);
            return;
        }

        // The demo's pak, picked by hand: installed as the demo
        if (isDemoPak(directory))
        {
            std::error_code error;
            fs::create_directories(demoPakPath().parent_path(), error);
            fs::copy_file(directory, demoPakPath(), fs::copy_options::overwrite_existing, error);

            if (error)
            {
                showError("Could not install the demo",
                          "Copying " + directory.string() + " failed: " + error.message(),
                          false);
                return;
            }

            useDemoMode();
            finish();
            return;
        }

        directory = directory.parent_path();
    }

    fs::path basePath;

    if (hasRetailPak(directory))
        basePath = directory;
    else if (directory.filename() == baseGame && hasRetailPak(directory.parent_path()))
        basePath = directory.parent_path();

    if (!basePath.empty())
    {
        if (!writeTextFile(state.homeData / basePathFile, basePath.string()))
            log("could not save the chosen folder; it is used for this run only");

        useBasePath(basePath);
        finish();
        return;
    }

    // A pak0.pk3 outside any baseq3 folder: copied, with its point-release
    // siblings, into the home path's baseq3, which is always searched
    if (!findFileNoCase(directory, "pak0.pk3").empty())
    {
        showStatus("Copying game data", "Copying the paks into " + (state.homeData / baseGame).string());

        const auto target = state.homeData / baseGame;
        std::error_code error;
        fs::create_directories(target, error);

        for (int i = 0; i <= 8 && !error; ++i)
        {
            const auto name = "pak" + std::to_string(i) + ".pk3";
            const auto source = findFileNoCase(directory, name);

            if (!source.empty())
                fs::copy_file(source, target / name, fs::copy_options::overwrite_existing, error);
        }

        if (error)
        {
            showError("Could not copy the game data", error.message(), false);
            return;
        }

        log("copied the paks into " + target.string());
        finish();
        return;
    }

    showError("No Quake III Arena data there",
              "There is no baseq3/pak0.pk3 in\n  " + directory.string(),
              false);
}

void Setup::showError(const std::string& title, const std::string& message, bool offerRetry)
{
    log(title + ": " + message);

#ifdef __EMSCRIPTEN__
    // The page shows it, with its own way back (a reload into its choice)
    (void) offerRetry;
    Web::reportGameData("error", -1.0, title, message);
    return;
#endif

    auto options = Apps::AlertOptions {};
    options.title = title;
    options.message = message;
    options.icon = Apps::AlertIcon::error;

    if (offerRetry)
    {
        options.buttons = {"Try Again", "Back"};
        options.cancelButton = 1;
    }
    else
    {
        options.buttons = {"Back"};
        options.cancelButton = 0;
    }

    Apps::showAlert(options,
                    [this, offerRetry, alive = alive](int button)
                    {
                        if (!*alive)
                            return;

                        if (offerRetry && button == 0)
                            startDownload();
                        else
                            showMainDialog();
                    });
}

void Setup::startDownload()
{
    failures.clear();

    std::error_code error;
    fs::create_directories(state.homeData / demoGame, error);

    if (error)
    {
        downloadFailed("cannot create " + (state.homeData / demoGame).string() + ": "
                       + error.message());
        return;
    }

    downloading = true;

    if (auto force = environment("QEACP_DEMO_FORCE_FALLBACK"); force && !force->empty() && force->front() != '0')
    {
        failures.push_back("archive.org pak: skipped (QEACP_DEMO_FORCE_FALLBACK)");
        downloadInstaller(0);
    }
    else
    {
        downloadPak(1);
    }
}

void Setup::startTransferClock()
{
    downloadProgress.cancel = false;
    downloadProgress.bytesReceived = 0;
    downloadProgress.totalBytes = -1;
    lastBytesSeen = -1;
    lastBytesAt = std::chrono::steady_clock::now();
}

void Setup::downloadPak(int attempt)
{
    const auto part = state.homeData / demoGame / "pak0.pk3.download";

    showStatus("Downloading the Quake III Arena demo",
               attempt == 1 ? std::string("id Software's demo pak, from archive.org")
                            : "id Software's demo pak, from archive.org (attempt "
                                  + std::to_string(attempt) + " of "
                                  + std::to_string(pakAttempts) + ")");
    expectedBytes = demoPakSize;
    startTransferClock();

    // `+set qeacp_demoUrl <url>`: the same pak from elsewhere (a test's local
    // copy, a mirror); it is held to the same size and SHA-256
    const auto* urlArgument = commandLineValue("qeacp_demoUrl");
    const std::string url = urlArgument && !urlArgument->empty() ? *urlArgument : demoPakUrl;

    log("downloading " + url + " (attempt " + std::to_string(attempt) + ")");
    auto request = HTTP::DownloadRequest(url, part.string());
    request.connectTimeout = Time::MS {connectTimeoutMs};
    request.idleTimeout = Time::MS {stallTimeoutMs};
    request.resumeDownload = true;
    request.maxResponseSize = demoPakSize + 1;
    request.progress = &downloadProgress;

    HTTP::asyncDownload(request,
                        [this, attempt, alive = alive](const HTTP::Response& response)
                        {
                            if (*alive)
                                onPakDownloaded(attempt,
                                                responseOk(response) ? ""
                                                                     : responseError(response));
                        });
}

void Setup::onPakDownloaded(int attempt, const std::string& error)
{
    const auto part = state.homeData / demoGame / "pak0.pk3.download";

    if (!error.empty())
    {
        failures.push_back("archive.org pak, attempt " + std::to_string(attempt) + ": "
                           + error);
        log(failures.back());

        if (attempt < pakAttempts)
            downloadPak(attempt + 1);
        else
            downloadInstaller(0);

        return;
    }

    showStatus("Checking the download", "SHA-256 of " + part.string());

    if (!isDemoPak(part))
    {
        failures.push_back("archive.org pak: wrong size or SHA-256 ("
                           + std::to_string(fileSize(part)) + " bytes)");
        removeFile(part);
        downloadInstaller(0);
        return;
    }

    if (!moveInto(part, demoPakPath()))
    {
        downloadFailed("cannot move the download to " + demoPakPath().string());
        return;
    }

    stopTicking();
    useDemoMode();
    finish();
}

void Setup::downloadInstaller(size_t mirror)
{
    if (mirror >= std::size(installerUrls))
    {
        std::string why;

        for (auto& failure: failures)
            why += "\n  " + failure;

        downloadFailed("archive.org, where the demo comes from, did not send it: it may be "
                       "down or very slow right now. Try again later, or play your own "
                       "Quake III Arena files.\n"
                       + why);
        return;
    }

#ifdef __EMSCRIPTEN__
    if (!installerUrls[mirror].allowsBrowsers)
    {
        failures.push_back("installer mirror " + std::to_string(mirror + 1)
                           + ": skipped (it sends no CORS headers, so a browser may not "
                             "fetch from it)");
        downloadInstaller(mirror + 1);
        return;
    }
#endif

    const auto installer = state.homeData / demoGame / "linuxq3ademo.download";

    showStatus("Downloading the Quake III Arena demo",
               "id Software's Linux demo installer (fallback), mirror "
                   + std::to_string(mirror + 1));
    expectedBytes = installerSize;
    startTransferClock();

    if (!failures.empty())
        log(failures.back());

    log(std::string("downloading ") + installerUrls[mirror].url);
    auto request = HTTP::DownloadRequest(installerUrls[mirror].url, installer.string());
    request.connectTimeout = Time::MS {connectTimeoutMs};
    request.idleTimeout = Time::MS {stallTimeoutMs};
    request.resumeDownload = true;
    request.maxResponseSize = installerSize + 1;
    request.progress = &downloadProgress;

    HTTP::asyncDownload(request,
                        [this, mirror, alive = alive](const HTTP::Response& response)
                        {
                            if (*alive)
                                onInstallerDownloaded(
                                mirror, responseOk(response) ? "" : responseError(response));
                        });
}

void Setup::onInstallerDownloaded(size_t mirror, const std::string& error)
{
    const auto installer = state.homeData / demoGame / "linuxq3ademo.download";
    const auto part = state.homeData / demoGame / "pak0.pk3.download";
    const auto label = "installer mirror " + std::to_string(mirror + 1) + ": ";

    if (!error.empty())
    {
        failures.push_back(label + error);
        downloadInstaller(mirror + 1);
        return;
    }

    showStatus("Checking the download", "SHA-256 of the installer");

    if (fileSize(installer) != installerSize
        || computeFileSha256Hex(FilePath(installer.string())) != installerSha256)
    {
        failures.push_back(label + "wrong size or SHA-256");
        removeFile(installer);
        downloadInstaller(mirror + 1);
        return;
    }

    showStatus("Unpacking the demo", "demoq3/pak0.pk3 from the installer");

    const auto extracted = QEACP_ExtractTarGzMember(
        installer.string().c_str(), installerHeaderSize, "demoq3/pak0.pk3", part.string().c_str());

    removeFile(installer);

    if (extracted != 0 || !isDemoPak(part))
    {
        removeFile(part);
        failures.push_back(label + "the pak inside does not unpack or verify");
        downloadInstaller(mirror + 1);
        return;
    }

    if (!moveInto(part, demoPakPath()))
    {
        downloadFailed("cannot move the download to " + demoPakPath().string());
        return;
    }

    stopTicking();
    useDemoMode();
    finish();
}

void Setup::downloadFailed(const std::string& why)
{
    stopTicking();
    showError("Could not download the Quake III Arena demo", why, true);
}

void Setup::tick()
{
    if (!started)
    {
        started = true;
        firstStep();
        return;
    }

    if (!downloading)
        return;

    // eacp's asyncDownload fills in the request's own progress block on every
    // backend (bytes already on disk from a resumed transfer included)
    const auto received = (long long) downloadProgress.bytesReceived.load();
    const auto reported = (long long) downloadProgress.totalBytes.load();
    const auto total = reported > 0 ? reported : expectedBytes;

    if (total <= 0)
        return;

    const auto fraction = std::clamp((float) ((double) received / (double) total), 0.f, 1.f);
    const auto percent = (int) (fraction * 100.f);

    const auto now = std::chrono::steady_clock::now();

    if (received != lastBytesSeen)
    {
        lastBytesSeen = received;
        lastBytesAt = now;
    }

    const auto quietMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(now - lastBytesAt).count();

    setupView.progress = fraction;
    setupView.progressText = megabytes(received) + " of " + megabytes(total) + " ("
                             + std::to_string(percent) + "%)";

    // The connect limit while nothing has arrived, the stall limit after
    if (quietMs >= quietAfterMs)
    {
        const auto limitMs = received > 0 ? stallTimeoutMs : connectTimeoutMs;
        const auto left = std::max<long long>(0, (limitMs - quietMs + 999) / 1000);
        setupView.progressText +=
            (received > 0 ? std::string(" - the server has sent nothing for ")
                          : std::string(" - waiting for the server to answer, "))
            + std::to_string(quietMs / 1000) + " s; giving up on this attempt in "
            + std::to_string(left) + " s";
    }
    setupView.repaint();

#ifdef __EMSCRIPTEN__
    // what is downloaded from where (and which attempt), then how far along
    Web::reportGameData("progress",
                        fraction,
                        setupView.heading,
                        setupView.detail.empty()
                            ? setupView.progressText
                            : setupView.detail + "\n" + setupView.progressText);
#endif

    window.setTitle("ioquake3 (eacp) - downloading the demo, " + std::to_string(percent) + "%");
}

void Setup::stopTicking()
{
    // Not the timer itself: this can run inside its own tick
    downloading = false;
}

void Setup::finish()
{
    if (finished)
        return;

    finished = true;
    stopTicking();
    state.ready = true;
    window.setTitle("ioquake3 (eacp)");

#ifdef __EMSCRIPTEN__
    Web::reportGameData("ready", -1.0, "Starting Quake III Arena", "");
#endif

    if (onReady)
        onReady();
}
} // namespace QEACP::GameData
