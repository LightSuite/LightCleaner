#include "scan_pool.h"

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "../platform/scan.h"

namespace {

// Global cap on ScanItems retained across every rule of a generation (the
// per-rule cap in scan.cpp alone allowed ~4099 rules x 200k items). Totals
// (bytes/counts) stay intact; only surplus item lists are truncated.
constexpr size_t kMaxRetainedScanItems = 250000;

} // namespace

ScanPool::ScanPool() = default;

ScanPool::~ScanPool()
{
    stop();
}

void ScanPool::start(HWND notify_hwnd, int threads)
{
    stop();
    hwnd_ = notify_hwnd;
    if (threads < 1)
        threads = 1;
    if (threads > 8)
        threads = 8;
    thread_count_ = threads;
    started_ = false; // lazy: ensure_started() spawns on first real work
}

void ScanPool::ensure_started()
{
    if (started_)
        return;
    stop_flag_.store(false);
    stopping_ = false;
    int threads = thread_count_;
    if (threads < 1) {
        threads = static_cast<int>(std::thread::hardware_concurrency());
        if (threads < 2)
            threads = 2;
        if (threads > 8)
            threads = 8;
        thread_count_ = threads;
    }
    for (int i = 0; i < threads; ++i)
        threads_.emplace_back(&ScanPool::worker_loop, this);
    started_ = true;
}

void ScanPool::store_result(size_t rule_index, RuleScanResult&& result, size_t generation)
{
    std::lock_guard<std::mutex> lock(results_mutex_);
    if (results_generation_ != generation)
        return;
    auto it = results_.find(rule_index);
    if (it != results_.end()) {
        retained_items_ -= it->second.items.size();
        results_.erase(it);
    }
    const size_t allowance = kMaxRetainedScanItems > retained_items_
                                 ? kMaxRetainedScanItems - retained_items_
                                 : 0;
    if (result.items.size() > allowance) {
        // Right-size copy releases the oversized buffer instead of keeping the
        // old capacity after resize().
        result.items = std::vector<ScanItem>(result.items.begin(),
                                             result.items.begin() + allowance);
        result.warnings.push_back(L"Item list truncated to bound retained scan results.");
    }
    retained_items_ += result.items.size();
    results_[rule_index] = std::move(result);
}

void ScanPool::clear_results()
{
    std::lock_guard<std::mutex> lock(results_mutex_);
    results_.clear();
    retained_items_ = 0;
}

void ScanPool::reclaim_idle_workers()
{
    if (!started_)
        return;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
        // Cancel any in-flight scan_rule work so joining does not block the UI
        // thread when stop-scan reclaims workers mid-run.
        stop_flag_.store(true);
    }
    cv_.notify_all();
    for (std::thread& t : threads_) {
        if (t.joinable())
            t.join();
    }
    threads_.clear();
    started_ = false;
    stopping_ = false;
    stop_flag_.store(false);
}

void ScanPool::stop()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
        stop_flag_.store(true);
        queue_.clear();
    }
    cv_.notify_all();
    for (std::thread& t : threads_) {
        if (t.joinable())
            t.join();
    }
    threads_.clear();
    hwnd_ = nullptr;
    started_ = false;
    clear_results();
}

size_t ScanPool::begin_generation(const std::vector<std::wstring>& exclusions)
{
    ensure_started();
    size_t gen = generation_.fetch_add(1) + 1;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        exclusions_ = exclusions;
        queue_.clear();
    }
    {
        std::lock_guard<std::mutex> lock(results_mutex_);
        results_.clear();
        retained_items_ = 0;
        results_generation_ = gen;
    }
    pending_.store(0);
    return gen;
}

void ScanPool::enqueue(size_t rule_index, const Rule& rule)
{
    ensure_started();
    Job job;
    job.generation = generation_.load();
    job.rule_index = rule_index;
    job.rule = rule;
    pending_.fetch_add(1);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        queue_.push_back(std::move(job));
    }
    cv_.notify_one();
}

bool ScanPool::has_result(size_t rule_index) const
{
    std::lock_guard<std::mutex> lock(results_mutex_);
    if (results_generation_ != generation_.load())
        return false;
    return results_.find(rule_index) != results_.end();
}

bool ScanPool::get_result(size_t rule_index, RuleScanResult& out) const
{
    std::lock_guard<std::mutex> lock(results_mutex_);
    if (results_generation_ != generation_.load())
        return false;
    auto it = results_.find(rule_index);
    if (it == results_.end())
        return false;
    out = it->second;
    return true;
}

bool ScanPool::take_result(size_t rule_index, RuleScanResult& out)
{
    std::lock_guard<std::mutex> lock(results_mutex_);
    if (results_generation_ != generation_.load())
        return false;
    auto it = results_.find(rule_index);
    if (it == results_.end())
        return false;
    retained_items_ -= it->second.items.size();
    out = std::move(it->second);
    results_.erase(it);
    return true;
}

void ScanPool::snapshot_results(std::vector<RuleScanResult>& out) const
{
    std::lock_guard<std::mutex> lock(results_mutex_);
    out.clear();
    if (results_generation_ != generation_.load())
        return;
    for (const auto& kv : results_)
        out.push_back(kv.second);
}

void ScanPool::set_result(size_t rule_index, const RuleScanResult& result)
{
    store_result(rule_index, RuleScanResult(result), generation_.load());
}

void ScanPool::worker_loop()
{
    for (;;) {
        Job job;
        std::vector<std::wstring> exclusions;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
            if (stopping_ && queue_.empty())
                return;
            job = std::move(queue_.front());
            queue_.pop_front();
            exclusions = exclusions_;
        }
        if (job.generation != generation_.load()) {
            pending_.fetch_sub(1);
            continue;
        }
        RuleScanResult result;
        try {
            result = scan_rule(job.rule, exclusions, &stop_flag_);
        } catch (...) {
            result = RuleScanResult{};
            result.scanned = true;
            result.ok = false;
            result.warnings.push_back(L"Scan failed unexpectedly.");
        }
        const bool current = job.generation == generation_.load();
        if (current)
            store_result(job.rule_index, std::move(result), job.generation);
        int left = pending_.fetch_sub(1) - 1;
        if (hwnd_ && current) {
            PostMessageW(hwnd_, WM_APP_SCAN, static_cast<WPARAM>(job.generation),
                         static_cast<LPARAM>(job.rule_index));
            if (left <= 0)
                PostMessageW(hwnd_, WM_APP_SCAN, static_cast<WPARAM>(job.generation), static_cast<LPARAM>(-1));
        }
    }
}
