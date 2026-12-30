#pragma once

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "../app_model.h"
#include "../core/debloat.h"
#include "../core/default_apps.h"
#include "../core/levels.h"
#include "../core/scan_types.h"
#include "../core/shell_entries.h"
#include "../core/startup_logic.h"
#include "../core/tune.h"
#include "../core/uninstall_logic.h"
#include "../platform/default_apps.h"
#include "../platform/task_scheduler.h"
#include "../platform/uninstall.h"
#include "../platform/update.h"
#include "dialogs.h"
#include "gfx.h"
#include "scan_pool.h"
#include "text.h"
#include "theme.h"
#include "tray.h"
#include "ui_style.h"
#include "widgets.h"

inline constexpr wchar_t kAboutRepoLabel[] = L"LightCleaner on GitHub";

struct CleanShared {
    std::mutex m;
    std::atomic<bool> cancel{ false };
    std::atomic<bool> finished{ false };
    int total = 0;
    std::atomic<int> current{ 0 };
    std::atomic<size_t> items_done{ 0 };
    std::mutex name_mutex;
    std::wstring current_name;
    CleanReport report;
    std::wstring log_path;
};

struct UninstallShared {
    std::mutex m;
    std::wstring error;
    bool ok = false;
    InstalledProgram program;
    TraceSnapshot snapshot;
    LeftoverScanResult leftovers;
    CleanReport report;
};

struct IntegrationsShellShared {
    std::mutex m;
    std::vector<ShellEntry> entries;
    bool has_backup = false;
    bool done = false;
};

struct IntegrationsDefaultsShared {
    std::mutex m;
    DefaultAppsSnapshot snapshot;
    bool done = false;
};

struct IntegrationsApplyShared {
    std::mutex m;
    CategoryApplyResult result;
    DefaultAppsSnapshot snapshot;
    bool done = false;
    std::wstring live; // latest live progress while busy
    std::wstring summary; // restore summary
    int restored = 0;
    int failed = 0;
    bool restore = false;
    bool restore_ok = false;
};

struct IntegrationsShellJobShared {
    std::mutex m;
    bool done = false;
    bool ok = false;
    std::wstring status;
    std::wstring live;
    std::vector<ShellEntry> entries;
    bool has_backup = false;
};

enum class ButtonKind { Neutral, Accent, Link, Danger, Ghost };

class MainWindow {
public:
    // Runtime class name: distinct in DEV mode so a DEV instance can coexist
    // with the installed app (single-instance lookup by class).
    static const wchar_t* class_name();
    static std::wstring window_title();
    static constexpr UINT WM_APP_SHOW = WM_APP + 20;
    static constexpr UINT WM_APP_QUIT = WM_APP + 21;
    static constexpr UINT WM_APP_CLEAN = WM_APP + 41;
    static constexpr UINT WM_APP_TASK = WM_APP + 42;
    static constexpr UINT WM_APP_UPDATE = WM_APP + 43;
    static constexpr UINT WM_APP_INT_SHELL = WM_APP + 44;
    static constexpr UINT WM_APP_INT_DEFAULTS = WM_APP + 45;
    static constexpr UINT WM_APP_INT_APPLY = WM_APP + 46;

    enum Page {
        PageClean = 0,
        PageBoost,
        PageOptimize,
        PageDebloat,
        PageSchedule,
        PageStartup,
        PageUninstaller,
        PageIntegrations,
        PageExclusions,
        PageSettings,
        PageCount
    };
    enum FocusField { FocusNone = 0, FocusCleanSearch, FocusScheduleName, FocusUninstSearch, FocusExclInput, FocusIntegrationsSearch };

    bool create(HINSTANCE instance, bool start_minimized, bool start_silent, std::wstring* error);
    void destroy();
    HWND hwnd() const { return hwnd_; }
    void open_show();   // second-instance activation
    void request_auto_clean(const std::wstring& profile);
    // First-run offer to create Desktop/Start Menu shortcuts; refreshes
    // existing shortcuts silently (updates never ask again).
    void maybe_offer_shortcuts();

    int s(int logical) const { return MulDiv(logical, dpi_, 96); }

    struct Layout {
        RECT sidebar{};
        RECT content{};
        RECT title{};
        RECT subtitle{};
        RECT search{};
        RECT btn_primary{};
        RECT btn_stop{};
        RECT seg_std{};
        RECT seg_expert{};
        RECT footer{};
        RECT footer_action{};
        RECT footer_link{};
        RECT footer_dismiss{};
        // clean expert
        RECT tree_card{};
        RECT tree_head{};
        RECT tree_body{};
        RECT tree_scroll{};
        RECT details_card{};
        RECT details_items{};
        RECT details_items_scroll{};
        RECT details_btn_view{};
        RECT details_btn_exclude{};
        // clean standard
        RECT std_global_bar{};
        RECT std_global_pill[4]{};
        RECT std_list{};
        RECT std_scroll{};
        // boost
        RECT boost_card{};
        RECT boost_btn{};
        // optimize
        RECT opt_card{};
        RECT opt_scroll{};
        std::vector<RECT> opt_cat_card{}; // indexed by TuneCategory
        std::vector<RECT> opt_tweak_row{};
        std::vector<RECT> opt_tweak_check{};
        RECT opt_summary{};
        RECT opt_btn_safe{};
        RECT opt_btn_standard{};
        RECT opt_btn_defaults{};
        RECT opt_btn_rebuild{};
        RECT opt_btn_explorer{};
        int opt_content_h = 0;
        // debloat
        RECT deb_card{};
        RECT deb_scroll{};
        std::vector<RECT> deb_cat_card{};
        std::vector<RECT> deb_row{};
        std::vector<RECT> deb_check{};
        RECT deb_summary{};
        RECT deb_btn_safe{};
        RECT deb_btn_standard{};
        RECT deb_btn_defaults{};
        RECT deb_btn_explorer{};
        int deb_content_h = 0;
        // schedule
        RECT sched_list_card{};
        RECT sched_list{};
        RECT sched_scroll{};
        RECT sched_editor_card{};
        RECT sched_editor_scroll{};
        RECT sched_new{};
        RECT sched_name{};
        RECT sched_enabled{};
        RECT sched_freq[5]{};
        RECT sched_hour_minus{}, sched_hour_val{}, sched_hour_plus{};
        RECT sched_min_minus{}, sched_min_val{}, sched_min_plus{};
        RECT sched_days_minus{}, sched_days_val{}, sched_days_plus{};
        RECT sched_wd[7]{};
        RECT sched_delay_minus{}, sched_delay_val{}, sched_delay_plus{};
        RECT sched_idle_minus{}, sched_idle_val{}, sched_idle_plus{};
        RECT sched_skip_battery{};
        RECT sched_skip_fullscreen{};
        RECT sched_notify{};
        RECT sched_use_selection{};
        RECT sched_run_now{};
        RECT sched_open_task{};
        RECT sched_delete{};
        // startup
        RECT startup_card{};
        RECT startup_head{};
        RECT startup_body{};
        RECT startup_scroll{};
        RECT startup_detail{};
        RECT startup_btn_toggle{};
        RECT startup_btn_delete{};
        RECT startup_btn_location{};
        RECT startup_btn_reg{};
        // uninstaller
        RECT uninst_card{};
        RECT uninst_head{};
        RECT uninst_body{};
        RECT uninst_scroll{};
        RECT uninst_detail{};
        RECT uninst_detail_scroll{};
        RECT uninst_btn_uninstall{};
        RECT uninst_btn_leftovers{};
        RECT uninst_btn_remove{};
        RECT uninst_btn_back{};
        // integrations
        RECT int_seg_shell{};
        RECT int_seg_defaults{};
        RECT int_search{};
        RECT int_filter[3]{};
        RECT int_btn_restore{};
        RECT int_btn_default_windows{};
        RECT int_list_card{};
        RECT int_list_head{};
        RECT int_list_body{};
        RECT int_list_scroll{};
        std::vector<RECT> int_prog_switch{};  // indexed like int_filtered_.groups
        std::vector<RECT> int_entry_switch{}; // flattened visible entry rows
        int int_shell_content_h = 0;
        RECT int_defaults_scroll{};
        RECT int_btn_restore_defaults{};
        RECT int_btn_open_settings{};
        std::vector<RECT> int_cat_card{};   // indexed by category
        std::vector<RECT> int_cat_change{}; // indexed by category
        int int_defaults_content_h = 0;
        // exclusions
        RECT excl_input{};
        RECT excl_add{};
        RECT excl_desc{};
        RECT excl_list_card{};
        RECT excl_list{};
        RECT excl_scroll{};
        RECT excl_rule_card{};
        RECT excl_rule_list{};
        RECT excl_rule_scroll{};
        // settings (scrollable cards)
        RECT set_card{};
        RECT set_scroll{};
        RECT set_card_safety{};
        RECT set_card_cleaning{};
        RECT set_card_apps{};
        RECT set_card_db{};
        RECT set_card_update{};
        RECT set_update_btn{};
        RECT set_card_about{};
        RECT set_session_guard{};
        RECT set_recycle{};
        RECT set_backups{};
        RECT set_suppress_alerts{};
        RECT set_show_undetected{};
        RECT set_tray{};
        RECT set_autostart{};
        RECT set_shortcut_desktop{};
        RECT set_shortcut_startmenu{};
        RECT set_log_minus{};
        RECT set_log_plus{};
        RECT set_log_val{};
        RECT set_import_custom{};
        RECT set_import_winapp3{};
        RECT set_open_rules{};
        RECT set_repo_link{};
        int settings_content_h = 0;
    };

    struct UpdateMessage {
        int kind = 0; // 1 = check finished, 2 = download/install finished
        bool ok = false;
        bool installing = false;
        UpdateCheckResult info;
        std::wstring error;
    };

    struct ExpertRow {
        enum Kind { Category, Group, RuleRow } kind = Category;
        std::wstring label;
        std::wstring key;
        size_t rule_index = 0;
        int depth = 0;
    };

    // ---- window plumbing (main_window.cpp)
    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
    LRESULT handle_message(UINT msg, WPARAM wparam, LPARAM lparam);
    bool on_create(HINSTANCE instance);
    void on_destroy();
    void on_paint(HDC dc, const RECT* dirty = nullptr);
    void on_size();
    void on_dpi_changed(int new_dpi, const RECT* suggested);
    void sync_ui_scale(const RECT* suggested, bool recenter);
    void bring_to_front();
    void apply_saved_placement();
    void capture_window_placement();
    void on_theme_changed();
    void on_mouse_move(POINT pt);
    void on_lbutton_down(POINT pt);
    void on_lbutton_up(POINT pt);
    void on_mouse_wheel(int delta, POINT pt);
    void on_mouse_leave();
    void on_key_down(UINT vk);
    void on_char(wchar_t ch);
    void on_timer(UINT_PTR id);
    void on_tray_event();
    void show_tray_menu(POINT screen_pt);
    void show_tray_context_menu(POINT screen_pt);

    void rebuild_fonts();
    void update_icons();
    void relayout();
    void switch_page(int page);
    void set_status(const std::wstring& text, bool sticky = false);
    void persist_settings();
    void refresh_enabled_set();
    void rebuild_clean_lists();
    void release_page_caches(int leaving_page, int entering_page);
    void release_scan_caches();
    void draw_frame(Canvas& c);
    void draw_sidebar(Canvas& c);
    void draw_header(Canvas& c);
    void paint_segments(Canvas& c, RECT a, RECT b, bool expert);

    // generic painters used by all views
    void paint_btn(Canvas& c, RECT r, const std::wstring& label, ButtonKind kind, bool hovered,
                   bool disabled = false);
    void paint_focus_ring(Canvas& c, RECT r, int radius, COLORREF fill, COLORREF edge);
    RECT expert_chevron_rect(int row) const;
    RECT details_item_check_rect(const RECT& row, int item_h) const;
    void paint_check(Canvas& c, RECT box, bool checked, bool tri_mid = false, bool disabled = false,
                     bool hovered = false, bool pressed = false);
    void paint_check_row(Canvas& c, RECT row, RECT box, const std::wstring& label, bool checked,
                         bool disabled = false);
    int badge_width(Canvas& c, const std::wstring& text) const;
    void paint_badge(Canvas& c, int right_x, int mid_y, const std::wstring& text, COLORREF fg, COLORREF bg,
                     int* left_out = nullptr);
    void paint_risk_badge(Canvas& c, int right_x, int mid_y, const Rule& rule);
    void paint_segmented(Canvas& c, const std::vector<RECT>& pills, const std::vector<std::wstring>& labels,
                         int active_idx, POINT mouse_pt);
    void paint_button_surface(Canvas& c, RECT r, int radius, COLORREF fill, COLORREF border,
                              COLORREF bottom);
    void paint_selector_bar(Canvas& c, RECT first, RECT second, bool second_active);
    void paint_level_segments(Canvas& c, const std::vector<RECT>& pills, int active_idx, bool has_session,
                              bool enabled = true);
    void paint_empty(Canvas& c, RECT area, const std::wstring& title, const std::wstring& hint,
                     bool strong_hint = false);
    void paint_stepper(Canvas& c, RECT minus_r, RECT val_r, RECT plus_r, const std::wstring& value,
                       POINT mouse_pt, bool enabled = true);

    // ---- clean page + scan/clean engine (clean_view.cpp)
    void paint_clean(Canvas& c);
    void paint_global_level_bar(Canvas& c, bool expert);
    void paint_clean_standard(Canvas& c);
    void paint_clean_expert(Canvas& c);
    void paint_clean_footer(Canvas& c);
    void paint_clean_details(Canvas& c);
    bool mouse_clean_down(POINT pt, bool ctrl, bool shift);
    bool mouse_clean_up(POINT pt);
    bool mouse_clean_move(POINT pt);
    bool wheel_clean(int delta, POINT pt);
    bool key_clean_down(UINT vk, bool ctrl, bool shift);
    RECT std_row_rect(int flat_index) const;
    RECT expert_row_rect(int row) const;
    RECT expert_check_rect(int row) const;
    bool on_expert_click(POINT pt, bool ctrl, bool shift);
    void expert_toggle_row(int row, bool ctrl);
    void toggle_rule(size_t idx, bool on, bool ask_confirm);
    void set_rules_enabled(const std::vector<size_t>& indices, bool on, bool skip_session);
    bool confirm_session_rules(const Rule& rule, const std::wstring& title_override = L"");
    bool confirm_aggressive_rule(const Rule& rule);
    void apply_group_level(size_t group_index, CleanLevel level);
    void apply_group_level_impl(size_t group_index, CleanLevel level);
    void apply_global_level(CleanLevel level);
    int global_std_level() const;
    void start_analyze(const std::vector<size_t>& indices, const std::wstring& mode, bool clean_after);
    void start_clean();
    void cancel_clean();
    void schedule_auto_analyze();
    void recompute_effective_totals() const;
    void on_scan_update(size_t generation, long long rule_index);
    void on_clean_update();
    void finish_clean();
    void open_log_file();
    std::vector<size_t> all_enabled_available_rules() const;

    // ---- LightLink status bus (cleaner.state + refresh/analyze/boost commands)
    void publish_link_state();
    void refresh_link_boost_temp(bool force);
    void poll_link_commands();
    void refresh_link_last_clean();
    void on_link_command(const char* cmd, const char* arg);
    unsigned long long selected_scan_bytes(size_t* selected_rules = nullptr) const;
    void build_expert_rows();
    bool expert_group_checked(const std::wstring& key, size_t* on_count, size_t* total_count,
                              bool* has_session) const;

    // ---- boost page (clean_view.cpp)
    void paint_boost(Canvas& c);
    bool mouse_boost_down(POINT pt);
    std::vector<size_t> safe_boost_rules() const;
    bool safe_boost_scan_ready() const;
    unsigned long long safe_boost_bytes() const;
    // Shared one-snapshot-per-tick process list + boost caches. Getters are
    // const (paint paths), so the cached state is mutable; the tick forces a
    // fresh snapshot and a changed running-browser set invalidates the caches.
    const std::unordered_set<std::wstring>& process_snapshot() const;
    void refresh_process_snapshot();
    void invalidate_boost_cache();
    void start_boost_preview();
    void start_boost_clean();

    // ---- optimize page (optimize_view.cpp)
    void paint_optimize(Canvas& c);
    bool mouse_optimize_down(POINT pt);
    bool mouse_optimize_move(POINT pt);
    bool wheel_optimize(int delta, POINT pt);
    void optimize_load_state();
    void optimize_refresh_states();
    void optimize_toggle(size_t index);
    void optimize_apply_safe();
    void optimize_apply_standard();
    void optimize_preset_action(int level);
    void optimize_apply_tick();
    void optimize_restore_defaults();
    void optimize_rebuild_cache();
    void optimize_restart_explorer();

    // ---- debloat page (debloat_view.cpp)
    void paint_debloat(Canvas& c);
    bool mouse_debloat_down(POINT pt);
    bool mouse_debloat_move(POINT pt);
    bool wheel_debloat(int delta, POINT pt);
    void debloat_load_state();
    void debloat_refresh();
    void debloat_toggle(size_t index);
    void debloat_apply_safe();
    void debloat_apply_standard();
    void debloat_preset_action(int level);
    void debloat_apply_tick();
    void debloat_restore_defaults();
    void debloat_restart_explorer();

    // ---- schedule page (schedule_view.cpp)
    void paint_schedule(Canvas& c);
    bool mouse_schedule_down(POINT pt);
    bool mouse_schedule_move(POINT pt);
    bool wheel_schedule(int delta, POINT pt);
    bool key_schedule_down(UINT vk, bool ctrl, bool shift);
    void schedule_select(int index);
    void schedule_refresh_tasks();
    void schedule_sync_tasks(bool only_current = false);
    void schedule_commit(bool resync_task);
    void schedule_run_now();
    void schedule_new_profile();
    void schedule_delete_profile();

    // ---- startup page (startup_view.cpp)
    void startup_refresh();
    void paint_startup(Canvas& c);
    bool mouse_startup_down(POINT pt);
    bool mouse_startup_move(POINT pt);
    bool wheel_startup(int delta, POINT pt);
    void startup_toggle_selected();
    void startup_delete_selected();
    void startup_open_location();
    void startup_open_registry();

    // ---- uninstaller page (uninstall_view.cpp)
    void uninstall_refresh();
    void uninstall_filter();
    void paint_uninstall(Canvas& c);
    bool mouse_uninstall_down(POINT pt);
    bool mouse_uninstall_move(POINT pt);
    bool wheel_uninstall(int delta, POINT pt);
    bool key_uninstall_down(UINT vk, bool ctrl, bool shift);
    void uninstall_start_selected();
    void uninstall_scan_leftovers_selected();
    void uninstall_remove_selected_leftovers();
    void uninstall_back_to_details();
    void on_uninstall_task(int task_id);

    // ---- integrations page (integrations_view.cpp)
    void integrations_ensure_loaded(bool force_shell = false, bool force_defaults = false);
    void integrations_start_shell_load();
    void integrations_start_defaults_load();
    void integrations_poll();
    void integrations_rebuild_view();
    void integrations_set_filter(int filter);
    void integrations_refresh_snapshot();
    void integrations_show_section(int section);
    void integrations_toggle_entry(const std::wstring& id);
    void integrations_toggle_program(size_t group_index);
    void integrations_start_shell_set(std::vector<ShellEntry> batch, bool enable,
                                      std::wstring done_status, std::wstring fail_status);
    void integrations_reset_shell_defaults();
    void integrations_restore_shell_backup();
    void integrations_open_app_menu(AppCategory category, RECT anchor);
    void integrations_request_apply(AppCategory category, const DefaultAppCandidate& app);
    void integrations_start_apply(AppCategory category, const DefaultAppCandidate& app);
    void integrations_restore_defaults();
    void integrations_open_settings();
    void integrations_apply_snapshot(DefaultAppsSnapshot snap);
    void paint_toggle(Canvas& c, RECT r, int state, bool hovered, bool pressed, bool disabled);
    void paint_integrations(Canvas& c);
    void paint_integrations_shell(Canvas& c, RECT area);
    void paint_integrations_defaults(Canvas& c, RECT area);
    bool mouse_integrations_down(POINT pt);
    bool mouse_integrations_move(POINT pt);
    bool wheel_integrations(int delta, POINT pt);
    void integrations_wait_for_tests();

    // ---- exclusions page (exclusions_view.cpp)
    void paint_exclusions(Canvas& c);
    bool mouse_exclusions_down(POINT pt);
    bool mouse_exclusions_move(POINT pt);
    bool wheel_exclusions(int delta, POINT pt);
    bool key_exclusions_down(UINT vk, bool ctrl, bool shift);
    void exclusions_add_from_input();
    void exclusions_remove(size_t index);

    // ---- settings page (settings_view.cpp)
    void paint_settings(Canvas& c);
    bool mouse_settings_down(POINT pt);
    bool mouse_settings_move(POINT pt);
    bool wheel_settings(int delta, POINT pt);
    void settings_toggle_option(int which);
    void settings_import_rules(bool winapp3);
    void settings_open_link(const wchar_t* url);
    void settings_open_rules_folder();
    void settings_update_action();
    void settings_start_update_check();
    void settings_start_update_install();
    void settings_on_update_message(std::unique_ptr<UpdateMessage> msg);

    // ---- app options dialog (app_options.cpp)
    void open_app_options_dialog(size_t group_index);

    // ---- data
    HINSTANCE instance_ = nullptr;
    HWND hwnd_ = nullptr;
    AppModel model_;
    bool model_ok_ = false;
    Tray tray_;
    HICON icon_big_ = nullptr;
    HICON icon_small_ = nullptr;
    HICON icon_sidebar_ = nullptr; // exact pixel size for the sidebar wordmark
    bool tray_added_ = false;
    POINT tray_click_pt_{ 0, 0 };
    DWORD last_tray_dblclick_tick_ = 0;
    Theme theme_;
    UiFonts fonts_;
    int dpi_ = 96;
    int monitor_dpi_ = 96;
    HMONITOR last_monitor_ = nullptr;
    bool adjusting_window_ = false;
    int client_w_ = 0;
    int client_h_ = 0;
    bool start_minimized_ = false;
    bool silent_ = false; // --silent startup: no window, no tray until open_show
    bool created_ = false;
    bool closing_ = false;
    std::wstring create_error_;
    POINT mouse_{ -100000, -100000 };
    bool mouse_tracking_ = false;
    Layout lt_;
    std::wstring status_;
    bool status_sticky_ = false;
    bool link_ready_ = false;
    std::wstring link_last_clean_;
    long long link_boost_temp_ = 0; // cached panel "Temporary files" total (bytes)
    ULONGLONG link_boost_scan_tick_ = 0; // last boost-preview scan kick (GetTickCount64)
    ULONGLONG link_last_poll_tick_ = 0; // last LightLink command poll (throttled to 1 s)
    mutable bool process_snapshot_valid_ = false;
    mutable std::unordered_set<std::wstring> process_snapshot_;
    mutable std::unordered_set<std::wstring> process_snapshot_browsers_;
    mutable bool boost_rules_valid_ = false;
    mutable std::vector<size_t> boost_rules_cache_;
    mutable bool boost_bytes_valid_ = false;
    mutable unsigned long long boost_bytes_cache_ = 0;
    ULONGLONG link_boost_temp_tick_ = 0; // last boost-temp recompute (GetTickCount64)
    POINT last_hover_pt_{ -1, -1 };
    ULONGLONG last_hover_paint_ms_ = 0;
    bool hover_pending_ = false;

    // navigation / pages
    int page_ = PageClean;
    int nav_hover_ = -1;
    int focus_ = FocusNone;
    bool caret_on_ = true;
    UINT caret_blink_ms_ = 530;
    std::unordered_set<std::wstring> enabled_set_;

    // clean page state
    std::vector<AppGroup> std_groups_;
    struct StdRow {
        bool header = true;
        std::wstring label; // category header
        size_t group_index = 0;
    };
    std::vector<StdRow> std_flat_;
    int std_scroll_ = 0;
    int std_selected_ = -1;
    bool std_drag_scroll_ = false;
    // Clean view interaction states (shared by paint and hit-test).
    enum CleanFocusTarget {
        CleanFocusNone = 0,
        CleanFocusSegments,
        CleanFocusList,
        CleanFocusChevrons,
        CleanFocusFooter
    };
    int clean_focus_ = CleanFocusNone;
    int clean_focus_row_ = -1;
    bool clean_kbd_focus_ = false;
    bool mouse_pressed_ = false;
    int drag_start_y_ = 0;
    int drag_start_offset_ = 0;
    TextEdit search_edit_;
    std::vector<ExpertRow> expert_rows_;
    std::map<std::wstring, std::vector<size_t>> expert_key_rules_;
    std::map<std::wstring, bool> expanded_;
    int expert_scroll_ = 0;
    int expert_selected_rule_ = -1;
    bool show_items_ = false;
    int items_scroll_ = 0;
    bool expert_drag_scroll_ = false;
    std::string clean_filter_utf8_;

    ScanPool pool_;
    std::vector<RuleScanResult> scan_results_;
    std::vector<bool> scan_result_valid_;
    std::vector<size_t> scan_run_indices_;
    std::vector<bool> scan_run_seen_;
    std::vector<bool> scan_requested_;
    size_t scan_gen_ = 0;
    size_t scan_run_gen_ = 0;
    bool scanning_ = false;
    bool clean_after_scan_ = false;
    bool boost_after_scan_ = false;
    bool auto_analyze_pending_ = false;
    std::wstring active_mode_ = L"manual";
    int scan_done_count_ = 0;
    int scan_total_count_ = 0;
    // Dedupe-aware per-rule sizes: when several checked rules match the same
    // file/registry value (builtin rule + Winapp2 entry), only the first rule
    // (lowest index) owns the item so totals and clean reports never count it
    // twice.
    mutable bool totals_dirty_ = true;
    // Cached selection levels for paint (global bar + per-group rows):
    // recomputing them walks the whole rule DB with allocations per frame.
    mutable int cached_global_level_ = -2;
    mutable bool global_level_dirty_ = true;
    mutable std::vector<int> cached_group_levels_;
    mutable bool group_levels_dirty_ = true;
    mutable std::vector<unsigned long long> effective_rule_bytes_;
    mutable std::vector<size_t> effective_rule_items_;

    std::shared_ptr<CleanShared> clean_shared_;
    bool cleaning_ = false;
    CleanReport last_report_;
    std::wstring last_log_path_;
    bool show_last_report_ = false;
    std::wstring boost_status_;
    int boost_mem_before_ = 0;

    // optimize page state
    int optimize_scroll_ = 0;
    bool opt_drag_scroll_ = false;
    std::vector<bool> opt_applied_;
    std::vector<bool> opt_at_default_;
    std::vector<TuneSavedTweak> opt_saved_;
    bool opt_safe_preview_ = false;
    int opt_preset_level_ = 0; // 1 safe, 2 standard
    std::vector<size_t> opt_safe_staged_;
    bool opt_apply_active_ = false;
    int opt_apply_level_ = 0; // 1 safe, 2 standard
    std::vector<size_t> opt_apply_queue_;
    std::vector<std::wstring> opt_apply_failures_;
    size_t opt_apply_pos_ = 0;
    int opt_apply_applied_ = 0;
    int opt_apply_failed_ = 0;
    std::wstring opt_apply_current_;
    std::wstring opt_apply_last_error_;

    // debloat page state
    int debloat_scroll_ = 0;
    bool deb_drag_scroll_ = false;
    std::vector<int> deb_status_;
    std::vector<bool> deb_available_;
    std::vector<bool> deb_at_default_;
    std::vector<DebloatSavedTweak> deb_saved_;
    bool deb_safe_preview_ = false;
    int deb_preset_level_ = 0; // 1 safe, 2 standard
    std::vector<size_t> deb_safe_staged_;
    bool deb_apply_active_ = false;
    int deb_apply_level_ = 0; // 1 safe, 2 standard
    std::vector<size_t> deb_apply_queue_;
    std::vector<std::wstring> deb_apply_failures_;
    size_t deb_apply_pos_ = 0;
    int deb_apply_applied_ = 0;
    int deb_apply_failed_ = 0;
    std::wstring deb_apply_current_;
    std::wstring deb_apply_last_error_;

    // schedule page state
    int sched_selected_ = -1;
    int sched_list_scroll_ = 0;
    int sched_editor_scroll_ = 0;
    std::vector<TaskInfo> sched_tasks_;
    std::wstring sched_status_;
    bool sched_name_committed_ = false;
    TextEdit sched_name_edit_;
    int sched_focus_field_ = 0;
    bool sched_drag_scroll_ = false;

    // startup page state
    std::vector<StartupEntry> startup_entries_;
    std::wstring startup_keep_id_;
    int startup_selected_ = -1;
    int startup_scroll_ = 0;
    std::wstring startup_status_;

    // uninstaller page state
    std::vector<InstalledProgram> programs_;
    std::vector<size_t> program_view_;
    std::unordered_map<std::wstring, int> program_index_by_id_;
    std::wstring uninst_keep_id_;
    int uninst_selected_ = -1;
    int uninst_scroll_ = 0;
    TextEdit uninst_search_edit_;
    std::vector<LeftoverItem> leftovers_;
    int leftover_scroll_ = 0;
    bool uninst_show_leftovers_ = false;
    int uninst_task_stage_ = 0; // 0 idle, 1 waiting uninstaller, 2 scanning leftovers, 3 removing leftovers
    std::wstring uninst_status_;
    std::shared_ptr<UninstallShared> uninst_shared_;
    int uninst_progress_program_ = -1;

    // integrations page state
    int int_section_ = 0; // 0 = shell menu, 1 = default apps
    TextEdit int_search_edit_;
    int int_filter_ = 0; // 0 all, 1 enabled, 2 disabled
    int int_shell_scroll_ = 0;
    bool int_shell_loading_ = false;
    bool int_shell_loaded_ = false;
    bool int_shell_has_backup_ = false;
    bool int_shell_busy_ = false;
    std::wstring int_shell_live_;
    std::wstring int_shell_status_;
    std::vector<ShellEntry> int_shell_entries_;
    ShellFilterResult int_filtered_;
    std::shared_ptr<IntegrationsShellShared> int_shell_shared_;
    std::shared_ptr<IntegrationsShellJobShared> int_shell_job_;
    unsigned int int_shell_seq_ = 0;
    int int_defaults_scroll_ = 0;
    bool int_defaults_loading_ = false;
    bool int_defaults_loaded_ = false;
    bool int_defaults_busy_ = false;
    bool int_restoring_ = false;
    int int_busy_category_ = -1;
    bool int_has_prev_defaults_ = false;
    std::wstring int_defaults_status_;
    std::wstring int_live_shown_;
    int int_defaults_status_kind_ = 0;
    std::wstring int_cat_note_[kAppCategoryCount];
    int int_cat_note_kind_[kAppCategoryCount] = {};
    std::vector<CategoryState> int_categories_;
    std::shared_ptr<IntegrationsDefaultsShared> int_defaults_shared_;
    unsigned int int_defaults_seq_ = 0;
    std::shared_ptr<IntegrationsApplyShared> int_apply_shared_;
    unsigned int int_apply_seq_ = 0;

    // exclusions page state
    TextEdit excl_edit_;
    int excl_scroll_ = 0;
    int excl_rule_scroll_ = 0;

    // settings page state
    int settings_scroll_ = 0;
    enum class UpdateUiState { Idle, Checking, Available, Downloading, Installing, UpToDate, Error };
    UpdateUiState update_state_ = UpdateUiState::Idle;
    std::wstring update_status_;
    UpdateCheckResult update_info_;
};
