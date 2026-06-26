#pragma once

/// @file trace_loader.h
/// @brief Load cache access traces from files (plain text, CSV) or generate
///        synthetic traces via Zipf distribution.
///
/// Supported Formats
/// ==================
///   PLAIN_TEXT:  One key per line (string or number). Strings are hashed to uint64_t.
///   CSV:         Multi-column CSV. Extracts obj_id from a configurable column.
///
/// Pipeline
/// =========
///   File on disk → parse → std::vector<uint64_t> trace
///   All keys are normalized to uint64_t for uniform benchmark processing.

#include <cstdint>
#include <fstream>
#include <functional>   // std::hash
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

enum class TraceFormat {
    PLAIN_TEXT,     ///< One key (string or number) per line
    CSV             ///< Multi-column CSV, extract obj_id from a column
};

class TraceLoader {
public:
    /// @brief Auto-detect format from file extension and load.
    ///
    /// .csv → CSV format (obj_id from column 1)
    /// anything else → PLAIN_TEXT
    ///
    /// @param filepath  Path to trace file.
    /// @return          Vector of uint64_t keys.
    static std::vector<uint64_t> load(const std::string& filepath) {
        // Auto-detect: .csv → CSV, else → PLAIN_TEXT
        if (filepath.size() >= 4 &&
            filepath.substr(filepath.size() - 4) == ".csv") {
            return loadCSV(filepath);
        }
        return loadPlainText(filepath);
    }

    /// @brief Load with explicit format.
    static std::vector<uint64_t> load(const std::string& filepath, TraceFormat fmt) {
        switch (fmt) {
            case TraceFormat::PLAIN_TEXT: return loadPlainText(filepath);
            case TraceFormat::CSV:        return loadCSV(filepath);
            default: throw std::invalid_argument("Unknown trace format");
        }
    }

    /// @brief Load a plain-text trace: one key per line.
    ///
    /// If the line is a valid integer, it's used directly.
    /// Otherwise, the string is hashed to uint64_t via std::hash<string>.
    ///
    /// Blank lines and lines starting with '#' are skipped.
    static std::vector<uint64_t> loadPlainText(const std::string& filepath) {
        std::ifstream file(filepath);
        if (!file.is_open()) {
            throw std::runtime_error("Cannot open trace file: " + filepath);
        }

        std::vector<uint64_t> trace;
        std::string line;
        while (std::getline(file, line)) {
            // Skip blank lines and comments
            if (line.empty() || line[0] == '#') continue;

            // Trim trailing whitespace/carriage return
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) {
                line.pop_back();
            }
            if (line.empty()) continue;

            // Try to parse as integer; fall back to hash
            try {
                size_t pos = 0;
                uint64_t val = std::stoull(line, &pos);
                if (pos == line.size()) {
                    trace.push_back(val);
                    continue;
                }
            } catch (...) {
                // Not an integer — fall through to hash
            }

            trace.push_back(std::hash<std::string>{}(line));
        }

        return trace;
    }

    /// @brief Load a CSV trace, extracting obj_id from a specific column.
    ///
    /// @param filepath      Path to CSV file.
    /// @param obj_id_column Column index (0-based) containing the object ID.
    /// @param delimiter     Column separator character.
    static std::vector<uint64_t> loadCSV(
        const std::string& filepath,
        size_t obj_id_column = 1,
        char delimiter = ',')
    {
        std::ifstream file(filepath);
        if (!file.is_open()) {
            throw std::runtime_error("Cannot open CSV file: " + filepath);
        }

        std::vector<uint64_t> trace;
        std::string line;

        while (std::getline(file, line)) {
            if (line.empty() || line[0] == '#') continue;

            // Split by delimiter
            std::stringstream ss(line);
            std::string token;
            size_t col = 0;
            bool found = false;

            while (std::getline(ss, token, delimiter)) {
                if (col == obj_id_column) {
                    // Trim whitespace
                    while (!token.empty() && (token.front() == ' ' || token.front() == '\t'))
                        token.erase(token.begin());
                    while (!token.empty() && (token.back() == ' ' || token.back() == '\t' || token.back() == '\r'))
                        token.pop_back();

                    // Try integer, fall back to hash
                    try {
                        size_t pos = 0;
                        uint64_t val = std::stoull(token, &pos);
                        if (pos == token.size()) {
                            trace.push_back(val);
                            found = true;
                            break;
                        }
                    } catch (...) {}

                    trace.push_back(std::hash<std::string>{}(token));
                    found = true;
                    break;
                }
                ++col;
            }

            // Skip lines where the column wasn't found (e.g., header row too short)
            (void)found;
        }

        return trace;
    }

    /// @brief Get trace statistics for display.
    struct TraceStats {
        size_t total_accesses;    ///< Total number of requests in trace
        size_t unique_keys;       ///< Number of distinct keys
        double reuse_ratio;       ///< 1 - (unique / total), higher = more reuse
    };

    /// @brief Compute statistics for a loaded trace.
    static TraceStats computeStats(const std::vector<uint64_t>& trace) {
        std::vector<uint64_t> sorted = trace;
        std::sort(sorted.begin(), sorted.end());
        auto last = std::unique(sorted.begin(), sorted.end());
        size_t unique = static_cast<size_t>(last - sorted.begin());

        return TraceStats{
            trace.size(),
            unique,
            trace.empty() ? 0.0 : 1.0 - static_cast<double>(unique) / static_cast<double>(trace.size())
        };
    }
};
