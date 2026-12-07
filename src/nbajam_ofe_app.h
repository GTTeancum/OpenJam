// nbajam_ofe - ReXGlue Recompiled Project
//
// Customize your app by overriding virtual hooks from rex::ReXApp.

#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <system_error>
#include <utility>

#include "config_repair.h"
#include "guest_base.h"
#include "graphics_backend.h"
#include "host.h"
#include "menu_exit.h"
#include "mod_picker.h"
#include "null_page.h"
#include "render_capture.h"
#include "save_migration.h"
#include "unpack_container.h"
#include "video_settings.h"
#include "mod_saves.h"
#include "mod_swap.h"
#include "watchdog.h"
#include "window_title.h"

#include <rex/ui/window_sdl.h>
#include <rex/cvar.h>
#include <rex/input/input_system.h>
#include <rex/logging.h>
#include <rex/rex_app.h>
#include <rex/system/flags.h>

class NbajamOfeApp : public rex::ReXApp {
 public:
  using rex::ReXApp::ReXApp;

  // The folder the executable is in, which in a staged game is the game
  // folder itself.
  static std::filesystem::path ExeDir() { return NbaExeDir(); }

  static std::unique_ptr<rex::ui::WindowedApp> Create(
      rex::ui::WindowedAppContext& ctx) {
    // `--unpack <container>` gets the game out of an Xbox Live download and
    // stops. It is done here, before anything is set up, because there is no
    // game to start yet - that is the whole point of asking. See
    // src/unpack_container.cpp.
    NbaUnpackIfAsked();
    return std::unique_ptr<NbajamOfeApp>(new NbajamOfeApp(ctx, "nbajam_ofe",
        PPCImageConfig));
  }

  // Report the title as owned rather than as a trial.
  //
  // XBLA titles decide this from XamContentGetLicenseMask, where each bit is a
  // granted license and bit 0 conventionally means "purchased". ReXGlue returns
  // whatever the `license_mask` CVar holds, and that defaults to 0 - so every
  // recompiled XBLA title comes up in trial mode out of the box. NBA JAM does
  // exactly that: it has a whole `data/xenon/fe/bounce/screens/trial` tree and
  // gates content on this.
  //
  // The extracted package carries a LIVE signature with License 0 granting
  // bit 0, so 1 is what the real console reports for an owned copy.
  //
  // This only fills in a mask that is still zero. Both the config file and the
  // command line are applied in SetupEnvironment, before this hook runs in
  // SetupPresentation, so setting it unconditionally would silently override
  // whatever the user asked for. Guarding on zero keeps `--license_mask=3` and
  // friends working.
  //
  // The one thing it cannot preserve is an explicit `--license_mask=0`, which
  // is indistinguishable from the default. To look at the trial-only screens
  // under `data/xenon/fe/bounce/screens/trial`, comment out the line below.
  void OnPreSetup(rex::RuntimeConfig& config) override {
    // First thing of all, and before the guest's memory is mapped: if this
    // process is a mod swap, the one it replaced may still be holding the
    // address that memory has to go at. See src/mod_swap.cpp.
    NbaModSwapWaitForPredecessor();
    // A staged game is a folder you can double-click into, so the flags that
    // are mandatory for this title are supplied when nothing else did. Only
    // when still unset: the config file and the command line are both applied
    // before this runs, so anything asked for stays asked for.
    if (config.gpu_plugin.empty()) {
      config.gpu_plugin = "xenos";      // otherwise the window is black
    }
    if (REXCVAR_GET(license_mask) == 0u) {
      REXCVAR_SET(license_mask, 1u);
    }
    // The runtime looks for its controller mappings in whatever folder the
    // game was started from, which for a shortcut or a Steam entry is often
    // not the game's. The copy that ships is beside the executable. Made the
    // default rather than merely set, so that saving settings (F4) does not
    // write this folder's path into the file and break it when the folder
    // moves. Nothing else reads the registry yet; see fullscreen below.
    if (const auto* flag = rex::cvar::GetFlagInfo("hid_mappings_file")) {
      const std::filesystem::path db = ExeDir() / "gamecontrollerdb.txt";
      std::error_code ec;
      if (flag->source == rex::cvar::Source::kDefault &&
          std::filesystem::exists(db, ec)) {
        auto* entry = const_cast<rex::cvar::FlagEntry*>(flag);
        entry->setter(db.string());
        entry->default_value = db.string();
      }
    }
    // Windowed unless someone asks for otherwise. The runtime starts
    // fullscreen by default, and the game then asks for its own video mode a
    // moment later, so a plain double-click filled the screen and then
    // dropped into a window - which is both startling and not what this port
    // is for.
    //
    // Two things make "asked for" harder than it looks (issue #2). An explicit
    // `--fullscreen` or `fullscreen = true` equals the runtime's default, so
    // comparing against the default cannot see it; where the value came from
    // can. And the settings overlay (F4) saves only values that differ from
    // the default, so with the runtime's default left at true, choosing
    // fullscreen there and saving wrote nothing and the next launch was
    // windowed again. Making windowed this port's default fixes both: a saved
    // fullscreen is now a difference, and gets written. Nothing else reads
    // the registry yet, so changing the entry in place is safe here.
    //
    // Except under Proton, which is what a Steam Deck runs this through:
    // there the game is the only thing on the screen and a window is the
    // startling choice, so fullscreen stays the default. The video panel
    // (src/video_settings.cpp) changes it either way.
    const bool wine = NbaRunningUnderWine();
    if (const auto* flag = rex::cvar::GetFlagInfo("fullscreen")) {
      if (flag->source == rex::cvar::Source::kDefault) {
        REXCVAR_SET(fullscreen, wine);
      }
      const_cast<rex::cvar::FlagEntry*>(flag)->default_value =
          wine ? "true" : "false";
    }
    if (wine) {
      REXLOG_INFO("running under Wine or Proton: fullscreen unless asked");
    }
    // A Steam Deck's screen is 1280x800, and the game draws itself at
    // whatever shape it is given (see src/video_settings.cpp), so there it
    // starts at that size and fills the screen rather than leaving bars over
    // a 1280x720 picture. Steam says it is a Deck with SteamDeck=1. Set, not
    // made the default as above: the runtime only takes a window size as the
    // game's video mode when it differs from the default (xboxkrnl_video.cpp),
    // so a default of 1280x800 would be ignored.
    if (NbaRunningOnSteamDeck()) {
      for (const auto& [name, value] :
           {std::pair{"window_width", "1280"}, std::pair{"window_height", "800"}}) {
        if (const auto* flag = rex::cvar::GetFlagInfo(name)) {
          if (flag->source == rex::cvar::Source::kDefault) {
            const_cast<rex::cvar::FlagEntry*>(flag)->setter(value);
          }
        }
      }
      REXLOG_INFO("Steam Deck: 1280x800 unless asked");
    }
    // Stated at boot because the game does not query the mask until well into
    // the front end, so the log is the only way to confirm it without playing.
    REXLOG_INFO("license_mask = {} ({})", REXCVAR_GET(license_mask),
                REXCVAR_GET(license_mask) & 1u ? "full version" : "TRIAL");
    NbaConfigureGraphicsBackend(config);
    rex::ReXApp::OnPreSetup(config);
  }

  // Each mod keeps its own saves; see src/mod_saves.cpp for why sharing them
  // would be worse than it sounds. Here rather than anywhere else because this
  // runs after both the defaults and the command line have been read and
  // before anything opens a save, so it covers however the game was started.
  void OnConfigurePaths(rex::PathConfig& paths) override {
    // The settings file is read straight after this returns, and a copy the
    // runtime saved itself may not be readable as it stands; see
    // src/config_repair.cpp.
    NbaRepairSavedConfig(paths.config_path);
    // The executable sits in the game folder, so with nothing said it plays
    // what is beside it. That is what makes a staged game a folder rather
    // than a command line, and what lets a mod be reached by pointing the
    // same executable at mods\<name> instead.
    const std::filesystem::path home = ExeDir();
    if (paths.game_data_root.empty() && !home.empty()) {
      paths.game_data_root = home;
    }
    std::error_code ec;
    if (paths.metadata_root.empty() && !home.empty() &&
        std::filesystem::exists(home / "metadata", ec)) {
      paths.metadata_root = home / "metadata";
    }
    // On the console this game is patched by a title update, and it looks
    // for one: every data folder it opens, it asks `UPDATE:` for first, and
    // falls back to the disc. Three hundred and fifty times a run, to a
    // device this port never mounted. The roster that came with that update -
    // the 2012 rookies - is what the published mods are built on top of, so
    // without it their teams name players the game has never heard of.
    //
    // An `update` folder beside the game is mounted as that device, so the
    // game finds the update through its own path rather than anything of
    // ours. Nothing there means nothing mounted, exactly as before.
    if (paths.update_data_root.empty() && !paths.game_data_root.empty() &&
        std::filesystem::exists(paths.game_data_root / "update", ec)) {
      paths.update_data_root = paths.game_data_root / "update";
      REXLOG_INFO("update: patching the game from {}",
                  paths.update_data_root.string());
    }
    // Base saves are portable without a marker file. Import the SDK's old
    // Documents location only for the base game, never into a mod's roster.
    if (rex::cvar::Query<std::string>("user_data_root").empty() && !home.empty()) {
      const auto local = home / "saves" / "base";
      if (NbaSavePath(paths.game_data_root).empty()) {
        const auto migrated = NbaImportLegacySaves(paths.user_data_root, local);
        if (migrated == NbaSaveMigration::kImported) {
          legacy_save_import_ = paths.user_data_root;
        }
      }
      paths.user_data_root = local;
    }
    paths.user_data_root = NbaSaveRootFor(paths.user_data_root, paths.game_data_root);
    // The SDK resolves this before OnConfigurePaths; changing user_data_root
    // alone would leave its cache in Documents.
    if (rex::cvar::Query<std::string>("cache_root").empty() && !home.empty()) {
      paths.cache_root = home / "cache";
    }
    // And this is the only place that knows which root won, which is what a
    // swap needs to find the list of mods and its place in it.
    NbaModSwapUseRoot(paths.game_data_root);
    rex::ReXApp::OnConfigurePaths(paths);
  }

  std::optional<rex::PathConfig> OnFinalizePaths(
      const rex::PathConfig& defaults, std::function<void(rex::PathConfig)> resume) override {
    // The window is open on its display, but the guest has not sampled its mode.
    NbaConfigureDisplayRefresh(window());
    NbaKeepGuestPictureShape();
    return rex::ReXApp::OnFinalizePaths(defaults, std::move(resume));
  }

  // The window is named after the executable unless something says otherwise.
  void OnPostSetup() override {
    if (auto* graphics = runtime()->graphics_system()) {
      NbaRenderCaptureStart(imgui_drawer(), graphics->presenter());
    }
    // Where the guest's memory went is the first thing worth knowing about a
    // launch that goes wrong; see src/guest_base.h.
    NbaReportGuestBase();
    // The guest's memory exists by now, and address zero is the one part of
    // it the console left unmapped. See src/null_page.cpp for why this port
    // maps it.
    NbaMapNullPage();
    // A game that stops dead says nothing about why on its own.
    NbaStartWatchdog();
    // The chooser reads the controller itself and needs to be able to hold
    // the game's own input still while it does; see src/mod_picker.cpp.
    NbaModPickerUseInput(
        static_cast<rex::input::InputSystem*>(runtime()->input_system()));
    // The Video tab is changed from the game's thread, and fullscreen has to
    // be switched from the window's; see src/video_settings.cpp.
    NbaVideoUseUiThread([this](std::function<void()> fn) {
      app_context().CallInUIThread(std::move(fn));
    });
    NbaVideoUseResize([this](int width, int height) {
      // Window::Create on this SDK always makes a WindowSDL.
      if (window()) {
        static_cast<rex::ui::WindowSDL*>(window())->SetWindowedSize(width, height);
      }
    });
    // Said here rather than where it is decided, because paths are resolved
    // before logging exists.
    REXLOG_INFO("saves: {}", user_data_root().string());
    if (!legacy_save_import_.empty()) {
      REXLOG_INFO("saves: imported from {}; original files retained",
                  legacy_save_import_.string());
    }
    if (window()) {
      // The game and its menus use controller input; no pointer is needed.
      window()->SetCursorVisibility(rex::ui::Window::CursorVisibility::kHidden);
      window()->SetTitle(NbaWindowTitle());
      // A swap replaces the process, and a new process starts behind the one
      // it replaced unless it is told otherwise. See src/mod_swap.cpp.
      NbaModSwapTakeForeground(window()->GetNativeWindowHandle());
      NbaWatchdogWatchWindow(window()->GetNativeWindowHandle());
    }
    rex::ReXApp::OnPostSetup();
  }

#if defined(__linux__)
  void OnPreLaunchModule() override {
    NbaResetMenuExit();
    menu_exit_window_->window = window();
  }

  void OnShutdown() override {
    menu_exit_window_->window = nullptr;
  }

  void OnGuestThreadExit(rex::system::XThread*) override {
    NbaQueueMenuExitClose(app_context(), menu_exit_window_);
  }
#endif

  // The mod list is drawn in the game's own typefaces, which tools/dlc.py
  // unpacks out of the front end's font archive into a folder beside the
  // executable. Here because the atlas is built once, before any dialog.
  void OnConfigureFonts(ImFontAtlas* atlas) override {
    NbaModPickerFonts(atlas);
    rex::ReXApp::OnConfigureFonts(atlas);
  }

  // And from here on it carries the frame rate; see src/window_title.cpp for
  // why the count is taken from ImGui rather than from the game.
  void OnCreateDialogs(rex::ui::ImGuiDrawer* drawer) override {
    NbaTrackFrameRateInTitle(drawer, window());
    NbaModPickerCreate(drawer);
    NbaWatchdogCreate(drawer);
    rex::ReXApp::OnCreateDialogs(drawer);
  }

 private:
#if defined(__linux__)
  const std::shared_ptr<NbaMenuExitWindow> menu_exit_window_ =
      std::make_shared<NbaMenuExitWindow>();
#endif
  std::filesystem::path legacy_save_import_;
};
