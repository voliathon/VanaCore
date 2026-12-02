#pragma once
// The app's first view: VanaCore's card over the background picture. Down its left, the server rail: VanaCore's logo, Retail
// and each private server the player added (its icon, else its initials), + to add one, and VanaCore's own settings at the
// foot. Right of it, the server picked: its name and line, its tabs (Overview, Accounts, Addons, Pivot, Graphics; Errors,
// red, when something's wrong) and their page, and a glass bar at the bottom: the account (a private server's) and START.
// The pages: home_pages.cpp (Overview, Graphics, Pivot), home_servers.cpp (the servers, Accounts, Add a server: Directory,
// From an install, By hand), home_addons.cpp, home_settings.cpp and home_profiles.cpp (VanaCore's Settings and Logs; Errors),
// home_bundled.cpp (the bundled addons, on the Addons tab).

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "app_api.h"
#include "bundled.h"
#include "migrate.h"
#include "ui.h"

namespace vcapp {

namespace net {
class Http;
}

// `path`'s ProductVersion (its version resource's string), "" when it has none
std::wstring product_version(const std::wstring& path);
// `dir`'s VanaCore in use: its VanaCore.exe running, or VanaCore.Core.dll in a game (home_update.cpp)
bool vanacore_in_use(const std::wstring& dir);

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
        kAccount,    // the glass bar's account button
        kRailAdd,    // the rail's +
        kRailApp,    // the rail's VanaCore settings
        kTab = 10,   // + the server's Tab
        kAddTab = 18, // + the Add a server tab (kDirectory, kInstall, kByHand)
        kAppTab = 21, // + VanaCore's tab (AppTab)
        kLocate = 24,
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
        kDiscord,     // the Overview's: the server's link (Retail: VanaCore's Discord)
        kFilesRetail, // the server form's game files: the retail install, its own client, its folder
        kFilesOwn,
        kFilesChoose,
        kScanChoose, // From an install: Choose, Use These
        kScanUse,
        kIconChoose, // the server form's icon
        kNewsRetry,  // the Updates tab: ask GitHub again, every release on GitHub
        kNewsAll,
        kNewAccount = 70,
        kFormSave,
        kFormCancel,
        kFormDelete,
        kFormField, // + the field (Field)
        kMenu = 80, // the account pick-list: + the account; kMenuManage its last row
        kMenuManage = 99,
        kRow = 100,
        kAccountRow = 1000, // the Accounts (Retail: Profiles) tab's rows: + row * 4 + part (0 pick, 1 edit, 2 delete, 3 shortcut)
        kDrop = 5000,       // the drop-downs: + the drop-down
        kSetting = 5300,    // the Settings tab's rows: + the row
        kDirRow = 5400,     // the Directory's Add buttons: + the listing
        kLogsFolder = 5900,
        kPackage, // the Logs tab's Package Support Files (support.h)
        kFromAshita = 5910, // the Addons tab's: From Ashita, From Windower, Open boot.txt, Open the addons folder
        kFromWindower,
        kOpenBoot,
        kOpenAddons,
        kBundledCheck = 5920, // the Addons tab's: a bundled addon's status, to check again
        kScrollBar = 5950,  // a scroll bar under the mouse: + its place in bars_
        kLogRow = 6000,     // the Logs tab's rows: + the log
        kRail = 8000,       // the rail's servers: + the server (0 Retail)
        kAddonRow = 9000,   // the Addons tab's switches: + the addon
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
    // What's right of the rail: a server, Add a server (or Edit), VanaCore's own settings
    enum View { kServerView, kAddView, kAppView };
    enum Tab { kOverview, kUpdates, kAccounts, kAddons, kPivot, kGraphics, kConfig, kErrors, kTabs }; // (Config: a private server's own)
    enum AddTab { kDirectory, kInstall, kByHand };
    enum AppTab { kAppSettings, kAppLogs, kAppTabs };
    // The text fields: the server form's, then the account form's
    enum Field { kFieldName, kFieldHost, kFieldLink, kFieldUser, kFieldPassword, kFields };
    // A log file (logs\, chatlogs\: .txt and .csv): its path from the app's folder, when it was last written, its size
    struct Log {
        std::wstring path;
        FILETIME written{};
        unsigned long long bytes = 0;
    };
    // The FFXI install: its folder and PlayOnline's (the registry's, else what Locate picked; a server's own client), the
    // region's tools
    struct Install {
        std::wstring ffxi, pol, region, pad, config; // (pad: FFXiPadConfig.exe, config: FINAL FANTASY XI Config.exe; "" when there's none)
        bool registry = false;
    };
    // A Pivot overlay: its name as [pivot.order] has it (a folder under the root, or a path), on when it's in the order
    struct Overlay {
        std::wstring name;
        bool on = false;
    };
    // A private server's account: its name, its password sealed for this Windows user (DPAPI, as hex). Retail's are its
    // profiles (PlayOnline does the login): a name and a settings file of its own (`file`, in VanaCore's folder: vanacore.ini,
    // vanacore.profile-<n>.ini)
    struct Account {
        std::wstring user, sealed, file;
    };
    // A server: Retail (always the first: id "", vanacore.ini, PlayOnline's login) or a private one, servers\<id>\ (its
    // server.ini, its settings file vanacore.ini, its icon). `version`: the XI Loader version its login reports ("" Auto);
    // `own`: its own client, `folder` its FINAL FANTASY XI folder (else the retail install); `icon`: "res:NAME", a full path, or "".
    struct Server {
        std::wstring id, name, host, version, link, icon, folder;
        bool own = false;
        std::vector<Account> accounts;
        int account = 0;
        std::uint32_t colour = 0x3E5CB3, ink = 0xFFFFFF; // its initials' tile (no icon)
        bool retail() const { return id.empty(); }
    };
    // A line of a release's notes: a section's heading, a bullet (its label, its text) or a line of text
    struct NewsLine {
        enum Kind { kHeading, kBullet, kText } kind = kText;
        std::wstring label, text;
    };
    // A release of VanaCore or the App on GitHub: its version, the day it was published (this PC's time), its notes
    struct Release {
        std::wstring product, version, date;
        SYSTEMTIME published{};
        std::vector<NewsLine> lines;
    };
    // The releases the Updates tab shows, asked of GitHub as the app opens (shared with its thread)
    struct News {
        enum Stage { kNotAsked, kAsking, kGot, kFailed };
        std::mutex mutex;
        Stage stage = kNotAsked;
        std::vector<Release> releases;
    };
    // Something wrong, on the Errors tab: a line, more about it, and what fixes it (a hit, kNone: nothing to press)
    struct Error {
        std::wstring title, detail;
        int fix = kNone;
        std::wstring fix_label;
    };
    // An addon or plugin of VanaCore's collection: its name (its folder's, its .dll's), its kind (ashita, windower, vanacore),
    // and whether the server's boot script loads it
    struct Addon {
        std::wstring name, kind;
        bool plugin = false, on = false;
        int rank = 0;          // VanaCore comes with it: its place at the list's top, 1 on; 0 any other
        int bundled = -1;      // its place in bundled::list() (the App keeps it up to date), -1: not there
        bool at_start = false; // it loads by itself, unless [addons] <name>=0 (not a boot script's line)
        bool locked = false;   // always on (/vana)
    };
    // What From an install found in another launcher's folder
    struct Scan {
        std::wstring root, name, ffxi, host, version, xiloader, pivot_root;
        std::vector<std::wstring> overlays;
        std::vector<std::shared_ptr<migrate::Found>> installs; // its Ashita and Windower, their addons copied after Save
        int addons = 0, plugins = 0;
    };

    void draw_rail();
    void draw_head();
    void draw_tabs(float x, float y);
    void draw_footer();
    D2D1_RECT_F draw_picker(float left, float w, float mid, std::wstring name, int hit, bool open);
    void draw_menu();
    void draw_tip();
    void server_tile(const Server& s, const D2D1_RECT_F& r, float radius); // its icon, else its initials on its colour
    void tip(int hit, const std::wstring& text) { tips_.push_back({hit, text}); }
    void render();
    void press(int hit);
    bool play();
    bool can_play() const;
    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam);
    LRESULT handle(UINT message, WPARAM wparam, LPARAM lparam);
    void mouse(UINT message, LPARAM lparam);
    void wheel(WPARAM wparam, LPARAM lparam);
    // A scroll bar down from (x, top), `h` tall, for *scroll (0..max: rows or DIPs), `share` of the list showing: drawn, and
    // its thumb dragged (or the track clicked) with the mouse
    void scroll_bar(int* scroll, int max, float share, float x, float top, float h);
    int bar_at(D2D1_POINT_2F p) const; // the scroll bar under `p` (its place in bars_), -1 none
    void drag_bar(float y);            // the dragged bar's thumb to the mouse at `y`

    // home_pages.cpp: what's installed, the settings files, and the Overview, Graphics and Pivot pages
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
    void page_overview(const D2D1_RECT_F& r);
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
    // home_bundled.cpp: the bundled addons (bundled.h), checked after VanaCore on the same thread
    struct Bundled {
        enum Stage { kNone, kChecking, kUnknown, kCurrent, kDownloading, kInstalling, kWaiting, kFailed }; // (kUnknown: no feed)
        struct Item {
            Stage stage = kNone;
            std::wstring installed, version, note; // the version there ("" none), the newest, what went wrong
            float progress = 0;
        };
        std::mutex mutex;
        std::vector<Item> items = std::vector<Item>(bundled::list().size());
        std::atomic<bool> busy{false};
    };
    void check_update();
    void start_updates(bool vanacore);
    static void update_vanacore(const std::shared_ptr<Update>& state, bool fresh, const std::wstring& installed, const std::wstring& dir, HWND window);
    static Bundled::Item update_bundled(net::Http& http, const std::wstring& dir, std::size_t index, const std::function<bool(const Bundled::Item&)>& set);
    static void run_bundled(const std::shared_ptr<Bundled>& state, const std::wstring& dir, HWND window);
    std::wstring bundled_line(float& share, bool& failed) const;
    void draw_bundled(int index, float right, float cy);
    bool press_bundled(int hit);
    bool draw_update(float x, float w, float h, float mid);
    bool updating() const;
    bool up_to_date() const;
    void updated();
    void reload_version();

    // home_servers.cpp: the servers ([app.servers]: their folders in order, [app] server the one picked), their accounts,
    // the Accounts page, Add a server (the directory, another launcher's install, by hand) and Edit, and START's arguments
    void load_servers();
    void save_servers();
    void save_server(const Server& s);
    void use_server(int index);
    void use_account(int index);
    std::vector<std::wstring> settings_files(bool retail_install) const; // every server's (and Retail profile's) file
    void make_shortcut(int index);
    Server& current() { return servers_[server_]; }
    const Server& current() const { return servers_[server_]; }
    std::wstring server_ini(const Server& s) const; // its settings file, full path
    std::wstring server_dir(const Server& s) const;
    void open_add();
    void open_config();
    void close_form(bool save);
    void delete_server();
    bool form_key(UINT message, WPARAM wparam);
    bool form_ready() const;
    std::vector<Choice> version_choices() const;
    std::wstring& field_text(int field);
    void draw_text_field(int field, const D2D1_RECT_F& box, const wchar_t* hint, bool secret);
    void page_accounts(const D2D1_RECT_F& r);
    void page_directory(const D2D1_RECT_F& r);
    void page_install(const D2D1_RECT_F& r);
    void page_server_form(const D2D1_RECT_F& r);
    void scan_install(const std::wstring& root);
    void choose_icon();
    void choose_client();
    bool press_servers(int hit);
    bool server_args(std::wstring& args);

    // home_news.cpp: the Updates tab, the newest VanaCore and VanaCore App releases' notes (GitHub's releases), scrolled
    void fetch_news();
    bool news_today() const; // a release shown is today's: NEW on the tab
    void page_updates(const D2D1_RECT_F& r);
    bool press_news(int hit);

    // home_addons.cpp: the Addons tab (the collection, a switch each for the server's boot script), Ashita's or Windower's
    // addons, plugins and boot script brought over (migrate.h)
    struct Migration {
        std::mutex mutex;
        std::atomic<bool> running{false};
        bool done = false, fresh = false; // (fresh: just done, the tab's counts read again)
        migrate::Kind kind = migrate::Kind::Ashita;
        std::wstring now;      // the part being copied
        std::atomic<float> progress{0};
        migrate::Result result;
    };
    std::wstring boot_name(const Server& s) const;
    void ensure_boot(const Server& s, bool fresh);
    void load_addons();
    bool ini_on(const std::wstring& name) const;
    void toggle_addon(int index);
    void start_migrate(migrate::Kind kind);
    void run_migrate(std::vector<std::shared_ptr<migrate::Found>> found, const std::wstring& boot);
    void page_addons(const D2D1_RECT_F& r);
    bool press_addons(int hit);

    // home_settings.cpp: VanaCore's Settings tab, its settings in sections and what's installed, scrolled by the wheel (the
    // view's ini_get reads vanacore.ini, its ini_set writes every server's file)
    void page_settings(const D2D1_RECT_F& r);
    bool press_settings(int hit);
    std::vector<Choice> font_choices() const;

    // home_profiles.cpp: the Errors and Logs pages
    std::vector<Error> errors() const;
    void page_errors(const D2D1_RECT_F& r);
    bool press_logs(int hit);
    void load_logs();
    void page_logs(const D2D1_RECT_F& r);

    const VanaCoreAppHost& host_;
    std::wstring dir_, app_ini_, ini_; // the app's folder, its vanacore.ini (Retail's, and the app's own [app] keys), the server's file
    std::wstring game_;                // VanaCore.exe beside the app, "" when it isn't there
    std::wstring vanacore_;            // its version (VanaCore.Core.dll's ProductVersion), "" when it has none
    std::wstring error_;               // what went wrong starting it (the Errors tab says)
    std::shared_ptr<Update> update_ = std::make_shared<Update>(); // (shared with its threads, which may outlive the window)
    std::shared_ptr<Bundled> bundled_ = std::make_shared<Bundled>();
    std::shared_ptr<News> news_ = std::make_shared<News>();
    int news_scroll_ = 0;     // the Updates tab scrolled this many DIPs (clamped when drawn), its content's height
    float news_height_ = 0;
    Install install_;
    std::wstring ffxi_date_; // FFXiMain.dll's date, "" without it
    std::wstring pivot_root_;
    bool pivot_on_ = false;
    std::vector<Overlay> overlays_;
    int pivot_scroll_ = 0;
    std::vector<Server> servers_; // Retail first
    int server_ = 0, rail_scroll_ = 0, account_scroll_ = 0, dir_scroll_ = 0;
    View view_ = kServerView;
    Tab tab_ = kOverview;
    int add_tab_ = kDirectory, app_tab_ = 0;
    // the server form (Add a server, the Config tab): what it has, which server it edits (-1 a new one), where it was filled from
    Server form_;
    int editing_ = -1;
    std::wstring source_;
    std::shared_ptr<Scan> scan_, import_; // From an install: what was found; what Use These brought to the form
    // the account form: -2 shut, -1 a new account, else the account being edited; its name and password (plain, till saved)
    int account_form_ = -2;
    std::wstring account_user_, account_password_;
    int field_ = -1; // the field being typed in (Field), -1 none
    std::wstring note_; // the Profiles tab's line after something was done (a shortcut made), till the tab's left
    std::vector<Log> logs_; // newest first, read again each time the tab opens
    std::wstring logs_note_; // the Logs tab's line after Package Support Files (logs_ok_: made, else what went wrong), till the tab's left
    bool logs_ok_ = false;
    int logs_scroll_ = 0;
    int settings_scroll_ = 0; // the Settings tab scrolled this many DIPs (clamped when drawn)
    mutable std::vector<Choice> fonts_; // the addon windows' font's choices, read from the font folders once
    std::shared_ptr<Migration> migration_ = std::make_shared<Migration>(); // (shared with its thread)
    std::vector<Addon> addons_; // the Addons tab's list, read as it opens and as the server changes
    int addons_scroll_ = 0;
    bool menu_ = false; // the glass bar's account pick-list is open
    int drop_ = -1, drop_scroll_ = 0; // the open drop-down (-1: none), its list scrolled this many rows
    D2D1_RECT_F drop_at_[kDrops] = {};
    HWND window_ = nullptr;
    ui::Canvas canvas_;
    ui::Hits<int> hits_;
    int hover_ = kNone, pressed_ = kNone;
    // this frame's scroll bars: what they scroll, its most, their track and thumb (in the card's DIPs); the one being dragged
    // (what it scrolls, nullptr none) and where on its thumb it was taken
    struct Bar {
        int* scroll;
        int max;
        D2D1_RECT_F hit, thumb;
        float top, h;
    };
    std::vector<Bar> bars_;
    int* dragging_ = nullptr;
    float grab_ = 0;
    std::vector<std::pair<int, std::wstring>> tips_; // this frame's tooltips, by control
    bool tip_up_ = false;                            // the hovered control's tooltip shows (after kTipDelay still)
    bool tracking_ = false;
};

} // namespace vcapp
