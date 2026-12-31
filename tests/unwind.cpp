// The way back through the calls, against RtlVirtualUnwind of Windows. For each place in a library where a
// report could begin or go on, both get the same made-up registers and the same made-up stack.
#include "analysis.hpp"
#include "pretend.hpp"
#include "report.hpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdio>
#include <filesystem>
#include <random>

int main(int argc, char **argv) {
    std::mt19937_64 random(1);
    vector<u64> stack(1 << 20); // 8 MB
    const u64 from = (u64)stack.data(), to = from + stack.size() * 8;
    for (auto &x : stack)
        x = from + random() % (to - from) / 16 * 16;
    int bad = 0;
    vector<std::wstring> files = {L"kernel32.dll", L"kernelbase.dll", L"ntdll.dll", L"user32.dll",
                                  L"ucrtbase.dll", L"combase.dll",    L"msvcrt.dll"};
    for (int k = 1; k < argc; k++)
        files.push_back(std::filesystem::path(argv[k]).wstring());
    wchar_t own[MAX_PATH]{};
    GetModuleFileNameW(nullptr, own, MAX_PATH);
    files.push_back(own);
    for (auto &file : files) {
        const HMODULE m = file == own ? GetModuleHandleW(nullptr) : LoadLibraryW(file.c_str());
        wchar_t path[MAX_PATH]{};
        if (!m || !GetModuleFileNameW(m, path, MAX_PATH))
            continue;
        const Place place{std::filesystem::path(path)};
        const auto in = place.open();
        vector<u8> bytes;
        u64 size = 0;
        Analysis a;
        if (!in || !readFile(*in, bytes, size) || !a.image.load(std::move(bytes)))
            continue;
        const u64 base = (u64)m;
        size_t places = 0, chained = 0, framed = 0, wrong = 0;
        for (u32 k = 0; k < a.image.dir[3][1] / 12; k++) {
            u32 entry[3];
            u8 head[4];
            if (!a.image.rd(a.image.dir[3][0] + 12 * k, entry) || !a.image.rd(entry[2], head))
                break;
            chained += head[0] >> 3 >> 2 & 1;
            framed += (head[3] & 15) != 0;
            // behind each call
            for (u32 at = entry[0] + head[1]; at + 5 < entry[1]; at++) {
                const u8 *p = a.image.at(at, 5);
                if (!p || p[0] != 0xe8)
                    continue;
                int to_ = 0;
                memcpy(&to_, p + 1, 4);
                DWORD64 found = 0;
                const u32 target = at + 5 + (u32)to_;
                if (target >= a.image.size || !a.image.at(target, 1))
                    continue;
                // Where a function ends Windows follows the instructions, and they fit to real registers
                // only: a frame pointer that has nothing to do with the stack gives something else there, and
                // registers can have been restored in front of the call.
                const u8 *n = a.image.at(at + 5, 8);
                const bool ends = !n || (n[0] == 0x48 && (n[1] == 0x83 || n[1] == 0x81) && n[2] == 0xc4) ||
                                  n[0] >> 3 == 11 || (n[0] == 0x41 && n[1] >> 3 == 11) || n[0] == 0xc3;
                if (!n || (ends && (head[3] & 15)))
                    continue;
                CONTEXT c{};
                u64 *r = &c.Rax;
                for (int j = 0; j < 16; j++)
                    r[j] = from + (to - from) / 2 + random() % 4096 * 16;
                c.Rip = base + at + 5;
                Registers mine;
                memcpy(mine.r, r, sizeof mine.r);
                mine.ip = c.Rip;
                const auto e = RtlLookupFunctionEntry(c.Rip, &found, nullptr);
                if (!e || found != base)
                    continue;
                bool outside = false;
                const bool good = callerOf(a.image, base, mine, [&](u64 place_, u64 &value) {
                    if (place_ < from || place_ + 8 > to)
                        return outside = true, false;
                    memcpy(&value, (const void *)place_, 8);
                    return true;
                });
                if (outside)
                    continue; // Windows would read there
                void *data = nullptr;
                DWORD64 frame = 0;
                RtlVirtualUnwind(0, base, c.Rip, e, &c, &data, &frame, nullptr);
                places++;
                // the registers that a function has to keep, and where it goes on
                bool same = good && mine.ip == c.Rip;
                string other;
                for (int j : {3, 4, 5, 6, 7, 12, 13, 14, 15})
                    if (mine.r[j] != r[j] && (!ends || j == 4))
                        same = false, other += " " + std::to_string(j);
                if (same || wrong++ >= 5)
                    continue;
                printf("  %x: goes on at %llx, not %llx, registers%s, code", at + 5,
                       (unsigned long long)mine.ip, (unsigned long long)c.Rip, other.c_str());
                for (int j = 0; j < 8; j++)
                    printf(" %02x", n[j]);
                printf(", table");
                for (u32 j = 0; j < 4 + 2u * head[2]; j++)
                    if (const u8 *b = a.image.at(entry[2] + j, 1))
                        printf(" %02x", *b);
                puts("");
            }
        }
        printf("%ls: %zu places, %zu chained entries, %zu with a frame pointer, %zu wrong\n", file.c_str(),
               places, chained, framed, wrong);
        bad |= wrong != 0;
    }
    return bad;
}
