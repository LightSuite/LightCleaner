#include "scan_pool.h"

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "../platform/scan.h"

ScanPool::ScanPool() = default;

ScanPool::~ScanPool()
{
    stop();
}

void ScanPool::start(HWND notify_hwnd, int threads)
{
    stop();
    hwnd_ = notify_hwnd;
    stop_flag_.store(false);
    stopping_ = false;
    if (threads < 1)
        threads = 1;
    if (threads > 8)
        threads = 8;
    for (int i = 0; i < threads; ++i)
        threads_.emplace_back(&ScanPool::worker_loop, this);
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
}

size_t ScanPool::begin_generation(const std::vector<std::wstring>& exclusions)
{
    size_t gen = generation_.fetch_add(1) + 1;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        exclusions_ = exclusions;
        queue_.clear();
    }
    {
        std::lock_guard<std::mutex> lock(results_mutex_);
        results_.clear();
        results_generation_ = gen;
    }
    pending_.store(0);
    return gen;
}

void ScanPool::enqueue(size_t rule_index, const Rule& rule)
{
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
    std::lock_guard<std::mutex> lock(results_mutex_);
    if (results_generation_ != generation_.load())
        return;
    results_[rule_index] = result;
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
        if (current) {
            std::lock_guard<std::mutex> lock(results_mutex_);
            if (results_generation_ == job.generation)
                results_[job.rule_index] = std::move(result);
        }
        int left = pending_.fetch_sub(1) - 1;
        if (hwnd_ && current) {
            PostMessageW(hwnd_, WM_APP_SCAN, static_cast<WPARAM>(job.generation),
                         static_cast<LPARAM>(job.rule_index));
            if (left <= 0)
                PostMessageW(hwnd_, WM_APP_SCAN, static_cast<WPARAM>(job.generation), static_cast<LPARAM>(-1));
        }
    }
}
