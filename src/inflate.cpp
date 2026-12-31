// The method "deflate" of RFC 1951, as .zip and .gz files use it
#include "inflate.hpp"
#include <algorithm>

// A code by its lengths: how many codes each length has, and the symbols in order
struct Codes {
    static constexpr int quick = 10;
    u16 count[16]{}, symbol[288]{};
    u16 table[1 << quick]{}; // by the next bits: symbol * 16 + length, 0 for longer codes
    // false when the lengths fit no code
    bool set(const u8 *lengths, int n) {
        std::fill(count, count + 16, u16(0));
        for (int k = 0; k < n; k++)
            count[lengths[k]]++;
        int left = 1;
        u16 place[16]{};
        for (int k = 1; k < 16; k++) {
            left = left * 2 - count[k];
            if (left < 0)
                return false;
            place[k] = k > 1 ? u16(place[k - 1] + count[k - 1]) : u16(0);
        }
        for (int k = 0; k < n; k++)
            if (lengths[k])
                symbol[place[lengths[k]]++] = u16(k);
        std::fill(table, table + (1 << quick), u16(0));
        for (int k = 1, code = 0, at = 0; k <= quick; k++, code <<= 1)
            for (int j = 0; j < count[k]; j++, code++, at++) {
                u32 turned = 0; // the first bit of a code is the lowest one in the data
                for (int b = 0; b < k; b++)
                    turned |= (code >> b & 1u) << (k - 1 - b);
                for (u32 t = turned; t < 1 << quick; t += 1u << k)
                    table[t] = u16(symbol[at] << 4 | k);
            }
        return left == 0 || count[0] + count[1] == n; // a single code of one bit may leave room
    }
};

struct Inflate::State {
    Codes literals, distances;
};

Inflate::Inflate(std::function<size_t(u8 *, size_t)> source)
    : next(std::move(source)), state(std::make_unique<State>()), window(32768), in(65536) {}

Inflate::~Inflate() = default;

bool Inflate::fill() {
    have = next(in.data(), in.size());
    used = 0;
    return have > 0;
}

// N bits, the lowest first; past the end of the data FAILED is set and the bits are 0
u32 Inflate::bits(int n) {
    while (count < n) {
        if (used == have && !fill()) {
            failed = true;
            return 0;
        }
        hold |= u64(in[used++]) << count;
        count += 8;
    }
    const u32 v = u32(hold & ((u64(1) << n) - 1));
    hold >>= n;
    count -= n;
    return v;
}

template <class C> int Inflate::symbolOf(const C &c) {
    while (count < 15 && (used < have || fill())) {
        hold |= u64(in[used++]) << count;
        count += 8;
    }
    if (const u16 t = c.table[hold & ((1 << C::quick) - 1)]; t && (t & 15) <= count) {
        hold >>= t & 15;
        count -= t & 15;
        return t >> 4;
    }
    int code = 0, start = 0, index = 0;
    for (int k = 1; k < 16; k++) {
        code |= int(bits(1));
        const int n = c.count[k];
        if (code - n < start)
            return c.symbol[index + (code - start)];
        index += n;
        start = (start + n) << 1;
        code <<= 1;
    }
    return -1;
}

bool Inflate::header() {
    static const u8 order[] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    last = bits(1);
    kind = int(bits(2));
    if (kind == 0) {
        hold >>= count & 7;
        count -= count & 7;
        const u32 n = bits(16), check = bits(16);
        left = n;
        return !failed && n == (~check & 0xffff);
    }
    u8 lengths[320]{};
    if (kind == 1) {
        for (int k = 0; k < 288; k++)
            lengths[k] = k < 144 ? 8 : k < 256 ? 9 : k < 280 ? 7 : 8;
        state->literals.set(lengths, 288);
        std::fill(lengths, lengths + 30, u8(5));
        state->distances.set(lengths, 30);
        return !failed;
    }
    if (kind == 3)
        return false;
    const int literals = int(bits(5)) + 257, distances = int(bits(5)) + 1, codes = int(bits(4)) + 4;
    if (literals > 286 || distances > 30)
        return false;
    for (int k = 0; k < codes; k++)
        lengths[order[k]] = u8(bits(3));
    Codes c;
    if (!c.set(lengths, 19) || c.count[0] > 17)
        return false;
    std::fill(lengths, lengths + 19, u8(0));
    for (int k = 0; k < literals + distances && !failed;) {
        const int s = symbolOf(c);
        if (s < 0)
            return false;
        if (s < 16) {
            lengths[k++] = u8(s);
            continue;
        }
        if (s == 16 && !k)
            return false;
        const u8 value = s == 16 ? lengths[k - 1] : u8(0);
        int times = s == 16 ? 3 + int(bits(2)) : s == 17 ? 3 + int(bits(3)) : 11 + int(bits(7));
        if (k + times > literals + distances)
            return false;
        while (times--)
            lengths[k++] = value;
    }
    return !failed && lengths[256] && state->literals.set(lengths, literals) &&
           state->distances.set(lengths + literals, distances);
}

size_t Inflate::read(u8 *to, size_t n) {
    static const u16 base[] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                               31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const u8 extra[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                               2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const u16 far[] = {1,    2,    3,    4,    5,    7,    9,    13,    17,    25,
                              33,   49,   65,   97,   129,  193,  257,  385,   513,   769,
                              1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    size_t done = 0;
    auto put = [&](u8 c) { to[done++] = window[total++ & 32767] = c; };
    while (done < n && !failed) {
        if (copy) { // the rest of a copy
            put(window[(total - distance) & 32767]);
            copy--;
            continue;
        }
        if (!inBlock) {
            if (last)
                break;
            if (!header()) {
                failed = true;
                break;
            }
            inBlock = true;
        }
        if (kind == 0) {
            if (!left) {
                inBlock = false;
                continue;
            }
            const u8 c = u8(bits(8));
            if (!failed)
                put(c), left--;
            continue;
        }
        const int s = symbolOf(state->literals);
        if (failed)
            break;
        if (s < 0 || s > 285)
            failed = true;
        else if (s < 256)
            put(u8(s));
        else if (s == 256)
            inBlock = false;
        else {
            copy = base[s - 257] + bits(extra[s - 257]);
            const int d = symbolOf(state->distances);
            if (d < 0 || d > 29) {
                failed = true;
                break;
            }
            distance = far[d] + bits(d > 1 ? d / 2 - 1 : 0);
            failed |= distance > total;
            if (failed)
                copy = 0;
        }
    }
    return done;
}

u32 checksum(u32 sum, const u8 *p, size_t n) {
    static const auto table = [] {
        std::array<u32, 256> t{};
        for (u32 k = 0; k < 256; k++) {
            u32 c = k;
            for (int j = 0; j < 8; j++)
                c = c >> 1 ^ (c & 1 ? 0xedb88320 : 0);
            t[k] = c;
        }
        return t;
    }();
    sum = ~sum;
    while (n--)
        sum = sum >> 8 ^ table[(sum ^ *p++) & 255];
    return ~sum;
}
