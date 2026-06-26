/// @file main.cpp
/// @brief Interactive CLI demo for the in-memory cache system.
///
/// Showcases all features: create caches with any policy, put/get/remove,
/// hot-swap policies at runtime, view telemetry stats, and run benchmarks.
///
/// Build:
///   g++ -std=c++17 -O2 -pthread -o cache_demo src/main.cpp -I include
///
/// Usage:
///   ./cache_demo

#include "cache/cache.h"
#include "cache/cache_factory.h"
#include "cache/sharded_cache.h"
#include "cache/telemetry_collector.h"
#include "benchmark/benchmark_runner.h"

#include <iostream>
#include <sstream>
#include <string>
#include <iomanip>

// =============================================================================
// CLI observer — prints eviction events live
// =============================================================================
class CLIObserver : public ICacheObserver {
public:
    void onHit(const std::string& /*key*/) override {}
    void onMiss(const std::string& /*key*/) override {}

    void onEviction(const std::string& key) override {
        std::cout << "  [Evicted] Key '" << key << "'\n";
    }

    void onPolicySwap(const std::string& from, const std::string& to) override {
        std::cout << "  [Swap] " << from << " → " << to << "\n";
    }
};

// =============================================================================
// Helpers
// =============================================================================

void printBanner() {
    std::cout << "\n"
              << "╔══════════════════════════════════════════════════════════════╗\n"
              << "║              IN-MEMORY CACHE SYSTEM — INTERACTIVE DEMO      ║\n"
              << "║                                                              ║\n"
              << "║  Eviction Policies: LRU · LFU · ARC    Hot-Swap: Runtime     ║\n"
              << "║  Data Structures: Custom DLL + HashMap (from scratch)        ║\n"
              << "║  Thread Safety: Per-shard mutex · Sharded Cache              ║\n"
              << "╚══════════════════════════════════════════════════════════════╝\n\n";
}

void printHelp() {
    std::cout << "Commands:\n"
              << "  create <policy> <capacity>    Create cache (lru/lfu/arc)\n"
              << "  put <key> <value>             Insert key-value pair\n"
              << "  get <key>                     Retrieve value\n"
              << "  remove <key>                  Remove key\n"
              << "  contains <key>                Check if key exists\n"
              << "  swap <policy>                 Hot-swap eviction policy\n"
              << "  stats                         Show telemetry\n"
              << "  keys                          List all cached keys\n"
              << "  clear                         Clear all entries\n"
              << "  bench                         Run quick benchmark\n"
              << "  help                          Show this help\n"
              << "  quit                          Exit\n\n";
}

// =============================================================================
// Main REPL
// =============================================================================

int main() {
    printBanner();
    printHelp();

    std::unique_ptr<Cache<std::string, std::string>> cache;
    TelemetryCollector telemetry;
    CLIObserver cli_observer;
    size_t current_capacity = 0;

    std::string line;
    while (true) {
        std::cout << "> ";
        if (!std::getline(std::cin, line)) break;

        // Trim
        while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
            line.pop_back();
        if (line.empty()) continue;

        std::istringstream iss(line);
        std::string cmd;
        iss >> cmd;

        // =====================================================================
        // CREATE
        // =====================================================================
        if (cmd == "create") {
            std::string policy_str;
            size_t capacity;
            if (!(iss >> policy_str >> capacity)) {
                std::cout << "  Usage: create <lru|lfu|arc> <capacity>\n";
                continue;
            }

            PolicyType policy_type;
            try {
                policy_type = CacheFactory::fromString(policy_str);
            } catch (...) {
                std::cout << "  Unknown policy: " << policy_str
                          << ". Use lru, lfu, or arc.\n";
                continue;
            }

            if (capacity == 0) {
                std::cout << "  Capacity must be at least 1.\n";
                continue;
            }

            cache = CacheFactory::create<std::string, std::string>(
                policy_type, capacity);
            current_capacity = capacity;

            telemetry.reset();
            cache->addObserver(&telemetry);
            cache->addObserver(&cli_observer);

            std::cout << "  [OK] Created " << CacheFactory::policyName(policy_type)
                      << " cache with capacity " << capacity << "\n";
        }

        // =====================================================================
        // PUT
        // =====================================================================
        else if (cmd == "put") {
            if (!cache) {
                std::cout << "  No cache created. Use: create <policy> <capacity>\n";
                continue;
            }

            std::string key, value;
            if (!(iss >> key >> value)) {
                std::cout << "  Usage: put <key> <value>\n";
                continue;
            }

            cache->put(key, value);
            std::cout << "  [OK] " << key << " = " << value
                      << " (size: " << cache->size() << "/" << current_capacity << ")\n";
        }

        // =====================================================================
        // GET
        // =====================================================================
        else if (cmd == "get") {
            if (!cache) {
                std::cout << "  No cache created. Use: create <policy> <capacity>\n";
                continue;
            }

            std::string key;
            if (!(iss >> key)) {
                std::cout << "  Usage: get <key>\n";
                continue;
            }

            auto val = cache->get(key);
            if (val.has_value()) {
                std::cout << "  [HIT] " << key << " = " << val.value() << "\n";
            } else {
                std::cout << "  [MISS] Key '" << key << "' not found\n";
            }
        }

        // =====================================================================
        // REMOVE
        // =====================================================================
        else if (cmd == "remove") {
            if (!cache) {
                std::cout << "  No cache created.\n";
                continue;
            }

            std::string key;
            if (!(iss >> key)) {
                std::cout << "  Usage: remove <key>\n";
                continue;
            }

            if (cache->remove(key)) {
                std::cout << "  [OK] Removed '" << key
                          << "' (size: " << cache->size() << "/" << current_capacity << ")\n";
            } else {
                std::cout << "  [NOT FOUND] Key '" << key << "'\n";
            }
        }

        // =====================================================================
        // CONTAINS
        // =====================================================================
        else if (cmd == "contains") {
            if (!cache) {
                std::cout << "  No cache created.\n";
                continue;
            }

            std::string key;
            if (!(iss >> key)) {
                std::cout << "  Usage: contains <key>\n";
                continue;
            }

            std::cout << "  " << key << ": "
                      << (cache->contains(key) ? "YES" : "NO") << "\n";
        }

        // =====================================================================
        // SWAP
        // =====================================================================
        else if (cmd == "swap") {
            if (!cache) {
                std::cout << "  No cache created.\n";
                continue;
            }

            std::string policy_str;
            if (!(iss >> policy_str)) {
                std::cout << "  Usage: swap <lru|lfu|arc>\n";
                continue;
            }

            PolicyType policy_type;
            try {
                policy_type = CacheFactory::fromString(policy_str);
            } catch (...) {
                std::cout << "  Unknown policy: " << policy_str << "\n";
                continue;
            }

            std::string old_name = cache->policyName();
            size_t old_size = cache->size();

            cache->setPolicy(
                CacheFactory::createPolicy<std::string>(policy_type, current_capacity));

            std::cout << "  [OK] Swapped " << old_name << " → " << cache->policyName()
                      << " (" << old_size << " keys preserved)\n";
        }

        // =====================================================================
        // STATS
        // =====================================================================
        else if (cmd == "stats") {
            if (!cache) {
                std::cout << "  No cache created.\n";
                continue;
            }

            std::cout << "  ┌─────────────────────────────────────────────┐\n";
            std::cout << "  │ Policy: " << std::setw(5) << std::left << cache->policyName()
                      << "  │  Size: " << cache->size() << "/" << current_capacity
                      << std::setw(18) << " " << "│\n";
            std::cout << "  ├─────────────────────────────────────────────┤\n";

            std::cout << "  │ Total Hits:    " << std::setw(10) << std::right
                      << telemetry.totalHits()
                      << std::setw(19) << " " << "│\n";
            std::cout << "  │ Total Misses:  " << std::setw(10)
                      << telemetry.totalMisses()
                      << std::setw(19) << " " << "│\n";
            std::cout << "  │ Evictions:     " << std::setw(10)
                      << telemetry.evictionCount()
                      << std::setw(19) << " " << "│\n";
            std::cout << "  │ Policy Swaps:  " << std::setw(10)
                      << telemetry.swapCount()
                      << std::setw(19) << " " << "│\n";
            std::cout << "  ├─────────────────────────────────────────────┤\n";

            double cum_rate = telemetry.cumulativeHitRate() * 100;
            double roll_rate = telemetry.rollingHitRate() * 100;

            std::cout << "  │ Cumulative Hit Rate: "
                      << std::fixed << std::setprecision(2) << std::setw(7)
                      << cum_rate << "%"
                      << std::setw(15) << " " << "│\n";
            std::cout << "  │ Rolling Hit Rate:    "
                      << std::fixed << std::setprecision(2) << std::setw(7)
                      << roll_rate << "%"
                      << std::setw(15) << " " << "│\n";
            std::cout << "  │ Memory Overhead:     "
                      << std::setw(7) << cache->memoryOverhead()
                      << " bytes" << std::setw(8) << " " << "│\n";
            std::cout << "  └─────────────────────────────────────────────┘\n";
        }

        // =====================================================================
        // KEYS (list)
        // =====================================================================
        else if (cmd == "keys") {
            if (!cache) {
                std::cout << "  No cache created.\n";
                continue;
            }

            auto keys = cache->exportKeys();
            if (keys.empty()) {
                std::cout << "  (empty cache)\n";
            } else {
                std::cout << "  Cached keys (" << keys.size() << "): ";
                for (size_t i = 0; i < keys.size(); ++i) {
                    if (i > 0) std::cout << ", ";
                    std::cout << keys[i];
                }
                std::cout << "\n";
            }
        }

        // =====================================================================
        // CLEAR
        // =====================================================================
        else if (cmd == "clear") {
            if (!cache) {
                std::cout << "  No cache created.\n";
                continue;
            }

            // Recreate with same policy and capacity
            std::string policy_name = cache->policyName();
            PolicyType pt;
            if (policy_name == "LRU") pt = PolicyType::LRU;
            else if (policy_name == "LFU") pt = PolicyType::LFU;
            else pt = PolicyType::ARC;

            cache = CacheFactory::create<std::string, std::string>(pt, current_capacity);
            telemetry.reset();
            cache->addObserver(&telemetry);
            cache->addObserver(&cli_observer);

            std::cout << "  [OK] Cache cleared\n";
        }

        // =====================================================================
        // BENCH
        // =====================================================================
        else if (cmd == "bench") {
            std::cout << "  Running quick benchmark (Zipf s=0.8, 100K ops)...\n\n";

            BenchmarkConfig config;
            config.zipf_num_items = 10000;
            config.zipf_skew = 0.8;
            config.zipf_trace_length = 100000;
            config.cache_sizes = {100, 500, 1000};
            config.run_contention_benchmark = false;
            config.csv_output_file = "demo_benchmark.csv";

            BenchmarkRunner runner(config);
            runner.run();
            runner.exportCSV();
        }

        // =====================================================================
        // HELP
        // =====================================================================
        else if (cmd == "help") {
            printHelp();
        }

        // =====================================================================
        // QUIT
        // =====================================================================
        else if (cmd == "quit" || cmd == "exit" || cmd == "q") {
            std::cout << "  Goodbye!\n";
            break;
        }

        // =====================================================================
        // UNKNOWN
        // =====================================================================
        else {
            std::cout << "  Unknown command: " << cmd << ". Type 'help' for commands.\n";
        }
    }

    return 0;
}
