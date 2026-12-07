// NBA JAM: On Fire Edition - the video settings a player can reach in-game
//
// See video_settings.cpp.

#pragma once

#include <functional>
#include <string>
#include <vector>

namespace rex::ui {
class Window;
}

// One line of the Video tab: what it is called, what it can be, and which
// of those it is now. `restart` is set on the lines that only take effect at
// the next launch.
struct NbaVideoRow {
  std::string name;
  std::vector<std::string> choices;
  int at = 0;
  bool restart = false;
};

// The tab's lines as they stand.
std::vector<NbaVideoRow> NbaVideoRows();

// Set one line to one of its choices, apply it if it can be applied while the
// game runs, and write it to the settings file.
void NbaVideoSet(int row, int at);

// Every line back to how a fresh install starts.
void NbaVideoReset();

// How to run something on the UI thread, where anything that touches the
// window has to happen. Until it is given, changes are made where they are
// asked for.
void NbaVideoUseUiThread(std::function<void(std::function<void()>)> run);

// How to resize the window; called on the UI thread.
void NbaVideoUseResize(std::function<void(int, int)> resize);

// Before the guest starts: keep the game's picture 16:9 when the chosen window
// is wider than that (the window size is otherwise taken as the video mode).
void NbaKeepGuestPictureShape();

// Whether anything chosen since launch is waiting for a restart.
bool NbaVideoRestartPending();

// Sample the open window on the UI thread, before the guest GPU starts.
void NbaConfigureDisplayRefresh(const rex::ui::Window* window);

// Whether this is a Windows build running under Wine or Proton - which is
// what a Steam Deck is.
bool NbaRunningUnderWine();

// Whether Steam says this is a Steam Deck (SteamDeck=1), whose screen is
// 1280x800.
bool NbaRunningOnSteamDeck();
