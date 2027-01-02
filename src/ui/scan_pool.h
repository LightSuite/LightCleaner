#pragma once

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "../core/rule.h"
#include "../core/scan_types.h"

// Posted to the notify window whenever a rule scan finishes (wparam =
// generation, lparam = rule index) and once more when the queue becomes empty.
constexpr UINT WM_APP_SCAN = WM_APP + 40;

// Worker pool that scans rules through platform scan_rule() without blocking
// the UI thread. Results are stored per generation so a cancelled or stale
// analysis can never leak into a newer one.
class ScanPool {
public:
    ScanPool();
    ~ScanPool();

    // Records the notify window / thread count only; workers spawn lazily on
    // the first begin_generation()/enqueue() so an idle app holds no threads.
    void start(HWND notify_hwnd, int threads);
    void stop();
    // Drops retained per-rule results/items (keeps the notify window).
    void clear_results();
    // Joins idle workers after a completed scan while keeping hwnd_/config so
    // the next scan can respawn them lazily.
    void reclaim_idle_workers();

    // Starts a new generation: clears previous results and applies exclusions.
    size_t begin_generation(const std::vector<std::wstring>& exclusions);
    void enqueue(size_t rule_index, const Rule& rule);

    size_t generation() const { return generation_.load(); }
    int pending() const { return pending_.load(); }
    // True when the rule has a finished result in the current generation.
    bool has_result(size_t rule_index) const;
    // Copies the result for a rule in the current generation.
    bool get_result(size_t rule_index, RuleScanResult& out) const;
    // Moves the result out of the pool and drops the stored entry, so the UI
    // owns the only copy after delivery.
    bool take_result(size_t rule_index, RuleScanResult& out);
    // Copies all finished results of the current generation (index -> result).
    void snapshot_results(std::vector<RuleScanResult>& out) const;
    // Replaces one rule result (per-item selection from the details pane).
    void set_result(size_t rule_index, const RuleScanResult& result);

private:
    struct Job {
        size_t generation = 0;
        size_t rule_index = 0;
        Rule rule;
    };

    void worker_loop();
    void ensure_started();
    // Stores a result under results_mutex_, truncating its item list when the
    // global retained-items cap would be exceeded (bytes/counts are kept).
    void store_result(size_t rule_index, RuleScanResult&& result, size_t generation);

    HWND hwnd_ = nullptr;
    int thread_count_ = 0;
    bool started_ = false;
    std::vector<std::thread> threads_;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<Job> queue_;
    bool stopping_ = false;
    std::atomic<bool> stop_flag_{false};
    std::atomic<size_t> generation_{0};
    std::atomic<int> pending_{0};
    std::vector<std::wstring> exclusions_;

    mutable std::mutex results_mutex_;
    size_t results_generation_ = 0;
    size_t retained_items_ = 0; // sum of items.size() over results_ (bounded)
    std::map<size_t, RuleScanResult> results_;
};
