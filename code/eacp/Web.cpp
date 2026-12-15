// ioquake3-eacp in the browser: the host's page-only half (Web.h).

#include "Web.h"
#include "eacp_bridge.h"

#include <emscripten.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <system_error>

// The JS halves, at global scope (EM_JS declares extern "C" functions).

// Module.qeacpGameDataStatus(kind, fraction, heading, detail), which the page
// (index.html) sets to draw the setup's progress; nothing without a page.
EM_JS(void, qeacp_web_report_game_data,
      (const char* kind, double fraction, const char* heading, const char* detail),
      {
          const report = Module['qeacpGameDataStatus'];

          if (typeof report === 'function')
          {
              try
              {
                  report(UTF8ToString(kind), fraction, UTF8ToString(heading), UTF8ToString(detail));
              }
              catch (e)
              {
                  console.warn('ioquake3: the page could not show the game data status: ' + e);
              }
          }
      });

// The page keeps what the engine wants (Module.qeacpPointerWanted) and takes
// the pointer on the next click on the canvas when it is not locked
// (index.html): requestPointerLock outside a user gesture is refused. A lock
// the browser ends with its own Escape, which no keydown reports, is handed
// back to the canvas by the page as an Escape key, so the menu opens.
EM_JS(void, qeacp_web_set_pointer_wanted, (int wanted), {
    Module['qeacpPointerWanted'] = !!wanted;

    if (typeof Module['qeacpPointerWantedChanged'] === 'function')
        Module['qeacpPointerWantedChanged'](!!wanted);
});

// Module.qeacpGameplayInputChanged(gameplay), which the page (index.html)
// sets to show its on-screen touch controls only while the game has the input.
EM_JS(void, qeacp_web_set_gameplay_input, (int gameplay), {
    Module['qeacpGameplayInput'] = !!gameplay;

    if (typeof Module['qeacpGameplayInputChanged'] === 'function')
        Module['qeacpGameplayInputChanged'](!!gameplay);
});

// Sys_FadeOutSoundWhileBlocked in dhewm3's sys/web/web_main.cpp, on the
// same miniaudio (MakeASound's device layer): the sound reaches the page
// through miniaudio's ScriptProcessorNode, whose callback runs on the page's
// own thread. While a level loads that thread is busy, the callback cannot
// run, and the browser plays the node's last block over and over - a buzz for
// as long as the load takes.
//
// A threads build (QEACP_WEB_THREADS) plays through MakeASound's AudioWorklet
// instead, whose callback runs on the browser's audio thread and goes on
// reading the mixer's ring while the page's thread is busy, as a desktop
// device does (Host.cpp's no-op): miniaudio has no ScriptProcessorNode for it,
// so this finds no device and does nothing. Where the worklet could not
// start, MakeASound's fallback is a ScriptProcessor of its own, which this
// does not reach either.
//
// This puts a GainNode between the node and the speakers (once per device) and
// ramps it down. An AudioParam ramp is carried out by the browser's audio
// thread, so it runs while the page's thread is blocked. The fade back in is
// armed with a timeout, which can only fire once the page's thread is free
// again - after the load, however it ended - and waits a little first, so the
// audio queued before the load and the node's stale blocks play silent.
EM_JS(void, qeacp_web_fade_out_sound_while_blocked, (int fadeOutMs, int holdMs, int fadeInMs), {
    const miniaudio = globalThis.miniaudio;

    if (!miniaudio || !miniaudio.devices)
        return;

    const outputs = [];

    for (const device of miniaudio.devices)
    {
        if (!device || !device.webaudio || !device.scriptNode)
            continue;

        const context = device.webaudio;

        if (!device.qeacpGain)
        {
            const gain = context.createGain();
            gain.connect(context.destination);
            device.scriptNode.disconnect();
            device.scriptNode.connect(gain);
            device.qeacpGain = gain;
        }

        const param = device.qeacpGain.gain;
        const now = context.currentTime;

        if (param.cancelAndHoldAtTime)
        {
            param.cancelAndHoldAtTime(now);
        }
        else
        {
            param.cancelScheduledValues(now);
            param.setValueAtTime(param.value, now);
        }

        param.linearRampToValueAtTime(0, now + fadeOutMs / 1000);
        outputs.push(device);
    }

    clearTimeout(globalThis.qeacpSoundFadeIn);
    globalThis.qeacpSoundFadeIn = setTimeout(() => {
        for (const device of outputs)
        {
            const param = device.qeacpGain.gain;
            const now = device.webaudio.currentTime;
            const start = now + holdMs / 1000;

            param.cancelScheduledValues(0);
            param.setValueAtTime(0, now);
            param.setValueAtTime(0, start);
            param.linearRampToValueAtTime(1, start + fadeInMs / 1000);
        }
    }, 0);
});

namespace QEACP::Web
{
namespace fs = std::filesystem;

namespace
{
void linkInto(const fs::path& link, const fs::path& target)
{
    std::error_code error;
    fs::create_directories(target, error);

    if (fs::is_symlink(link, error))
        return;

    // A real directory there (made before the link was): moved into the kept
    // tree, so nothing written to it is lost
    if (fs::is_directory(link, error))
    {
        for (const auto& entry: fs::directory_iterator(link, error))
            fs::rename(entry.path(), target / entry.path().filename(), error);

        fs::remove_all(link, error);
    }

    fs::create_directories(link.parent_path(), error);
    fs::create_directory_symlink(target, link, error);

    if (error)
        std::fprintf(stderr,
                     "ioquake3: %s is not kept across visits: %s\n",
                     link.string().c_str(),
                     error.message().c_str());
}
} // namespace

void prepareStorage()
{
    // HOME is Emscripten's /home/web_user; the engine's XDG paths
    // (sys_unix.c's Sys_HomeConfigPath and Sys_HomeStatePath) follow it.
    const char* home = std::getenv("HOME");
    const fs::path homePath = home && *home ? home : "/home/web_user";
    const auto kept = homePath / ".local" / "share" / ".ioquake3-eacp";

    linkInto(homePath / ".config", kept / "config");
    linkInto(homePath / ".local" / "state", kept / "state");
}

void reportGameData(const std::string& kind,
                    double fraction,
                    const std::string& heading,
                    const std::string& detail)
{
    qeacp_web_report_game_data(kind.c_str(), fraction, heading.c_str(), detail.c_str());
}

void setPointerWanted(bool wanted)
{
    qeacp_web_set_pointer_wanted(wanted ? 1 : 0);
}

void setGameplayInput(bool gameplay)
{
    qeacp_web_set_gameplay_input(gameplay ? 1 : 0);
}
} // namespace QEACP::Web

// The page's on-screen touch controls (index.html), called from its pointer
// handlers on the main thread between frames, as eacp's own input is.
// action is a QEACP_TOUCH_* (eacp_bridge.h); dx, dy are CSS pixels.
extern "C" EMSCRIPTEN_KEEPALIVE void qeacp_web_touch_button(int action, int down)
{
    QEACP_TouchButton(action, down);
}

extern "C" EMSCRIPTEN_KEEPALIVE void qeacp_web_touch_look(double dx, double dy)
{
    QEACP_TouchLook(static_cast<float>(dx), static_cast<float>(dy));
}

extern "C" void QEACP_Host_FadeOutSoundWhileBlocked(void)
{
    // fade out, then once unblocked: silent for long enough to drain what was
    // queued before (the mixer's ring), then fade in
    qeacp_web_fade_out_sound_while_blocked(100, 200, 300);
}
