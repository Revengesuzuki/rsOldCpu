// Packages with a program in them: writes one of each kind into a folder and reads them back. The program
// itself is then run on that folder, see CMakeLists.txt.
#include "inflate.hpp"
#include "package.hpp"
#include "report.hpp"
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <utility>
namespace fs = std::filesystem;

static int bad = 0;
#define CHECK(x)                                                                                             \
    if (!(x))                                                                                                \
    printf("line %d: %s\n", __LINE__, #x), bad = 1

static u32 sumOf(const string &s) {
    return checksum(0, (const u8 *)s.data(), s.size());
}

static string number(u64 v, int bytes) {
    string s;
    for (int k = 0; k < bytes; k++)
        s += char(v >> 8 * k);
    return s;
}

// Packs with the fixed codes of "deflate". Repeats are only looked for at the last place with the same bytes.
static string deflated(const string &from) {
    string out;
    u32 hold = 0;
    int count = 0;
    auto bits = [&](u32 v, int n) { // the lowest bit first
        for (hold |= v << count, count += n; count >= 8; hold >>= 8, count -= 8)
            out += char(hold);
    };
    auto code = [&](u32 v, int n) { // the highest bit first
        while (n--)
            bits(v >> n & 1, 1);
    };
    auto symbol = [&](u32 s) {
        s < 144   ? code(0x30 + s, 8)
        : s < 256 ? code(0x190 + s - 144, 9)
        : s < 280 ? code(s - 256, 7)
                  : code(0xc0 + s - 280, 8);
    };
    bits(3, 3); // the last block, with fixed codes
    vector<size_t> seen(1 << 16, ~size_t(0));
    for (size_t k = 0; k < from.size();) {
        size_t n = 0, last = ~size_t(0);
        if (k + 3 < from.size()) {
            u32 v;
            memcpy(&v, &from[k], 4);
            last = std::exchange(seen[(v * 2654435761u) >> 16], k);
        }
        if (last != ~size_t(0) && k - last <= 32768)
            while (n < 258 && k + n < from.size() && from[last + n] == from[k + n])
                n++;
        if (n < 4) {
            symbol(u8(from[k++]));
            continue;
        }
        // lengths and distances: a code for a range, and more bits for the place in it
        u32 s = 257, base = 3, more = 0;
        if (n == 258)
            s = 285, base = 258;
        else
            for (; n >= base + (1u << more); s++, more = s < 265 ? 0 : (s - 261) / 4)
                base += 1u << more;
        symbol(s);
        bits(u32(n) - base, int(more));
        const u32 distance = u32(k - last);
        u32 d = 0;
        base = 1, more = 0;
        for (; distance >= base + (1u << more); d++, more = d < 4 ? 0 : d / 2 - 1)
            base += 1u << more;
        code(d, 5);
        bits(distance - base, int(more));
        k += n;
    }
    symbol(256);
    if (count)
        bits(0, 8 - count);
    return out;
}

struct File {
    string name, content;
    bool pack = true;
    int locked = 0, method = -1;
};

// LARGE writes places and sizes as in packages of more than 4 GB
static string zip(const vector<File> &files, bool large = false, const string &front = "") {
    string out = front, list;
    for (auto &f : files) {
        const string data = f.pack ? deflated(f.content) : f.content;
        const int method = f.method >= 0 ? f.method : f.pack ? 8 : 0;
        const u64 at = out.size() - front.size();
        const string head = number(20, 2) + number(u64(f.locked), 2) + number(u64(method), 2) + number(0, 4) +
                            number(sumOf(f.content), 4);
        const string sizes = number(data.size(), 4) + number(f.content.size(), 4);
        out += "PK\3\4" + head + sizes + number(f.name.size(), 2) + number(4, 2) + f.name +
               string("\1\2\0", 4) + data;
        const string more = number(1, 2) + number(24, 2) + number(f.content.size(), 8) +
                            number(data.size(), 8) + number(at, 8);
        list += "PK\1\2" + number(20, 2) + head + (large ? string(8, '\xff') : sizes) +
                number(f.name.size(), 2) + number(large ? more.size() : 0, 2) + string(10, 0) +
                number(large ? ~u64(0) : at, 4) + f.name + (large ? more : "");
    }
    const u64 start = out.size() - front.size(), end = start + list.size();
    out += list;
    if (large) {
        out += string("PK\6\6") + number(44, 8) + number(45, 2) + number(45, 2) + number(0, 8);
        out += number(files.size(), 8) + number(files.size(), 8) + number(list.size(), 8) + number(start, 8);
        out += string("PK\6\7") + number(0, 4) + number(end + front.size(), 8) + number(1, 4);
    }
    const u64 n = large ? 0xffff : files.size();
    return out + "PK\5\6" + number(0, 4) + number(n, 2) + number(n, 2) +
           number(large ? ~u64(0) : list.size(), 4) + number(large ? ~u64(0) : start, 4) + number(4, 2) +
           "note";
}

// SIGNED counts as some old programs do it
static string sealed(string h, bool isSigned = false) {
    char t[8];
    memset(&h[148], ' ', 8);
    int sum = 0;
    for (char c : h)
        sum += isSigned ? (signed char)c : u8(c);
    snprintf(t, sizeof t, "%06o", unsigned(sum));
    memcpy(&h[148], t, 7);
    return h;
}

static string tarHead(const string &name, u64 size, char kind, bool old) {
    string h = name;
    h.resize(512);
    char t[13];
    snprintf(t, sizeof t, "%011llo", (unsigned long long)size);
    memcpy(&h[124], t, 12);
    h[156] = kind;
    if (!old)
        memcpy(&h[257], "ustar\00000", 8);
    return sealed(h);
}

static string blocks(string s) {
    s.resize((s.size() + 511) / 512 * 512);
    return s;
}

// OLD has no mark in its heads. Names of more than 100 letters are written as GNU or as POSIX does it.
static string tar(const vector<File> &files, bool old = false, bool posix = false) {
    string out;
    for (auto &f : files) {
        if (f.name.size() > 100 && posix) {
            const size_t n = f.name.size() + 10; // " path=", a line break and three digits
            const string text = std::to_string(n) + " path=" + f.name + "\n";
            out += tarHead("more", text.size(), 'x', old) + blocks(text);
        } else if (f.name.size() > 100)
            out += tarHead("././@LongLink", f.name.size() + 1, 'L', old) + blocks(f.name + '\0');
        out += tarHead(f.name.substr(0, 100), f.content.size(), '0', old) + blocks(f.content);
    }
    return out + string(1024, 0);
}

static string gzip(const string &s) {
    return string("\x1f\x8b\x08\x08\0\0\0\0\0\3name", 14) + '\0' + deflated(s) + number(sumOf(s), 4) +
           number(s.size(), 4);
}

// The content of a file in a package, or the reason why there is none
static string content(const Package &p, const string &name) {
    const Packed *f = p.find(name);
    string why = "not there", s;
    const auto in = f ? p.open(*f, why) : nullptr;
    if (!in)
        return why;
    s.resize((size_t)std::min<u64>(f->size, 1 << 24));
    in->read(s.data(), (std::streamsize)s.size());
    return in->gcount() == (std::streamsize)s.size() ? s : "damaged";
}

static string inflated(const string &data, size_t most, bool &damaged) {
    bool once = true;
    Inflate i([&](u8 *to, size_t n) {
        n = once ? std::min(n, data.size()) : 0;
        once = false;
        memcpy(to, data.data(), n);
        return n;
    });
    string out(most, 0);
    out.resize(i.read((u8 *)out.data(), most));
    damaged = i.damaged();
    return out;
}

static string whole(const fs::path &p) {
    std::ifstream in(p, std::ios::binary);
    return string((std::istreambuf_iterator<char>(in)), {});
}

int main(int argc, char **argv) {
    if (argc < 3)
        return 2;
    const string program = whole(argv[1]);
    CHECK(program.size() > 1000);

    CHECK(sumOf("123456789") == 0xcbf43926);
    bool broken = false;
    { // codes of its own, written by zlib: 40 times "rsOldCpu reads packages, "
        const u8 own[] = {0x9d, 0x92, 0xb1, 0xd,  0xc4, 0x30, 0xc,  0x3,  0x57, 0xf1, 0x0,  0x29, 0x2c, 0xcb,
                          0x96, 0xac, 0xfa, 0x7,  0xc8, 0xc,  0xc6, 0x27, 0xf8, 0xe2, 0xbf, 0x8,  0x6c, 0x64,
                          0xff, 0x9f, 0x80, 0x2c, 0x52, 0x13, 0x7,  0x52, 0xa4, 0xe6, 0xda, 0x7f, 0xc7, 0xeb,
                          0xba, 0xd3, 0x3c, 0xc7, 0xb1, 0xd2, 0x35, 0xde, 0xdf, 0xf1, 0x39, 0xd7, 0x96, 0xf2,
                          0x44, 0x4a, 0x48, 0x40, 0xcd, 0xdc, 0xa0, 0x56, 0x5c, 0xa0, 0xe6, 0xb9, 0x62, 0x3f,
                          0x6f, 0x50, 0xeb, 0x18, 0x53, 0xec, 0xd6, 0x5,  0xa7, 0xac, 0x8a, 0xaf, 0x8b, 0x8c,
                          0x5b, 0x91, 0xc0, 0x9c, 0xaa, 0x91, 0x98, 0x38, 0xa7, 0x14, 0x7c, 0x9e, 0x93, 0x56,
                          0x8a, 0x61, 0xae, 0x5,  0x59, 0xa1, 0x19, 0xd1, 0xc8, 0xea, 0xa4, 0x97, 0xe2, 0x98,
                          0xf3, 0xc0, 0x7e, 0xd2, 0x70, 0x4e, 0xad, 0x64, 0x76, 0xd6, 0xb,  0xe1, 0x82, 0xf8,
                          0x55, 0x92, 0xb3, 0x93, 0xfb, 0x84, 0xfd, 0xb,  0xe9, 0x93, 0xcd, 0x40, 0xe6, 0x53,
                          0x7b, 0xf8, 0x2e, 0x18, 0x13, 0x61, 0x76, 0x24, 0x65, 0xfc, 0x1};
        string want;
        for (int k = 0; k < 40; k++)
            want += "rsOldCpu reads packages, " + std::to_string(k * k * 7919 % 1000);
        const string packed((const char *)own, sizeof own);
        CHECK(inflated(packed, 5000, broken) == want && !broken);
        for (size_t k = 0; k < packed.size(); k++) { // cut off anywhere
            inflated(packed.substr(0, k), 5000, broken);
            CHECK(broken);
        }
    }
    inflated("\x07", 100, broken); // a kind of block that does not exist
    CHECK(broken);
    inflated(string("\x01\x05\0\0\0hello", 10), 100, broken); // two sizes that contradict each other
    CHECK(broken);
    CHECK(inflated(string("\x01\x05\0\xfa\xffhello", 10), 100, broken) == "hello" && !broken);
    inflated("\x03\x02", 100, broken); // copies from in front of the beginning
    CHECK(broken);

    const string longName = "folder/" + string(120, 'n') + "/App.exe";
    const vector<File> files = {{"readme.txt", "text"}, {longName, program}, {"plain.dll", program, false}};
    const string normal = zip(files);
    string gap = normal; // such as a signature
    gap.insert(gap.rfind("PK\5\6"), "between the list and the end");
    for (auto &p : {normal, gap, zip(files, true), zip(files, false, "something in front"),
                    zip(files, true, "front"), tar(files), tar(files, true), tar(files, false, true),
                    gzip(tar(files)), gzip(tar(files).substr(0, 700)) + gzip(tar(files).substr(700))}) {
        const Package package{Bytes(p)};
        CHECK(package.fault.empty() && package.files.size() == 3);
        CHECK(content(package, "README.TXT") == "text");
        CHECK(content(package, longName) == program);
        CHECK(content(package, "plain.dll") == program);
        CHECK(content(package, "other.dll") == "not there");
    }
    // folders are no files, and "\" stands between them in some packages
    const Package folders{Bytes(zip({{"a/", ""}, {"a\\b.dll", program}}))};
    CHECK(folders.files.size() == 1 && folders.files[0].name == "a/b.dll");
    CHECK(Package{Bytes(zip({}))}.fault.empty());
    string last = zip({}); // of three files that belong together
    last[last.rfind("PK\x05\x06") + 4] = 2;
    CHECK(Package{Bytes(last)}.fault.find("the last part") == 0);

    // cut off, empty, or something else
    const string stream = gzip(tar(files));
    for (auto &p : {normal.substr(0, normal.size() - 30), normal.substr(normal.size() / 2), string(),
                    string("no package"), string(5000, 0), stream.substr(0, stream.size() / 2),
                    stream.substr(0, stream.size() - 5), tar(files).substr(0, 5000)})
        CHECK(!Package{Bytes(p)}.fault.empty());
    string changed = normal;
    changed[normal.size() / 3] ^= 4; // in the middle of the packed program
    CHECK(content(Package{Bytes(changed)}, longName) == "damaged");
    CHECK(content(Package{Bytes(changed)}, "plain.dll") == program);
    const Package closed{Bytes(zip({{"a.dll", program, true, 1}, {"b.dll", program, true, 0, 14}}))};
    CHECK(content(closed, "a.dll") == "needs a password");
    CHECK(content(closed, "b.dll").find("unpack it first") != string::npos);

    // what other programs write into a .tar
    string holes = tarHead("holes.dll", 512, 'S', false), more(512, 0);
    holes[482] = more[504] = 1; // the list of holes takes two more blocks
    const string odd = sealed(holes) + more + string(1024, 0) + tarHead("link.dll", 77, '1', false) +
                       sealed(tarHead("\xe7.dll", 4, '7', true), true) + blocks("text") +
                       tarHead("more", 26, 'x', false) + blocks("9 size=4\n17 path=long.dll\n") +
                       tarHead("short.dll", 0, '0', false) + blocks("text") + tar(files);
    const Package tarred{Bytes(odd)};
    CHECK(tarred.fault.empty() && tarred.files.size() == 6);
    CHECK(content(tarred, "holes.dll").find("unpack it first") != string::npos);
    CHECK(content(tarred, "\xe7.dll") == "text" && content(tarred, "long.dll") == "text");
    CHECK(content(tarred, longName) == program);

    // sizes that lie: the list says 1 GB, and there is almost nothing
    string lie = zip({{"a.dll", program.substr(0, 200)}});
    const size_t list = lie.rfind("PK\1\2");
    lie.replace(list + 24, 4, number(1000000000, 4));
    const Package lies{Bytes(lie)};
    Bytes none{string()};
    string why;
    CHECK(!lies.unpack(lies.files.at(0), none, why) && why.find("damaged") == 0);

    // a package may unpack only so much, with the packages in it
    const Package small{Bytes(normal), std::make_shared<std::atomic<i64>>(i64(program.size() / 2))};
    CHECK(content(small, "readme.txt") == "text");
    CHECK(content(small, longName) == "damaged" && *small.left < 0);
    CHECK(Package(Bytes(stream), std::make_shared<std::atomic<i64>>(100)).fault.find("too large") == 0);

    CHECK(Package::named("a/B.ZIP") && Package::named("a.tar.gz") && !Package::named("a.gz"));
    CHECK(Package::closed("a.7z") && Package::closed("a.tar.xz") && !Package::closed("a.zip"));

    // what the program is run on
    const fs::path out = argv[2];
    std::error_code e;
    fs::remove_all(out, e);
    auto write = [&](const string &name, const string &s) {
        const fs::path to = out / name;
        fs::create_directories(to.parent_path());
        std::ofstream(to, std::ios::binary) << s;
    };
    const File app{"app-1.0/bin/app.exe", program}, readme{"app-1.0/readme.txt", "text"};
    write("kinds/a.zip", zip({app, readme}));
    write("kinds/b.nupkg", zip({app}, true));
    write("kinds/c.tar.gz", gzip(tar({app, readme})));
    write("kinds/d.tar", tar({app}));
    write("kinds/d.txt.exe", program); // a file next to packages, and a package without programs behind it
    write("kinds/e.jar", zip({{"a.class", "no program"}}));
    write("kinds/f.msixbundle", zip({{"x64.msix", zip({app}), false}}));
    write("kinds/g.gem", tar({{"data.tar.gz", gzip(tar({{"lib/ext.so", program}}))}}));
    write("old/app-1.0.zip", zip({app, readme}));
    write("new/app-1.1.zip", zip({{"app-1.1/bin/App.exe", program}, {"app-1.1/bin/more.dll", program}}));
    write("same/app_v2.zip", zip({app}));
    write("deep/1.zip", zip({{"2.zip", zip({{"3.zip", zip({{"4.zip", zip({{"5.zip", zip({app})}})}})}})}}));
    write("odd/letters.zip",
          zip({{"\x81\xff.exe", program}, {"../../up.exe", program}, {"/top.exe", program}}));
    write("odd/closed.zip",
          zip({{"locked.exe", program, true, 1}, {"other.exe", program, true, 0, 14}, {"in.7z", "7z"}}));
    write("odd/cut.zip", normal.substr(0, 2000));
    write("odd/setup.msi", "something");
    if (argc > 3) { // a program with a .pdb file
        const fs::path with = argv[3], pdb = fs::path(with).replace_extension(".pdb");
        write("symbols/app.zip", zip({{"x/" + with.filename().string(), whole(with)},
                                      {"x/" + pdb.filename().string(), whole(pdb)}}));
    }
    return bad;
}
