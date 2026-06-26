#pragma once

#include <atomic>
#include <array>
#include <chrono>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>

#include "cache_observer.h"

/// @brief Concrete cache observer that collects telemetry metrics.
///
/// Thread-safe counters (std::atomic) track hits, misses, evictions,
/// and policy swaps.  A fixed-size rolling window of the last
/// WINDOW_SIZE operations is maintained with a running hit counter
/// so that rollingHitRate() is O(1).
///
/// @note This class is designed for single-writer / multi-reader use.
///       The rolling-window bookkeeping (window_, window_pos_,
///       window_hits_) is NOT itself atomic; it is expected to be
///       called from within the cache's own mutex-protected path.
///       The atomic counters are safe for concurrent reads (e.g. a
///       monitoring thread calling cumulativeHitRate()).
class TelemetryCollector final : public ICacheObserver {
public:
    /// Rolling-window size for the hit-rate calculation.
    static constexpr size_t WINDOW_SIZE = 1000;

    /// @brief Construct a TelemetryCollector with all counters at zero.
    TelemetryCollector()
        : total_hits_{0}
        , total_misses_{0}
        , eviction_count_{0}
        , swap_count_{0}
        , ops_count_{0}
        , window_pos_{0}
        , window_hits_{0}
        , start_time_{std::chrono::steady_clock::now()}
    {
        window_.fill(false);
    }

    // ── ICacheObserver overrides ────────────────────────────────

    /// @brief Record a cache hit.
    /// @param key  String representation of the key (unused beyond
    ///             future extension points such as per-key tracking).
    void onHit(const std::string& /*key*/) override {
        total_hits_.fetch_add(1, std::memory_order_relaxed);
        recordWindowOp(true);
    }

    /// @brief Record a cache miss.
    void onMiss(const std::string& /*key*/) override {
        total_misses_.fetch_add(1, std::memory_order_relaxed);
        recordWindowOp(false);
    }

    /// @brief Record an eviction event.
    void onEviction(const std::string& /*key*/) override {
        eviction_count_.fetch_add(1, std::memory_order_relaxed);
    }

    /// @brief Record a policy hot-swap event.
    void onPolicySwap(const std::string& /*from*/,
                      const std::string& /*to*/) override {
        swap_count_.fetch_add(1, std::memory_order_relaxed);
    }

    // ── Metric accessors ───────────────────────────────────────

    /// @brief Cumulative hit rate over the entire lifetime.
    /// @return hits / (hits + misses), or 0.0 when no operations
    ///         have been recorded.
    double cumulativeHitRate() const {
        const uint64_t h = total_hits_.load(std::memory_order_relaxed);
        const uint64_t m = total_misses_.load(std::memory_order_relaxed);
        const uint64_t total = h + m;
        if (total == 0) return 0.0;
        return static_cast<double>(h) / static_cast<double>(total);
    }

    /// @brief Rolling hit rate over the last WINDOW_SIZE operations.
    /// @return window_hits_ / min(ops_count_, WINDOW_SIZE), or 0.0
    ///         when no operations have been recorded.
    double rollingHitRate() const {
        const uint64_t ops = ops_count_;
        if (ops == 0) return 0.0;
        const uint64_t denom = (ops < WINDOW_SIZE) ? ops : WINDOW_SIZE;
        return static_cast<double>(window_hits_) /
               static_cast<double>(denom);
    }

    /// @brief Operations-per-second since construction (or last reset).
    /// @return (hits + misses) / elapsed_seconds, or 0.0 when elapsed
    ///         time is zero.
    double throughput() const {
        const uint64_t total_ops =
            total_hits_.load(std::memory_order_relaxed) +
            total_misses_.load(std::memory_order_relaxed);
        const auto now = std::chrono::steady_clock::now();
        const std::chrono::duration<double> elapsed = now - start_time_;
        if (elapsed.count() <= 0.0) return 0.0;
        return static_cast<double>(total_ops) / elapsed.count();
    }

    /// @brief Total number of cache hits recorded.
    uint64_t totalHits() const {
        return total_hits_.load(std::memory_order_relaxed);
    }

    /// @brief Total number of cache misses recorded.
    uint64_t totalMisses() const {
        return total_misses_.load(std::memory_order_relaxed);
    }

    /// @brief Total number of eviction events recorded.
    uint64_t evictionCount() const {
        return eviction_count_.load(std::memory_order_relaxed);
    }

    /// @brief Total number of policy-swap events recorded.
    uint64_t swapCount() const {
        return swap_count_.load(std::memory_order_relaxed);
    }

    // ── Utilities ──────────────────────────────────────────────

    /// @brief Reset all counters and restart the throughput timer.
    void reset() {
        total_hits_.store(0, std::memory_order_relaxed);
        total_misses_.store(0, std::memory_order_relaxed);
        eviction_count_.store(0, std::memory_order_relaxed);
        swap_count_.store(0, std::memory_order_relaxed);
        ops_count_   = 0;
        window_pos_  = 0;
        window_hits_ = 0;
        window_.fill(false);
        start_time_ = std::chrono::steady_clock::now();
    }

    /// @brief Produce a single CSV row of the current metrics.
    /// @param policy_name  Current eviction-policy name (e.g. "LRU").
    /// @param cache_size   Current capacity of the cache.
    /// @return Comma-separated string (no trailing newline):
    ///         policy_name, cache_size, hits, misses, evictions,
    ///         swaps, cumulative_hit_rate, rolling_hit_rate, throughput
    std::string toCSV(const std::string& policy_name,
                      size_t cache_size) const {
        std::ostringstream oss;
        oss << policy_name << ","
            << cache_size  << ","
            << totalHits() << ","
            << totalMisses() << ","
            << evictionCount() << ","
            << swapCount() << ","
            << std::fixed << std::setprecision(4)
            << cumulativeHitRate() << ","
            << rollingHitRate() << ","
            << std::setprecision(2)
            << throughput();
        return oss.str();
    }

    /// @brief Print a human-readable summary to the given stream.
    /// @param out  Output stream (e.g. std::cout).
    void printSummary(std::ostream& out) const {
        out << "=== Cache Telemetry Summary ===\n"
            << "  Total Hits    : " << totalHits()     << "\n"
            << "  Total Misses  : " << totalMisses()   << "\n"
            << "  Evictions     : " << evictionCount()  << "\n"
            << "  Policy Swaps  : " << swapCount()      << "\n"
            << std::fixed << std::setprecision(4)
            << "  Cumulative HR : " << cumulativeHitRate() << "\n"
            << "  Rolling HR    : " << rollingHitRate()    << "\n"
            << std::setprecision(2)
            << "  Throughput    : " << throughput() << " ops/s\n"
            << "===============================\n";
    }

private:
    /// @brief Record a single hit/miss into the rolling window.
    ///
    /// When the window is full (ops_count_ >= WINDOW_SIZE) we
    /// subtract the departing value before overwriting it with the
    /// incoming one, keeping window_hits_ accurate in O(1).
    void recordWindowOp(bool is_hit) {
        if (ops_count_ >= WINDOW_SIZE) {
            // Subtract the value that is about to be evicted from
            // the circular buffer.
            if (window_[window_pos_]) {
                --window_hits_;
            }
        }
        // Write the new value and update the running counter.
        window_[window_pos_] = is_hit;
        if (is_hit) {
            ++window_hits_;
        }
        // Advance the circular-buffer position.
        window_pos_ = (window_pos_ + 1) % WINDOW_SIZE;
        ++ops_count_;
    }

    // ── Data members ───────────────────────────────────────────

    /// Atomic lifetime counters — safe for concurrent reads.
    std::atomic<uint64_t> total_hits_;
    std::atomic<uint64_t> total_misses_;
    std::atomic<uint64_t> eviction_count_;
    std::atomic<uint64_t> swap_count_;

    /// Rolling-window bookkeeping (single-writer).
    uint64_t                        ops_count_;
    size_t                          window_pos_;
    uint64_t                        window_hits_;
    std::array<bool, WINDOW_SIZE>   window_;

    /// Throughput timer baseline.
    std::chrono::steady_clock::time_point start_time_;
};
