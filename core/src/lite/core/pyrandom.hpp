// Python's random.Random (the Mersenne Twister, seeded and drawn exactly as CPython does it), so the speech
// planner makes the same random choices as Standard's for the same seed, and can be checked against it.
#pragma once

#include <cstdint>

namespace lite::core {

class PyRandom {
public:
    explicit PyRandom(uint64_t seed = 0) { seed_with(seed); }

    // As random.Random(seed): the seed's 32-bit words, least significant first, through init_by_array.
    void seed_with(uint64_t seed) {
        uint32_t key[2] = {static_cast<uint32_t>(seed), static_cast<uint32_t>(seed >> 32)};
        init_by_array(key, key[1] ? 2 : 1);
    }

    // As random.random(): 53 random bits, from 0 up to (not including) 1.
    double random() {
        uint32_t a = next() >> 5, b = next() >> 6;
        return (a * 67108864.0 + b) * (1.0 / 9007199254740992.0);
    }

    uint32_t next() {
        if (index_ >= N) twist();
        uint32_t y = mt_[index_++];
        y ^= y >> 11;
        y ^= (y << 7) & 0x9d2c5680u;
        y ^= (y << 15) & 0xefc60000u;
        y ^= y >> 18;
        return y;
    }

private:
    static constexpr int N = 624, M = 397;
    uint32_t mt_[N];
    int index_ = N;

    void init_genrand(uint32_t s) {
        mt_[0] = s;
        for (int i = 1; i < N; ++i) mt_[i] = 1812433253u * (mt_[i - 1] ^ (mt_[i - 1] >> 30)) + static_cast<uint32_t>(i);
        index_ = N;
    }

    void init_by_array(const uint32_t* key, int length) {
        init_genrand(19650218u);
        int i = 1, j = 0;
        for (int k = N > length ? N : length; k; --k) {
            mt_[i] = (mt_[i] ^ ((mt_[i - 1] ^ (mt_[i - 1] >> 30)) * 1664525u)) + key[j] + static_cast<uint32_t>(j);
            ++i;
            ++j;
            if (i >= N) {
                mt_[0] = mt_[N - 1];
                i = 1;
            }
            if (j >= length) j = 0;
        }
        for (int k = N - 1; k; --k) {
            mt_[i] = (mt_[i] ^ ((mt_[i - 1] ^ (mt_[i - 1] >> 30)) * 1566083941u)) - static_cast<uint32_t>(i);
            ++i;
            if (i >= N) {
                mt_[0] = mt_[N - 1];
                i = 1;
            }
        }
        mt_[0] = 0x80000000u;
        index_ = N;
    }

    void twist() {
        for (int i = 0; i < N; ++i) {
            uint32_t y = (mt_[i] & 0x80000000u) | (mt_[(i + 1) % N] & 0x7fffffffu);
            mt_[i] = mt_[(i + M) % N] ^ (y >> 1) ^ ((y & 1u) ? 0x9908b0dfu : 0u);
        }
        index_ = 0;
    }
};

}  // namespace lite::core
