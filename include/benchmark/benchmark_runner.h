#pragma once

/// @file benchmark_runner.h
/// @brief Orchestrates cache benchmarks: runs traces against all policies at
///        multiple cache sizes, measures hit rates, eviction counts, throughput,
///        and optionally runs multi-threaded contention benchmarks.
///
/// Execution Flow
/// ===============
///   1. Load/generate trace
///   2. For each (policy × cache_size): replay trace, collect telemetry
///   3. For each thread count: run contention benchmark (global vs sharded)
///   4. Print summary table + export CSV

#include "zipf_generator.h"
#include "trace_loader.h"
#include "../cache/cache.h"
#include "../cache/cache_factory.h"
#include "../cache/sharded_cache.h"
#include "../cache/telemetry_collector.h"

#include <chrono>
#include <cstdint>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

// =============================================================================
// Configuration
// =============================================================================

/// @brief Full benchmark configuration.
struct BenchmarkConfig {
    // --- Trace source ---
    std::string trace_file;     ///< Path to trace file (empty = use Zipf generator)

    // --- Zipf parameters (used when trace_file is empty) ---
    size_t zipf_num_items    = 100000;
    double zipf_skew         = 0.8;
    size_t zipf_trace_length = 1000000;
    uint64_t zipf_seed       = 42;

    // --- Cache sizes to test ---
    std::vector<size_t> cache_sizes = {100, 500, 1000, 5000, 10000};

    // --- Policies to benchmark ---
    std::vector<PolicyType> policies = {PolicyType::LRU, PolicyType::LFU, PolicyType::ARC};

    // --- Threading config ---
    bool run_contention_benchmark = true;
    std::vector<size_t> thread_counts = {1, 2, 4};
    size_t num_shards = 8;
    size_t contention_cache_size = 10000;

    // --- Output ---
    std::string csv_output_file = "benchmark_results.csv";
};

// =============================================================================
// Result row
// =============================================================================

/// @brief A single benchmark result row.
struct BenchmarkResult {
    std::string policy_name;
    size_t cache_size;
    std::string trace_name;
    double hit_rate;
    double miss_rate;
    uint64_t eviction_count;
    size_t memory_overhead_bytes;
    double throughput_ops_sec;
    size_t thread_count;
    std::string mode;   // "single", "global", "sharded"

    /// @brief Convert to CSV row.
    std::string toCSV() const {
        std::ostringstream oss;
        oss << policy_name << ","
            << cache_size << ","
            << trace_name << ","
            << std::fixed << std::setprecision(6) << hit_rate << ","
            << std::fixed << std::setprecision(6) << miss_rate << ","
            << eviction_count << ","
            << memory_overhead_bytes << ","
            << std::fixed << std::setprecision(0) << throughput_ops_sec << ","
            << thread_count << ","
            << mode;
        return oss.str();
    }

    /// @brief CSV header.
    static std::string csvHeader() {
        return "policy,cache_size,trace,hit_rate,miss_rate,eviction_count,"
               "memory_overhead_bytes,throughput_ops_sec,threads,mode";
    }
};

// =============================================================================
// Benchmark Runner
// =============================================================================

class BenchmarkRunner {
private:
    BenchmarkConfig config_;
    std::vector<BenchmarkResult> results_;

    /// @brief Get trace name for display/CSV.
    std::string traceName() const {
        if (!config_.trace_file.empty()) {
            // Extract filename from path
            auto pos = config_.trace_file.find_last_of("/\\");
            return (pos != std::string::npos)
                ? config_.trace_file.substr(pos + 1)
                : config_.trace_file;
        }
        std::ostringstream oss;
        oss << "zipf_" << config_.zipf_skew;
        return oss.str();
    }

    /// @brief Run a single trace against a single cache configuration.
    BenchmarkResult runSingleBenchmark(
        const std::vector<uint64_t>& trace,
        PolicyType policy_type,
        size_t cache_size)
    {
        auto cache = CacheFactory::create<uint64_t, uint64_t>(policy_type, cache_size);
        TelemetryCollector telemetry;
        cache->addObserver(&telemetry);

        auto start = std::chrono::steady_clock::now();

        for (uint64_t key : trace) {
            auto val = cache->get(key);
            if (!val.has_value()) {
                cache->put(key, key);  // Value doesn't matter for benchmarks
            }
        }

        auto end = std::chrono::steady_clock::now();
        double elapsed_sec = std::chrono::duration<double>(end - start).count();

        BenchmarkResult result;
        result.policy_name = CacheFactory::policyName(policy_type);
        result.cache_size = cache_size;
        result.trace_name = traceName();
        result.hit_rate = telemetry.cumulativeHitRate();
        result.miss_rate = 1.0 - result.hit_rate;
        result.eviction_count = telemetry.evictionCount();
        result.memory_overhead_bytes = cache->memoryOverhead();
        result.throughput_ops_sec = static_cast<double>(trace.size()) / elapsed_sec;
        result.thread_count = 1;
        result.mode = "single";

        return result;
    }

    /// @brief Run multi-threaded contention benchmark (global lock vs sharded).
    void runContentionBenchmark(
        const std::vector<uint64_t>& trace,
        PolicyType policy_type,
        size_t thread_count)
    {
        size_t cache_size = config_.contention_cache_size;

        // --- Global lock (single Cache) ---
        {
            auto cache = CacheFactory::create<uint64_t, uint64_t>(policy_type, cache_size);

            // Pre-warm the cache
            size_t warm_count = std::min(cache_size, trace.size());
            for (size_t i = 0; i < warm_count; ++i) {
                auto val = cache->get(trace[i]);
                if (!val.has_value()) cache->put(trace[i], trace[i]);
            }

            // Split trace into chunks
            size_t chunk_size = trace.size() / thread_count;

            auto start = std::chrono::steady_clock::now();

            std::vector<std::thread> threads;
            for (size_t t = 0; t < thread_count; ++t) {
                size_t begin = t * chunk_size;
                size_t end_idx = (t == thread_count - 1) ? trace.size() : begin + chunk_size;

                threads.emplace_back([&cache, &trace, begin, end_idx]() {
                    for (size_t i = begin; i < end_idx; ++i) {
                        auto val = cache->get(trace[i]);
                        if (!val.has_value()) {
                            cache->put(trace[i], trace[i]);
                        }
                    }
                });
            }
            for (auto& t : threads) t.join();

            auto end = std::chrono::steady_clock::now();
            double elapsed = std::chrono::duration<double>(end - start).count();

            BenchmarkResult result;
            result.policy_name = CacheFactory::policyName(policy_type);
            result.cache_size = cache_size;
            result.trace_name = traceName();
            result.hit_rate = 0;
            result.miss_rate = 0;
            result.eviction_count = 0;
            result.memory_overhead_bytes = cache->memoryOverhead();
            result.throughput_ops_sec = static_cast<double>(trace.size()) / elapsed;
            result.thread_count = thread_count;
            result.mode = "global";
            results_.push_back(result);
        }

        // --- Sharded ---
        {
            ShardedCache<uint64_t, uint64_t> sharded(
                cache_size, config_.num_shards,
                [policy_type](size_t cap) {
                    return CacheFactory::createPolicy<uint64_t>(policy_type, cap);
                });

            // Pre-warm
            size_t warm_count = std::min(cache_size, trace.size());
            for (size_t i = 0; i < warm_count; ++i) {
                auto val = sharded.get(trace[i]);
                if (!val.has_value()) sharded.put(trace[i], trace[i]);
            }

            size_t chunk_size = trace.size() / thread_count;

            auto start = std::chrono::steady_clock::now();

            std::vector<std::thread> threads;
            for (size_t t = 0; t < thread_count; ++t) {
                size_t begin = t * chunk_size;
                size_t end_idx = (t == thread_count - 1) ? trace.size() : begin + chunk_size;

                threads.emplace_back([&sharded, &trace, begin, end_idx]() {
                    for (size_t i = begin; i < end_idx; ++i) {
                        auto val = sharded.get(trace[i]);
                        if (!val.has_value()) {
                            sharded.put(trace[i], trace[i]);
                        }
                    }
                });
            }
            for (auto& t : threads) t.join();

            auto end = std::chrono::steady_clock::now();
            double elapsed = std::chrono::duration<double>(end - start).count();

            BenchmarkResult result;
            result.policy_name = CacheFactory::policyName(policy_type);
            result.cache_size = cache_size;
            result.trace_name = traceName();
            result.hit_rate = 0;
            result.miss_rate = 0;
            result.eviction_count = 0;
            result.memory_overhead_bytes = sharded.memoryOverhead();
            result.throughput_ops_sec = static_cast<double>(trace.size()) / elapsed;
            result.thread_count = thread_count;
            result.mode = "sharded";
            results_.push_back(result);
        }
    }

public:
    /// @brief Construct with a configuration.
    explicit BenchmarkRunner(const BenchmarkConfig& config)
        : config_(config) {}

    /// @brief Run the full benchmark suite.
    void run() {
        results_.clear();

        // ------------------------------------------------------------------
        // Step 1: Load or generate trace
        // ------------------------------------------------------------------
        std::cout << "\n╔══════════════════════════════════════════════════╗\n"
                  << "║           CACHE BENCHMARK SUITE                 ║\n"
                  << "╚══════════════════════════════════════════════════╝\n\n";

        std::vector<uint64_t> trace;
        if (!config_.trace_file.empty()) {
            std::cout << "[1/4] Loading trace from: " << config_.trace_file << "\n";
            trace = TraceLoader::load(config_.trace_file);
        } else {
            std::cout << "[1/4] Generating Zipf trace (N="
                      << config_.zipf_num_items
                      << ", skew=" << config_.zipf_skew
                      << ", length=" << config_.zipf_trace_length
                      << ")...\n";
            ZipfGenerator zipf(config_.zipf_num_items, config_.zipf_skew, config_.zipf_seed);
            trace = zipf.generateTrace(config_.zipf_trace_length);
        }

        auto stats = TraceLoader::computeStats(trace);
        std::cout << "       Trace loaded: " << stats.total_accesses << " accesses, "
                  << stats.unique_keys << " unique keys, "
                  << std::fixed << std::setprecision(1)
                  << (stats.reuse_ratio * 100) << "% reuse\n\n";

        // ------------------------------------------------------------------
        // Step 2: Single-threaded policy comparison
        // ------------------------------------------------------------------
        std::cout << "[2/4] Running single-threaded benchmarks...\n";

        for (size_t cache_size : config_.cache_sizes) {
            for (PolicyType policy : config_.policies) {
                auto result = runSingleBenchmark(trace, policy, cache_size);
                results_.push_back(result);

                std::cout << "       "
                          << std::setw(4) << result.policy_name << " | "
                          << "cap=" << std::setw(6) << cache_size << " | "
                          << "hit=" << std::fixed << std::setprecision(2)
                          << (result.hit_rate * 100) << "% | "
                          << "evictions=" << std::setw(8) << result.eviction_count << " | "
                          << std::setprecision(0) << result.throughput_ops_sec / 1000 << "K ops/s"
                          << "\n";
            }
        }

        // ------------------------------------------------------------------
        // Step 3: Multi-threaded contention benchmark
        // ------------------------------------------------------------------
        if (config_.run_contention_benchmark) {
            std::cout << "\n[3/4] Running contention benchmarks ("
                      << config_.num_shards << " shards)...\n";

            for (size_t tc : config_.thread_counts) {
                for (PolicyType policy : config_.policies) {
                    runContentionBenchmark(trace, policy, tc);

                    // Print the last two results (global + sharded)
                    auto& global = results_[results_.size() - 2];
                    auto& sharded = results_[results_.size() - 1];

                    std::cout << "       "
                              << std::setw(4) << global.policy_name << " | "
                              << "threads=" << tc << " | "
                              << "global=" << std::setprecision(0)
                              << global.throughput_ops_sec / 1000 << "K | "
                              << "sharded=" << sharded.throughput_ops_sec / 1000 << "K ops/s"
                              << "\n";
                }
            }
        } else {
            std::cout << "\n[3/4] Contention benchmark: SKIPPED\n";
        }

        // ------------------------------------------------------------------
        // Step 4: Print summary table
        // ------------------------------------------------------------------
        std::cout << "\n[4/4] Results summary:\n\n";
        printSummaryTable(std::cout);
    }

    /// @brief Export results to CSV.
    void exportCSV() const {
        std::string path = config_.csv_output_file;
        std::ofstream file(path);
        if (!file.is_open()) {
            std::cerr << "Warning: Cannot write CSV to " << path << "\n";
            return;
        }

        file << BenchmarkResult::csvHeader() << "\n";
        for (const auto& r : results_) {
            file << r.toCSV() << "\n";
        }

        std::cout << "\nResults exported to: " << path << "\n";
    }

    /// @brief Print a formatted summary table.
    void printSummaryTable(std::ostream& out) const {
        // Header
        out << "┌────────┬────────────┬──────────┬────────────┬─────────────┬────────────┬────────┬─────────┐\n"
            << "│ Policy │ Cache Size │ Hit Rate │ Evictions  │ Memory (KB) │   Ops/sec  │ Threads│  Mode   │\n"
            << "├────────┼────────────┼──────────┼────────────┼─────────────┼────────────┼────────┼─────────┤\n";

        for (const auto& r : results_) {
            out << "│ " << std::setw(6) << std::left << r.policy_name << " │ "
                << std::setw(10) << std::right << r.cache_size << " │ ";

            if (r.mode == "single") {
                out << std::setw(7) << std::fixed << std::setprecision(2)
                    << (r.hit_rate * 100) << "% │ "
                    << std::setw(10) << r.eviction_count << " │ "
                    << std::setw(11) << std::setprecision(1)
                    << (static_cast<double>(r.memory_overhead_bytes) / 1024.0) << " │ ";
            } else {
                out << std::setw(8) << "—" << " │ "
                    << std::setw(10) << "—" << " │ "
                    << std::setw(11) << "—" << " │ ";
            }

            // Throughput
            double kops = r.throughput_ops_sec / 1000.0;
            if (kops >= 1000.0) {
                out << std::setw(9) << std::setprecision(1) << (kops / 1000.0) << "M" << " │ ";
            } else {
                out << std::setw(9) << std::setprecision(0) << kops << "K" << " │ ";
            }

            out << std::setw(6) << r.thread_count << " │ "
                << std::setw(7) << std::left << r.mode << std::right << " │\n";
        }

        out << "└────────┴────────────┴──────────┴────────────┴─────────────┴────────────┴────────┴─────────┘\n";
    }

    /// @brief Get all results.
    const std::vector<BenchmarkResult>& results() const { return results_; }
};
