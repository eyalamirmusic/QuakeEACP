#pragma once

// ioquake3-eacp in the browser: what only a page has to say on the host's
// side. Built into the Emscripten client only (cmake/eacp_web.cmake); every
// caller is behind __EMSCRIPTEN__.
//
// The page (code/eacp/web/index.html, GameData.js) chooses the game data and
// unlocks audio and the pointer with its click to play before the engine runs;
// code/eacp/web/Storage.js, a --pre-js, puts the player's own game data into
// the in-memory file system and keeps ~/.config and ~/.local/state beside
// eacp's ~/.local/share across visits. What reaches C++ from there is below.

#include <string>

namespace QEACP::Web
{
// Where the player's own game data is put before main() (Storage.js): the
// fs_basepath of a full game, with its paks in baseq3/.
inline constexpr auto fullGameBasePath = "/qeacp/full";

// Run before anything reads a home directory: ~/.config (q3config.cfg) and
// ~/.local/state become links into ~/.local/share, the directory eacp keeps
// in IndexedDB (CMake/Web/PersistentStorage.js), so all three outlive a
// reload through the one mount and its one write-back.
void prepareStorage();

// Tells the page what the game data setup is doing (GameData.cpp): the page
// draws the progress itself, as the setup's 2D view draws nothing on the web.
// kind is "status", "progress", "error" or "ready"; fraction is 0..1 or
// negative for none.
void reportGameData(const std::string& kind,
                    double fraction,
                    const std::string& heading,
                    const std::string& detail);

// The engine has asked for the pointer (in_eacp.c's mouse policy), or let it
// go. A page can lock the pointer only inside a user gesture, so the page
// takes the next click on the canvas when this cannot lock it at once.
void setPointerWanted(bool wanted);

// The game itself has the input (in a level, no menu, console or chat), or
// no longer has it (in_eacp.c's IN_Frame): Module.qeacpGameplayInputChanged,
// which the page uses to show its on-screen touch controls only in play. The
// controls come back in through qeacp_web_touch_button and
// qeacp_web_touch_look (Web.cpp), exported to the page.
void setGameplayInput(bool gameplay);
} // namespace QEACP::Web
