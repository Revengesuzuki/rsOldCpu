// Lists and unpacks the files of a package. Everything in it can be made to do harm, so each size is looked
// at before it is used.
#include "package.hpp"
#include "inflate.hpp"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
namespace fs = std::filesystem;

static string lower(string s) {
    for (char &c : s)
        c = (char)tolower((unsigned char)c);
    return s;
}

static bool endsWith(const string &s, const string &end) {
    return s.size() >= end.size() && !s.compare(s.size() - end.size(), end.size(), end);
}

template <class T> static T number(const u8 *p) {
    T v;
    memcpy(&v, p, sizeof v);
    return v;
}

Bytes::Bytes(fs::path p) : path(std::move(p)) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (in && in.tellg() > 0)
        length = (u64)in.tellg();
}

Bytes::Bytes(string all) : content(std::make_shared<const string>(std::move(all))), length(content->size()) {}

bool Bytes::read(u64 at, void *to, size_t n) const {
    if (at > length || n > length - at)
        return false;
    if (content) {
        memcpy(to, content->data() + at, n);
        return true;
    }
    std::ifstream in(path, std::ios::binary);
    return in.seekg((std::streamoff)at) && in.read((char *)to, (std::streamsize)n);
}

namespace {
// Reads a text without a copy of it
struct View : std::streambuf {
    std::shared_ptr<const string> text;
    explicit View(std::shared_ptr<const string> t) : text(std::move(t)) {
        char *p = const_cast<char *>(text->data());
        setg(p, p, p + text->size());
    }
    pos_type seekoff(off_type o, std::ios_base::seekdir d, std::ios_base::openmode) override {
        const off_type to = o + (d == std::ios::beg   ? 0
                                 : d == std::ios::cur ? gptr() - eback()
                                                      : egptr() - eback());
        if (to < 0 || to > egptr() - eback())
            return pos_type(off_type(-1));
        setg(eback(), eback() + to, egptr());
        return to;
    }
    pos_type seekpos(pos_type p, std::ios_base::openmode m) override {
        return seekoff(off_type(p), std::ios::beg, m);
    }
};

// Unpacks as far as somebody has read, and keeps that. A program is read from the front to its end, and what
// follows it, such as the data of an installer, stays packed.
struct Unpacking : std::streambuf {
    std::unique_ptr<std::istream> from;
    u64 left, size; // packed bytes that are not read yet, all unpacked bytes
    u32 want, sum = 0;
    bool plain, bad = false;
    std::unique_ptr<Inflate> inflate;
    string text;

    Unpacking(std::unique_ptr<std::istream> in, const Packed &f)
        : from(std::move(in)), left(f.bytes), size(f.size), want(f.sum), plain(f.method == 0) {
        inflate = std::make_unique<Inflate>([this](u8 *to, size_t n) { return packed(to, n); });
        setg(nullptr, nullptr, nullptr);
    }
    size_t packed(u8 *to, size_t n) {
        n = (size_t)std::min<u64>(n, left);
        from->read((char *)to, (std::streamsize)n);
        const size_t got = (size_t)from->gcount();
        left -= got;
        return got;
    }
    // has TEXT at least N bytes?
    bool upTo(u64 n) {
        const size_t at = size_t(gptr() - eback());
        while (text.size() < n && !bad) {
            const size_t had = text.size(),
                         part = (size_t)std::min<u64>(size - had, std::max<u64>(1 << 18, had / 2));
            if (!part)
                break;
            text.resize(had + part);
            u8 *to = (u8 *)&text[had];
            const size_t got = plain ? packed(to, part) : inflate->read(to, part);
            text.resize(had + got);
            sum = checksum(sum, (const u8 *)text.data() + had, got);
            // a wrong size or a wrong checksum is damage as well
            bad = got < part || (text.size() == size && want && sum != want);
        }
        setg(text.data(), text.data() + std::min(at, text.size()), text.data() + text.size());
        return text.size() >= n && !bad;
    }
    int_type underflow() override {
        const u64 at = u64(gptr() - eback());
        return at < size && upTo(at + 1) ? traits_type::to_int_type(*gptr()) : traits_type::eof();
    }
    std::streamsize xsgetn(char *to, std::streamsize n) override {
        const u64 at = u64(gptr() - eback());
        n = (std::streamsize)std::min<u64>((u64)n, size - std::min(size, at));
        if (n <= 0 || !upTo(at + (u64)n))
            return 0;
        memcpy(to, text.data() + at, (size_t)n);
        setg(eback(), eback() + at + n, egptr());
        return n;
    }
    pos_type seekoff(off_type o, std::ios_base::seekdir d, std::ios_base::openmode) override {
        const off_type to = o + (d == std::ios::beg   ? 0
                                 : d == std::ios::cur ? gptr() - eback()
                                                      : (off_type)size);
        if (d == std::ios::end && !o) { // only to ask for the size
            atEnd = true;
            return (off_type)size;
        }
        if (d == std::ios::cur && !o && atEnd)
            return (off_type)size;
        atEnd = false;
        if (to < 0 || (u64)to > size || !upTo((u64)to))
            return pos_type(off_type(-1));
        setg(eback(), eback() + to, egptr());
        return to;
    }
    pos_type seekpos(pos_type p, std::ios_base::openmode m) override {
        return seekoff(off_type(p), std::ios::beg, m);
    }
    bool atEnd = false;
};

struct Stream : std::istream { // owns its buffer
    std::unique_ptr<std::streambuf> buffer;
    explicit Stream(std::unique_ptr<std::streambuf> b) : std::istream(b.get()), buffer(std::move(b)) {}
};
} // namespace

std::unique_ptr<std::istream> Bytes::open() const {
    if (content)
        return std::make_unique<Stream>(std::make_unique<View>(content));
    return std::make_unique<std::ifstream>(path, std::ios::binary);
}

bool Package::named(const string &name) {
    const string n = lower(name);
    for (const char *end : {".zip", ".nupkg", ".whl", ".vsix", ".jar", ".msix", ".msixbundle", ".appx",
                            ".appxbundle", ".xpi", ".tar", ".tar.gz", ".tgz", ".gem", ".crate"})
        if (endsWith(n, end))
            return true;
    return false;
}

static const char *const damaged = "damaged, the package cannot be unpacked";

Package::Package(Bytes all) : bytes(std::move(all)) {
    u8 head[2]{}, mark[5]{};
    if (bytes.read(0, head, 2) && head[0] == 0x1f && head[1] == 0x8b)
        gzip();
    else if (bytes.read(257, mark, 5) && !memcmp(mark, "ustar", 5))
        tar();
    else
        zip();
}

// A .tar.gz is one stream, so all of it has to be unpacked to find anything
void Package::gzip() {
    constexpr u64 most = 1500000000;
    fault = damaged;
    u8 head[10]{};
    if (!bytes.read(0, head, 10) || head[2] != 8)
        return;
    u64 at = 10;
    auto text = [&] {
        for (u8 c = 1; c && at < 100000 && bytes.read(at, &c, 1);)
            at++;
    };
    u8 extra[2]{};
    if (head[3] & 4 && bytes.read(at, extra, 2))
        at += 2 + number<u16>(extra);
    if (head[3] & 8)
        text();
    if (head[3] & 16)
        text();
    if (head[3] & 2)
        at += 2;
    auto in = bytes.open();
    in->seekg((std::streamoff)at);
    Inflate inflate([&](u8 *to, size_t n) {
        in->read((char *)to, (std::streamsize)n);
        at += (u64)in->gcount();
        return (size_t)in->gcount();
    });
    string out;
    u32 sum = 0;
    for (size_t got = 1; got && out.size() <= most;) {
        const size_t had = out.size();
        out.resize(had + std::max<size_t>(1 << 20, had / 2));
        got = inflate.read((u8 *)&out[had], out.size() - had);
        out.resize(had + got);
        sum = checksum(sum, (const u8 *)out.data() + had, got);
    }
    u8 end[4]{};
    if (out.size() > most) {
        fault = "too large to unpack, unpack it first";
        return;
    }
    if (inflate.damaged() || !bytes.read(at - inflate.unused(), end, 4) || number<u32>(end) != sum)
        return;
    out.shrink_to_fit();
    bytes = Bytes(std::move(out));
    fault.clear();
    tar();
}

void Package::tar() {
    string longName;
    for (u64 at = 0; at + 512 <= bytes.size();) {
        char h[512];
        if (!bytes.read(at, h, 512))
            break;
        if (!h[0]) // two empty blocks are the end
            return;
        auto octal = [&](int from, int n) {
            u64 v = 0;
            if (h[from] & 0x80) // in binary, for sizes of 8 GB and more
                for (int k = from + n - 8; k < from + n; k++)
                    v = v << 8 | u8(h[k]);
            else
                for (int k = from; k < from + n && h[k]; k++)
                    if (h[k] >= '0' && h[k] <= '7')
                        v = v * 8 + u64(h[k] - '0');
            return v;
        };
        u64 sum = 0;
        for (int k = 0; k < 512; k++)
            sum += k >= 148 && k < 156 ? ' ' : u8(h[k]);
        const u64 size = octal(124, 12);
        const char kind = h[156];
        if (sum != octal(148, 8) || size > bytes.size() - at - 512) {
            fault = damaged;
            return;
        }
        auto part = [&](int from, int n) { return string(h + from, strnlen(h + from, size_t(n))); };
        if ((kind == 'L' || kind == 'x') &&
            size < 100000) { // the name of the next file, as GNU and POSIX write it
            string more((size_t)size, 0);
            bytes.read(at + 512, more.data(), more.size());
            if (kind == 'L')
                longName = more.c_str();
            else if (const size_t p = more.find(" path="); p != string::npos)
                longName = more.substr(p + 6, more.find('\n', p) - p - 6);
        } else if (kind == '0' || !kind) {
            Packed f;
            const string folder = !memcmp(h + 257, "ustar\0", 6) ? part(345, 155) : "";
            f.name = !longName.empty() ? longName : (folder.empty() ? "" : folder + "/") + part(0, 100);
            f.size = f.bytes = size;
            f.at = at + 512;
            add(std::move(f));
            longName.clear();
        }
        at += 512 + (size + 511) / 512 * 512;
    }
}

void Package::add(Packed f) {
    std::replace(f.name.begin(), f.name.end(), '\\', '/');
    if (f.name.empty() || f.name.back() == '/')
        return;
    names.emplace(lower(f.name), files.size());
    files.push_back(std::move(f));
}

void Package::zip() {
    fault = damaged;
    // the end of the list of files is in the last 64 KB, in front of a comment
    const u64 back = std::min<u64>(bytes.size(), 65557);
    vector<u8> tail((size_t)back);
    if (back < 22 || !bytes.read(bytes.size() - back, tail.data(), tail.size()))
        return;
    size_t e = tail.size() - 22;
    while (e && number<u32>(&tail[e]) != 0x06054b50)
        e--;
    if (number<u32>(&tail[e]) != 0x06054b50)
        return;
    const u64 endAt = bytes.size() - back + e;
    u64 count = number<u16>(&tail[e + 10]), size = number<u32>(&tail[e + 12]),
        at = number<u32>(&tail[e + 16]);
    u64 listEnd = endAt;
    u8 more[56];
    if ((count == 0xffff || size == ~0u || at == ~0u) && endAt >= 20 && bytes.read(endAt - 20, more, 20) &&
        number<u32>(more) == 0x07064b50) { // a large one
        const u64 place = number<u64>(more + 8);
        if (!bytes.read(place, more, 56) || number<u32>(more) != 0x06064b50)
            return;
        count = number<u64>(more + 32), size = number<u64>(more + 40), at = number<u64>(more + 48);
        listEnd = place;
    }
    if (size > listEnd || size > 1000000000)
        return;
    // something can stand in front of a package, then all places are that much too small
    const u64 start = listEnd - size, shift = start - std::min(start, at);
    if (at > start)
        return;
    vector<u8> list((size_t)size);
    if (!bytes.read(start, list.data(), list.size()))
        return;
    for (u64 o = 0; files.size() < count && o + 46 <= size;) {
        const u8 *p = &list[(size_t)o];
        const u64 name = number<u16>(p + 28), extra = number<u16>(p + 30), note = number<u16>(p + 32);
        if (number<u32>(p) != 0x02014b50 || o + 46 + name + extra + note > size)
            return;
        Packed f;
        f.locked = p[8] & 1;
        f.method = number<u16>(p + 10);
        f.sum = number<u32>(p + 16);
        f.bytes = number<u32>(p + 20);
        f.size = number<u32>(p + 24);
        f.at = number<u32>(p + 42);
        f.name.assign((const char *)p + 46, (size_t)name);
        for (u64 x = 46 + name; x + 4 <= 46 + name + extra;) { // sizes of 4 GB and more
            const u16 id = number<u16>(p + x), n = number<u16>(p + x + 2);
            u64 q = x + 4;
            const u64 end = std::min<u64>(q + n, 46 + name + extra);
            for (u64 *v : {&f.size, &f.bytes, &f.at})
                if (id == 1 && *v == ~0u && q + 8 <= end)
                    *v = number<u64>(p + q), q += 8;
            x = end;
        }
        f.at += shift;
        f.local = true;
        o += 46 + name + extra + note;
        if (f.name.empty() || f.name.back() == '/')
            count--;
        else
            add(std::move(f));
    }
    if (files.size() < count)
        return;
    fault.clear();
}

std::unique_ptr<std::istream> Package::open(const Packed &file, string &why) const {
    if (file.locked) {
        why = "needs a password";
        return nullptr;
    }
    if (file.method != 0 && file.method != 8) {
        why = "is packed in a way that is not read, unpack it first";
        return nullptr;
    }
    Packed f = file;
    if (f.local) { // the name stands in front of the data once more, and its length can differ
        u8 h[30];
        if (!bytes.read(f.at, h, 30) || number<u32>(h) != 0x04034b50) {
            why = damaged;
            return nullptr;
        }
        f.at += 30 + u64(number<u16>(h + 26)) + number<u16>(h + 28);
    }
    if (f.at > bytes.size() || f.bytes > bytes.size() - f.at || (!f.method && f.bytes != f.size)) {
        why = damaged;
        return nullptr;
    }
    auto in = bytes.open();
    in->seekg((std::streamoff)f.at);
    return std::make_unique<Stream>(std::make_unique<Unpacking>(std::move(in), f));
}

const Packed *Package::find(const string &name) const {
    auto it = names.find(lower(name));
    return it == names.end() ? nullptr : &files[it->second];
}

std::unique_ptr<std::istream> Place::open(string *why) const {
    string text;
    if (package)
        return package->open(package->files[file], why ? *why : text);
    auto in = std::make_unique<std::ifstream>(path, std::ios::binary);
    return *in ? std::move(in) : nullptr;
}

bool Place::sibling(const string &name, Place &out) const {
    out = *this;
    if (!package) {
        out.path = path.parent_path() / fs::path(std::u8string(name.begin(), name.end()));
        std::error_code e;
        return fs::is_regular_file(out.path, e);
    }
    const string &own = package->files[file].name;
    const Packed *f = package->find(own.substr(0, own.rfind('/') + 1) + name);
    out.file = f ? size_t(f - package->files.data()) : 0;
    return f != nullptr;
}
