#pragma once
// The app's first view: VanaCore's card over the background picture, its head (the installed VanaCore's version, who made it),
// tabs under it (FFXI, Graphics, Profiles, Servers, Pivot, Addons, Logs, Settings: home_pages.cpp, home_profiles.cpp,
// home_servers.cpp, home_addons.cpp, home_settings.cpp; Errors, red, when something's wrong), and a glass bar at the bottom:
// the profile, the server and START side by side in its middle (VanaCore.exe --retail, or a server's login, with the
// profile's settings file).

#include <windows.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "app_api.h"
#include "migrate.h"
#include "ui.h"

namespace vcapp {

class Home {
public:
    explicit Home(const VanaCoreAppHost& host);
    Home(const Home&) = delete;
    Home& operator=(const Home&) = delete;

    // Shows it (closing the splash once it's up) and waits until it's shut: the exit code
    int run();

private:
    // What's under the mouse: the card's controls; a page's list rows from kRow, four ids a row (kRow + row * 4 + part)
    enum Hit : int {
        kNone = 0,
        kClose,
        kPlay,
        kProfile, // the footer's profile button
        kServer,  // the footer's server button
        kTab = 10, // + the tab
        kLocate = 20,
        kPad,
        kFfxiFolder,
        kFfxiConfig, // the Graphics tab's: the game's own settings tool
        kRenderer = 30, // + the choice
        kVsync = 40, // the Graphics tab's switches
        kFpsCounter,
        kPivotOn = 50,
        kPivotRoot,
        kPivotOpen,
        kGithub = 60,
        kDiscord, // the FFXI tab's: VanaCore's Discord
        kNewProfile = 70,
        kNewServer,  // the Servers tab's: Add Server; the form's Save, Cancel, its text fields (+ the field)
        kFormSave,
        kFormCancel,
        kFormField,
        kMenu = 80, // the profile pick-list: + the profile; kMenuManage its last row
        kMenuManage = 99,
        kRow = 100,
        kProfileRow = 1000, // the Profiles tab's rows: + row * 8 + part (0 pick, 1 rename, 2 delete, 3 the name's box, 4 shortcut)
        kDrop = 5000,       // the Graphics tab's drop-downs: + the drop-down
        kSetting = 5300,    // the Settings tab's rows: + the row
        kServerMenu = 5400, // the server pick-list: + the server (0 Retail); kServerManage its last row
        kServerManage = 5499,
        kServerRow = 5500,  // the Servers tab's rows: + row * 4 + part (0 pick, 1 edit, 2 delete; row 0 Retail)
        kLogsFolder = 5900,
        kFromAshita = 5910, // the Addons tab's: From Ashita, From Windower, Open boot.txt, Open the addons folder
        kFromWindower,
        kOpenBoot,
        kOpenAddons,
        kLogRow = 6000,     // the Logs tab's rows: + the log
        kDropItem = 100000, // the open drop-down's list: + the choice (above them all: the font list has hundreds)
    };
    // the Graphics tab's six (kMode to kBackgroundFps), then the Settings tab's, then the server form's
    enum Drop { kMode, kResolution, kUiResolution, kMaxFps, kCutsceneFps, kBackgroundFps, kAddonFont, kLoginVersion, kDrops };
    // A drop-down's choice: what's written, what's shown; sep: a line between groups
    struct Choice {
        std::wstring value, label;
        bool sep = false;
        bool header = false; // a group's name over its choices (not one to pick)
    };
    enum Tab { kFfxi, kGraphics, kProfiles, kServers, kPivot, kAddons, kLogs, kSettings, kErrors, kTabs };
    // A log file (logs\, chatlogs\: .txt and .csv): its path from the app's folder, when it was last written, its size
    struct Log {
        std::wstring path;
        FILETIME written{};
        unsigned long long bytes = 0;
    };
    // The FFXI install: its folder and PlayOnline's (the registry's, else what Locate picked), the region's tools
    struct Install {
        std::wstring ffxi, pol, region, pad, config; // (pad: FFXiPadConfig.exe, config: FINAL FANTASY XI Config.exe; "" when there's none)
        bool registry = false;
    };
    // A Pivot overlay: its name as [pivot.order] has it (a folder under the root, or a path), on when it's in the order
    struct Overlay {
        std::wstring name;
        bool on = false;
    };
    // A profile: its name, and its settings file in the app's folder (vanacore.ini, or vanacore.profile-<n>.ini)
    struct Profile {
        std::wstring name, file;
    };
    // A private server: its host, the account's name, its password (sealed for this Windows user: DPAPI, as hex), the XI Loader
    // version its login reports ("": Auto, VanaCore's and then the one the server asks for)
    struct Server {
        std::wstring host, user, sealed, version;
    };
    // Something wrong, on the Errors tab: a line, more about it, and what fixes it (a hit, kNone: nothing to press)
    struct Error {
        std::wstring title, detail;
        int fix = kNone;
        std::wstring fix_label;
    };

    void draw_tabs(float x, float y);
    void draw_footer();
    D2D1_RECT_F draw_picker(float left, float w, float mid, std::wstring name, int hit, bool open);
    void draw_menu();
    void draw_list(int anchor, const std::vector<std::wstring>& names, const std::vector<std::wstring>& details, int picked, int first,
                   int manage, const wchar_t* manage_label);
    void draw_tip();
    void tip(int hit, const std::wstring& text) { tips_.push_back({hit, text}); }
    void render();
    void press(int hit);
    bool play();
    bool can_play() const;
    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam);
    LRESULT handle(UINT message, WPARAM wparam, LPARAM lparam);
    void mouse(UINT message, LPARAM lparam);

    // home_pages.cpp: what's installed, the settings files, and the FFXI, Graphics and Pivot pages
    void detect();
    void load_pivot();
    void save_pivot();
    std::wstring ini_get(const wchar_t* section, const wchar_t* key, const wchar_t* fallback = L"") const;
    void ini_set(const wchar_t* section, const wchar_t* key, const std::wstring* value);
    void set_in(const std::wstring& file, const wchar_t* section, const wchar_t* key, const std::wstring* value);
    std::wstring pick_folder(const wchar_t* title) const;
    void locate();
    void open(const std::wstring& what, const wchar_t* args = nullptr);
    void draw_page(const D2D1_RECT_F& r);
    void page_ffxi(const D2D1_RECT_F& r);
    void page_graphics(const D2D1_RECT_F& r);
    void page_pivot(const D2D1_RECT_F& r);
    void fact(float x, float cy, bool ok, const std::wstring& title, const std::wstring& detail, float room);
    bool press_page(int hit);
    std::wstring drop_value(int d) const;
    std::vector<Choice> choices(int d) const;
    void draw_field(int d, const D2D1_RECT_F& field, std::wstring shown, bool hit = true);
    void draw_drop();
    void pick(int index);
    float t_of(int hit) const;

    // home_update.cpp: VanaCore updated where the installer put it, or installed beside the app when it isn't there (its newest
    // release's VanaCoreInstaller.exe, run silently)
    struct Update {
        enum Stage { kNone, kChecking, kCurrent, kDownloading, kInstalling, kDone, kFailed }; // (kCurrent: nothing newer)
        std::mutex mutex;
        Stage stage = kNone;
        std::wstring version, note; // the release's version, what went wrong
        std::atomic<float> progress{0};
        bool fresh = false;   // no VanaCore beside the app: installing it, not updating it
        bool applied = false; // (kDone: the head's version read again)
    };
    void check_update();
    bool draw_update(float w, float h, float mid);
    bool updating() const;
    bool up_to_date() const;
    void updated();
    void reload_version();

    // home_profiles.cpp: the profiles, the Profiles and Errors pages
    void load_profiles();
    void save_profiles();
    void use_profile(int index);
    void new_profile();
    void delete_profile(int index);
    void start_rename(int index);
    void make_shortcut(int index);
    void end_rename(bool keep);
    bool rename_key(UINT message, WPARAM wparam);
    std::wstring unique_name(const std::wstring& name, int except) const;
    std::vector<Error> errors() const;
    void page_profiles(const D2D1_RECT_F& r);
    void page_errors(const D2D1_RECT_F& r);
    bool press_profiles(int hit);
    void load_logs();
    void page_logs(const D2D1_RECT_F& r);

    // home_servers.cpp: the servers ([app.servers]: Retail first, always, then the private ones), the Servers tab and its form,
    // and START's arguments for the one picked
    void load_servers();
    void save_servers();
    void use_server(int index);
    std::wstring server_name(int index) const;
    void delete_server(int index);
    void open_form(int index);
    void close_form(bool save);
    bool form_key(UINT message, WPARAM wparam);
    bool form_ready() const;
    std::vector<Choice> version_choices() const;
    void draw_text_field(int field, const D2D1_RECT_F& box, const std::wstring& text, const wchar_t* hint, bool secret);
    void page_servers(const D2D1_RECT_F& r);
    void page_server_form(const D2D1_RECT_F& r);
    bool press_servers(int hit);
    bool server_args(std::wstring& args);

    // home_addons.cpp: the Addons tab, Ashita's or Windower's addons, plugins and boot script brought over (migrate.h)
    struct Migration {
        std::mutex mutex;
        std::atomic<bool> running{false};
        bool done = false, fresh = false; // (fresh: just done, the tab's counts read again)
        migrate::Kind kind = migrate::Kind::Ashita;
        std::wstring now;      // the part being copied
        std::atomic<float> progress{0};
        migrate::Result result;
    };
    void count_addons();
    void start_migrate(migrate::Kind kind);
    void page_addons(const D2D1_RECT_F& r);
    bool press_addons(int hit);

    // home_settings.cpp: the Settings tab, VanaCore's settings in sections and what's installed, scrolled by the wheel
    void page_settings(const D2D1_RECT_F& r);
    bool press_settings(int hit);
    std::vector<Choice> font_choices() const;

    const VanaCoreAppHost& host_;
    std::wstring dir_, app_ini_, ini_; // the app's folder, its vanacore.ini (the app's own [app] keys), the profile's file
    std::wstring game_;                // VanaCore.exe beside the app, "" when it isn't there
    std::wstring vanacore_;            // its version (VanaCore.Core.dll's ProductVersion), "" when it has none
    std::wstring error_;               // what went wrong starting it (the Errors tab says)
    std::shared_ptr<Update> update_ = std::make_shared<Update>(); // (shared with its threads, which may outlive the window)
    Install install_;
    std::wstring ffxi_date_; // FFXiMain.dll's date, "" without it
    std::wstring pivot_root_;
    bool pivot_on_ = false;
    std::vector<Overlay> overlays_;
    int pivot_scroll_ = 0;
    std::vector<Profile> profiles_;
    int profile_ = 0, profile_scroll_ = 0;
    std::vector<Server> servers_;
    int server_ = 0, server_scroll_ = 0; // the one START uses (0 Retail, then servers_[n - 1]), the tab's list scrolled
    bool server_menu_ = false;           // the footer's server pick-list is open
    int editing_ = -2;                   // the form: -2 shut, -1 a new server, else the server (servers_[editing_])
    Server form_;                        // what the form has (its password in form_password_, plain, till it's saved)
    std::wstring form_password_;
    int field_ = 0;                      // the form's field being typed in: 0 host, 1 user, 2 password; -1 none
    std::vector<Log> logs_; // newest first, read again each time the tab opens
    int logs_scroll_ = 0;
    int settings_scroll_ = 0; // the Settings tab scrolled this many DIPs (clamped when drawn)
    mutable std::vector<Choice> fonts_; // the addon windows' font's choices, read from the font folders once
    std::shared_ptr<Migration> migration_ = std::make_shared<Migration>(); // (shared with its thread)
    int have_addons_[2] = {}, have_plugins_[2] = {}, boot_loads_ = 0; // the Addons tab's counts (ashita, windower), read as it opens
    int renaming_ = -1; // the profile whose name is being typed, -1: none
    std::wstring typed_;
    std::wstring note_; // the Profiles tab's line after something was done (a shortcut made), till the tab's left
    bool menu_ = false; // the footer's pick-list is open
    int drop_ = -1, drop_scroll_ = 0; // the Graphics tab's open drop-down (-1: none), its list scrolled this many rows
    D2D1_RECT_F drop_at_[kDrops] = {};
    Tab tab_ = kFfxi;
    HWND window_ = nullptr;
    ui::Canvas canvas_;
    ui::Hits<int> hits_;
    int hover_ = kNone, pressed_ = kNone;
    std::vector<std::pair<int, std::wstring>> tips_; // this frame's tooltips, by control
    bool tip_up_ = false;                            // the hovered control's tooltip shows (after kTipDelay still)
    bool tracking_ = false;
};

} // namespace vcapp
