#pragma once

/// @file zipf_generator.h
/// @brief Zipf (power-law) distribution generator for realistic cache workloads.
///
/// Real-world access patterns follow Zipf: a few items are hot (accessed very
/// frequently), most items are cold (accessed rarely). This generator produces
/// synthetic traces with configurable skew for benchmarking cache policies.
///
/// Math
/// =====
///   P(rank r) = (1/r^s) / H_{N,s}
///   where H_{N,s} = Σ_{i=1}^{N} 1/i^s  (generalized harmonic number)
///
///   s=0.0 → uniform, s=0.7 → moderate (web traffic), s=1.0 → heavy, s=1.5 → extreme
///
/// Algorithm
/// ==========
///   1. Precompute CDF: cdf_[r] = Σ_{i=1}^{r} P(i)
///   2. next(): draw u ~ Uniform(0,1), binary search CDF for rank → O(log N)

#include <algorithm>  // std::lower_bound
#include <cmath>      // std::pow
#include <cstdint>
#include <random>
#include <vector>

class ZipfGenerator {
private:
    size_t num_items_;          ///< N — number of distinct keys (ranks 0..N-1)
    double skew_;               ///< s — Zipf exponent
    std::mt19937_64 rng_;       ///< Mersenne Twister PRNG
    std::uniform_real_distribution<double> dist_{0.0, 1.0};

    /// Precomputed CDF table. cdf_[r] = P(rank ≤ r+1).
    std::vector<double> cdf_;

    /// @brief Build the CDF table — called once at construction, O(N).
    void precompute() {
        cdf_.resize(num_items_);

        // Compute generalized harmonic number H_{N,s}
        double harmonic = 0.0;
        for (size_t i = 1; i <= num_items_; ++i) {
            harmonic += 1.0 / std::pow(static_cast<double>(i), skew_);
        }

        // Build CDF
        double cumulative = 0.0;
        for (size_t i = 0; i < num_items_; ++i) {
            cumulative += (1.0 / std::pow(static_cast<double>(i + 1), skew_)) / harmonic;
            cdf_[i] = cumulative;
        }
        // Fix floating-point: ensure last entry is exactly 1.0
        cdf_[num_items_ - 1] = 1.0;
    }

public:
    /// @brief Construct a Zipf generator.
    ///
    /// @param num_items  N — number of distinct keys (output range: 0..N-1).
    /// @param skew       s — Zipf exponent. 0=uniform, 0.7=web, 1.0=heavy.
    /// @param seed       PRNG seed for reproducibility.
    ZipfGenerator(size_t num_items, double skew, uint64_t seed = 42)
        : num_items_(num_items), skew_(skew), rng_(seed)
    {
        if (num_items_ == 0) {
            throw std::invalid_argument("ZipfGenerator requires at least 1 item");
        }
        precompute();
    }

    /// @brief Generate a single Zipf-distributed key — O(log N).
    ///
    /// Uses inverse transform sampling: draw u ~ U(0,1), binary search CDF.
    /// @return  A key in the range [0, num_items).
    uint64_t next() {
        double u = dist_(rng_);
        // Binary search for the first index where cdf_[index] >= u
        auto it = std::lower_bound(cdf_.begin(), cdf_.end(), u);
        return static_cast<uint64_t>(it - cdf_.begin());
    }

    /// @brief Generate a trace of n Zipf-distributed accesses.
    /// @param n  Number of accesses to generate.
    /// @return   Vector of keys in [0, num_items).
    std::vector<uint64_t> generateTrace(size_t n) {
        std::vector<uint64_t> trace;
        trace.reserve(n);
        for (size_t i = 0; i < n; ++i) {
            trace.push_back(next());
        }
        return trace;
    }

    // Accessors
    size_t numItems() const { return num_items_; }
    double skew() const { return skew_; }
};
