// Unpacks "deflate" data piece by piece
#pragma once
#include "pe.hpp"
#include <array>
#include <functional>
#include <memory>

class Inflate {
  public:
    // SOURCE puts up to N bytes of packed data at a place and returns how many, 0 at the end
    explicit Inflate(std::function<size_t(u8 *, size_t)> source);
    ~Inflate();
    // Up to N unpacked bytes. Fewer mean the end or damaged data.
    size_t read(u8 *to, size_t n);
    bool damaged() const { return failed; }
    // after the end: how many bytes of the last piece of packed data were not used
    size_t unused() const { return have - used + size_t(count / 8); }

  private:
    struct State;
    std::function<size_t(u8 *, size_t)> next;
    std::unique_ptr<State> state;
    vector<u8> window, in;
    size_t have = 0, used = 0;
    u64 hold = 0, total = 0;
    int count = 0, kind = 0;
    u32 copy = 0, distance = 0, left = 0;
    bool last = false, inBlock = false, failed = false;

    bool fill();
    bool header();
    u32 bits(int n);
    template <class C> int symbolOf(const C &c);
};

// The checksum of .zip and .gz files, CRC-32
u32 checksum(u32 sum, const u8 *bytes, size_t n);
