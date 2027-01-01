#pragma once

// Pure policy/state helpers for restarting the Windows shell gracefully first
// (WM_CLOSE to the tray window), escalating to TerminateProcess only after the
// graceful wait when allowed, and always attempting relaunch. Win32-free.

struct ExplorerRestartPlan {
    bool allow_restart = true;
    int graceful_wait_ms = 3000;
    int force_wait_ms = 3000;
    bool fallback_to_terminate = true;
    bool always_relaunch = true;
};

inline ExplorerRestartPlan explorer_restart_plan(bool dev_mode)
{
    ExplorerRestartPlan plan;
    if (dev_mode) {
        plan.allow_restart = false;
        plan.fallback_to_terminate = false;
        plan.always_relaunch = false;
    }
    return plan;
}

enum class ExplorerCloseAction {
    None,           // no processes left (or force not allowed)
    Wait,           // graceful wait still in progress
    ForceTerminate, // graceful wait elapsed and processes remain
};

inline ExplorerCloseAction decide_explorer_close_action(bool still_running,
                                                        bool graceful_wait_elapsed,
                                                        bool allow_force)
{
    if (!still_running)
        return ExplorerCloseAction::None;
    if (!graceful_wait_elapsed)
        return ExplorerCloseAction::Wait;
    return allow_force ? ExplorerCloseAction::ForceTerminate : ExplorerCloseAction::None;
}
