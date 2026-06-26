/// @file main.cpp (benchmark)
/// @brief Benchmark executable — runs the full cache benchmark suite.
///
/// Usage:
///   ./benchmark                           # Default: Zipf(N=100000, s=0.8, 1M ops)
///   ./benchmark --trace data/trace.txt    # Load trace from file
///   ./benchmark --skew 1.0 --length 500000
///   ./benchmark --no-contention           # Skip multi-threaded benchmarks
///   ./benchmark --csv results.csv         # Custom CSV output path

#include "benchmark/benchmark_runner.h"

#include <cstring>
#include <iostream>
#include <string>
#include <vector>

void printUsage(const char* prog) {
    std::cout << "Usage: " << prog << " [options]\n\n"
              << "Options:\n"
              << "  --trace <file>       Load trace from file (plain text or CSV)\n"
              << "  --skew <s>           Zipf skew parameter (default: 0.8)\n"
              << "  --items <N>          Zipf distinct items (default: 100000)\n"
              << "  --length <L>         Zipf trace length (default: 1000000)\n"
              << "  --sizes <s1,s2,...>  Cache sizes to test (default: 100,500,1000,5000,10000)\n"
              << "  --shards <N>         Number of shards (default: 8)\n"
              << "  --csv <file>         CSV output file (default: benchmark_results.csv)\n"
              << "  --no-contention      Skip multi-threaded contention benchmarks\n"
              << "  --help               Show this help\n";
}

std::vector<size_t> parseSizes(const std::string& str) {
    std::vector<size_t> sizes;
    std::stringstream ss(str);
    std::string token;
    while (std::getline(ss, token, ',')) {
        sizes.push_back(std::stoull(token));
    }
    return sizes;
}

int main(int argc, char* argv[]) {
    BenchmarkConfig config;

    // Parse command-line arguments
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];

        if (arg == "--help" || arg == "-h") {
            printUsage(argv[0]);
            return 0;
        } else if (arg == "--trace" && i + 1 < argc) {
            config.trace_file = argv[++i];
        } else if (arg == "--skew" && i + 1 < argc) {
            config.zipf_skew = std::stod(argv[++i]);
        } else if (arg == "--items" && i + 1 < argc) {
            config.zipf_num_items = std::stoull(argv[++i]);
        } else if (arg == "--length" && i + 1 < argc) {
            config.zipf_trace_length = std::stoull(argv[++i]);
        } else if (arg == "--sizes" && i + 1 < argc) {
            config.cache_sizes = parseSizes(argv[++i]);
        } else if (arg == "--shards" && i + 1 < argc) {
            config.num_shards = std::stoull(argv[++i]);
        } else if (arg == "--csv" && i + 1 < argc) {
            config.csv_output_file = argv[++i];
        } else if (arg == "--no-contention") {
            config.run_contention_benchmark = false;
        } else {
            std::cerr << "Unknown option: " << arg << "\n";
            printUsage(argv[0]);
            return 1;
        }
    }

    // Run benchmarks
    BenchmarkRunner runner(config);
    runner.run();
    runner.exportCSV();

    return 0;
}
