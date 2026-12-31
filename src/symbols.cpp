// Names and origins of code from debug information. Damaged information gives fewer names and no error.
#include "report.hpp"
#include <algorithm>
#include <cctype>
namespace fs = std::filesystem;

template <class T> static bool take(const vector<u8> &from, u64 at, T &out) {
    if (at + sizeof(T) > from.size())
        return false;
    memcpy(&out, &from[at], sizeof(T));
    return true;
}

// the text at AT up to the zero behind it, or up to END
static string textAt(const vector<u8> &from, u64 at, u64 end = ~u64(0)) {
    string s;
    for (end = std::min<u64>(end, from.size()); at < end && from[at] && s.size() < 1000; at++)
        s += (char)from[at];
    return s;
}

static u64 sizeOf(std::istream &in) {
    const auto end = in.seekg(0, std::ios::end) ? std::streamoff(in.tellg()) : -1;
    return end > 0 ? (u64)end : 0;
}

static string lastPart(const string &path) {
    const size_t at = path.find_last_of("/\\");
    return at == string::npos ? path : path.substr(at + 1);
}

// adds a name to TEXT and returns its place, or 0 when there are far too many
static u32 keep(string &text, const string &name) {
    if (name.empty() || text.size() > 400000000)
        return 0;
    const u32 at = (u32)text.size();
    text += name;
    text += '\0';
    return at;
}

// The last entry of a sorted list that is not behind RVA. Linkers fold functions with the same code into one,
// then the first of those counts.
template <class T> static const T *upTo(const vector<T> &all, u32 rva) {
    auto it = std::upper_bound(all.begin(), all.end(), rva, [](u32 v, auto &x) { return v < x.at; });
    if (it == all.begin())
        return nullptr;
    const u32 at = (--it)->at;
    return &*std::lower_bound(all.begin(), it, at, [](auto &x, u32 v) { return x.at < v; });
}

const Symbols::Piece *Symbols::piece(u32 rva) const {
    const Piece *p = upTo(pieces, rva);
    return p && rva - p->at < p->size ? p : nullptr;
}

template <class T> static void order(vector<T> &all) {
    std::stable_sort(all.begin(), all.end(), [](auto &x, auto &y) { return x.at < y.at; });
}

void Symbols::load(const Image &image, const Place &place, const fs::path &folder) {
    for (auto &x : image.s)
        sections.push_back(x.va);
    if (pdbOf(image, place, folder))
        return;
    starts.clear();
    pieces.clear();
    modules.clear();
    if (coff(image, place))
        fault.clear();
}

bool Symbols::pdbOf(const Image &image, const Place &place, const fs::path &folder) {
    // the debug directory names the .pdb file and the build it belongs to
    for (u32 k = 0; k < 32 && k < image.dir[6][1] / 28; k++) {
        const u32 entry = image.dir[6][0] + 28 * k;
        u32 type = 0, size = 0, at = 0, age = 0;
        const u8 *id = nullptr;
        if (!image.rd(entry + 12, type) || type != 2 || !image.rd(entry + 16, size) ||
            !image.rd(entry + 20, at) || size < 25 || !(id = image.at(at, 24)) || memcmp(id, "RSDS", 4))
            continue;
        memcpy(&age, id + 20, 4);
        wanted = lastPart(image.str(at + 24));
        string end = wanted.size() > 4 ? wanted.substr(wanted.size() - 4) : "";
        for (char &c : end)
            c = (char)tolower((unsigned char)c);
        if (end != ".pdb" || wanted.find(':') != string::npos || printable(wanted) != wanted) {
            wanted.clear();
            continue;
        }
        vector<Place> places;
        if (Place next; place.sibling(wanted, next))
            places.push_back(std::move(next));
        if (Place other; !folder.empty() && Place(folder / "any").sibling(wanted, other))
            places.push_back(std::move(other));
        for (auto &p : places) {
            const char *problem = pdb(p, id + 4, age);
            fault = problem ? problem : "";
            if (!problem)
                return true;
        }
        return false;
    }
    return false;
}

// The table of symbols that the linkers of MinGW leave in a program: one entry of 18 bytes for each, and long
// names behind them
bool Symbols::coff(const Image &image, const Place &place) {
    if (!image.symbols)
        return false;
    const auto opened = place.open();
    if (!opened)
        return false;
    std::istream &file = *opened;
    const u64 end = sizeOf(file), names_ = image.symbolTable + u64(image.symbols) * 18;
    u32 bytes = 0;
    if (names_ + 4 > end || !file.seekg((std::streamoff)names_) || !file.read((char *)&bytes, 4) ||
        bytes < 4 || names_ + bytes > end || u64(image.symbols) * 18 + bytes > 1000000000)
        return false;
    vector<u8> all(size_t(names_ - image.symbolTable) + bytes);
    if (!file.seekg(image.symbolTable) || !file.read((char *)all.data(), (std::streamsize)all.size()))
        return false;
    const u64 behind = u64(image.symbols) * 18;
    u32 source = 0;
    // GCC writes the name of the source file in front of what is from it, Clang behind it. What is from Clang
    // begins with ".text" and has "@feat.00" in it.
    size_t begin[2]{}, from[2]{};
    bool last = false;
    for (u64 k = 0; k < image.symbols;) {
        const u8 *p = &all[k * 18];
        u32 value = 0;
        i16 section = 0;
        u16 type = 0;
        memcpy(&value, p + 8, 4);
        memcpy(&section, p + 12, 2);
        memcpy(&type, p + 14, 2);
        const u8 kind = p[16], more = p[17];
        const u8 *extra = more && k + 1 < image.symbols ? p + 18 : nullptr;
        if (kind == 103) { // the source file of what follows, its name takes the entries behind this one
            string name;
            for (u64 at = (k + 1) * 18; at < std::min<u64>(k + 1 + more, image.symbols) * 18 && all[at]; at++)
                name += (char)all[at];
            source = keep(text, lastPart(name));
            if (last) {
                for (size_t j = from[0]; j < starts.size(); j++)
                    starts[j].file = source;
                for (size_t j = from[1]; j < pieces.size(); j++)
                    pieces[j].module = source;
                source = 0;
                last = false;
                begin[0] = starts.size(), begin[1] = pieces.size();
            }
        } else if ((kind == 2 || kind == 3) && section > 0 && (size_t)section <= image.s.size() &&
                   image.s[section - 1].x) {
            const u32 at = image.s[section - 1].va + value;
            u32 place = 0, size = 0;
            memcpy(&place, p + 4, 4);
            string name;
            if (u32 zero = 1; memcpy(&zero, p, 4), !zero)
                name = place < bytes ? textAt(all, behind + place) : "";
            else
                for (int j = 0; j < 8 && p[j]; j++)
                    name += (char)p[j];
            if (kind == 3 && !type && extra && !name.empty() && name[0] == '.') { // a part of an object file
                memcpy(&size, extra, 4);
                if (name == ".text")
                    begin[0] = starts.size(), begin[1] = pieces.size();
                if (size)
                    pieces.push_back({at, size, source});
            } else if (name == "runtime.text")
                go = true;
            else if (!name.empty() && name[0] != '.')
                // the names of assembly code and of the linker stand behind all files
                starts.push_back({at, keep(text, name), type == 0x20 || kind == 3 ? source : 0});
        }
        if (kind == 3 && !memcmp(p, "@feat.00", 8)) {
            last = true;
            std::copy(begin, begin + 2, from);
        }
        k += 1 + more;
    }
    order(starts);
    order(pieces);
    return found();
}

// Bytes FROM to FROM + BYTES of a stream. The blocks of a stream lie anywhere in the file.
bool Symbols::stream(u32 number, u32 from, u32 bytes, vector<u8> &out) const {
    out.clear();
    if (number >= sizes.size() || u64(from) + bytes > sizes[number])
        return false;
    out.resize(bytes);
    for (u64 done = 0; done < bytes;) {
        const u64 at = from + done, part = std::min<u64>(bytes - done, block - at % block);
        const u64 place = u64(blocks[first[number] + at / block]) * block + at % block;
        in->clear();
        if (place + part > length || !in->seekg((std::streamoff)place) ||
            !in->read((char *)&out[done], (std::streamsize)part))
            return false;
        done += part;
    }
    return true;
}

bool Symbols::address(u32 section, u32 offset, u32 &rva) const {
    if (!section || section > sections.size() || offset > 0x7fffffff)
        return false;
    rva = sections[section - 1] + offset;
    return true;
}

// What is wrong with it, or null
const char *Symbols::pdb(const Place &place, const u8 *id, u32 age) {
    static const char *const damaged = "is damaged";
    starts.clear();
    pieces.clear();
    modules.clear();
    in = place.open();
    if (!in)
        return "cannot be read";
    length = sizeOf(*in);
    if (place.package && length > 600000000) // it would have to be unpacked into memory
        return "is too large for reading it inside of a package";
    static const char sign[] = "Microsoft C/C++ MSF 7.00\r\n\x1a"
                               "DS\0\0";
    vector<u8> head(56);
    if (length < head.size() || !in->seekg(0) ||
        !in->read((char *)head.data(), (std::streamsize)head.size()) || memcmp(head.data(), sign, 32))
        return "is in a form that is not read";
    u32 bytes = 0, map = 0;
    take(head, 32, block);
    take(head, 44, bytes);
    take(head, 52, map);
    // no real one has a directory or a list of object files as large as this
    constexpr u32 most = 200000000;
    if (bytes > most || block < 512 || block > 65536 || block & (block - 1) || bytes < 4 || bytes > length ||
        u64(map) * block > length)
        return damaged;
    // the directory is a stream as well, and its blocks are listed at MAP
    const u32 count = (bytes + block - 1) / block;
    blocks.assign(count, 0);
    if (!in->seekg((std::streamoff)(u64(map) * block)) ||
        !in->read((char *)blocks.data(), (std::streamsize)count * 4))
        return damaged;
    sizes = {bytes};
    first = {0};
    vector<u8> list;
    if (!stream(0, 0, bytes, list))
        return damaged;
    u32 streams = 0;
    take(list, 0, streams);
    if (streams > 65535 || 4 + 4 * u64(streams) > bytes)
        return damaged;
    sizes.assign(streams, 0);
    first.assign(streams, 0);
    blocks.assign((bytes - 4 - 4 * streams) / 4, 0);
    if (!blocks.empty())
        memcpy(blocks.data(), &list[4 + 4 * streams], blocks.size() * 4);
    u64 used = 0;
    for (u32 k = 0; k < streams; k++) {
        take(list, 4 + 4 * k, sizes[k]);
        if (sizes[k] == ~0u)
            sizes[k] = 0;
        first[k] = (u32)used;
        used += (u64(sizes[k]) + block - 1) / block;
        if (sizes[k] > length || used > blocks.size())
            return damaged;
    }
    // stream 1: which build it belongs to, and the numbers of streams with a name
    vector<u8> info, lists, some;
    if (sizes.size() < 4 || sizes[1] < 28 || sizes[1] > 10000000 || !stream(1, 0, sizes[1], info))
        return damaged;
    if (memcmp(&info[12], id, 16))
        return "belongs to another build";
    u32 text1 = 0, words = 0, named = 0;
    take(info, 28, text1);
    u64 at = 32 + u64(text1);
    take(info, at, named);
    take(info, at + 8, words); // two sets of bits, then pairs of a name and a number
    at += 12 + 4 * u64(words);
    take(info, at, words);
    at += 4 + 4 * u64(words);
    for (u32 k = 0; k < named && k < 1000; k++, at += 8) {
        u32 place = 0, number = 0;
        if (!take(info, at, place) || !take(info, at + 4, number))
            break;
        if (textAt(info, 32 + u64(place)) == "/names" && number < sizes.size() && sizes[number] > 12 &&
            sizes[number] < 200000000)
            stream(number, 12, sizes[number] - 12, names);
    }
    // stream 3: the object files, and which part of the program each one is
    if (sizes[3] < 64 || !stream(3, 0, 64, info))
        return damaged;
    u32 newer = 0, moduleBytes = 0, pieceBytes = 0;
    u16 symbols = 0;
    take(info, 8, newer);
    take(info, 20, symbols);
    take(info, 24, moduleBytes);
    take(info, 28, pieceBytes);
    if (newer != age) // each link that adds to the same file counts one up
        return "belongs to another build";
    if (moduleBytes > most || pieceBytes > most || 64 + u64(moduleBytes) + pieceBytes > sizes[3] ||
        !stream(3, 64, moduleBytes, lists))
        return damaged;
    for (u64 o = 0; o + 64 < lists.size() && modules.size() < 65536;) {
        Module m;
        u16 number = 0;
        take(lists, o + 34, number);
        take(lists, o + 36, m.symbols);
        take(lists, o + 40, m.c11);
        take(lists, o + 44, m.c13);
        m.stream = number;
        string text2[2];
        o += 64;
        for (auto &s : text2) {
            while (o < lists.size() && lists[o])
                s += (char)lists[o++];
            o++;
        }
        o = (o + 3) & ~u64(3);
        m.object = lastPart(text2[0]);
        if (text2[0] != text2[1])
            m.library = lastPart(text2[1]);
        modules.push_back(std::move(m));
    }
    u32 version = 0;
    if (pieceBytes >= 4 && stream(3, 64 + moduleBytes, pieceBytes, lists) && take(lists, 0, version)) {
        const u32 step = version == 0xf12eba2d ? 28 : version == 0xf13151e4 ? 32 : 0;
        for (u64 o = 4; step && o + step <= lists.size(); o += step) {
            u16 section = 0, module = 0;
            u32 offset = 0, size = 0, flags = 0, rva = 0;
            take(lists, o, section);
            take(lists, o + 4, offset);
            take(lists, o + 8, size);
            take(lists, o + 12, flags);
            take(lists, o + 16, module);
            if (flags & 0x20000000 && size && module < modules.size() && address(section, offset, rva))
                pieces.push_back({rva, size, module});
        }
        order(pieces);
    }
    // the public names, for programs whose .pdb file has no more than those
    if (symbols < sizes.size() && sizes[symbols] < 500000000 && stream(symbols, 0, sizes[symbols], some))
        for (u64 o = 0; o + 4 <= some.size();) {
            u16 size = 0, kind = 0, section = 0;
            u32 flags = 0, offset = 0, rva = 0;
            take(some, o, size);
            take(some, o + 2, kind);
            if (kind == 0x110e && size >= 14 && take(some, o + 4, flags) && take(some, o + 8, offset) &&
                take(some, o + 12, section) && flags & 2 && address(section, offset, rva))
                starts.push_back({rva, keep(text, textAt(some, o + 14, o + 2 + size)), 0});
            if (size < 2)
                break;
            o += 2 + u64(size);
        }
    order(starts);
    return found() ? nullptr : "has no names";
}

// The functions and lines of one object file
const Symbols::Read &Symbols::detail(u32 number) const {
    if (auto it = details.find(number); it != details.end())
        return it->second;
    Read &r = details[number];
    r.text.assign(1, '\0');
    auto &m = modules[number];
    const u64 all = u64(m.symbols) + m.c11 + m.c13;
    vector<u8> raw;
    if (m.stream >= sizes.size() || all > sizes[m.stream] || (spent += all) > 200000000 ||
        !stream(m.stream, 0, (u32)all, raw))
        return r;
    for (u64 o = 4; o + 4 <= m.symbols;) {
        u16 size = 0, kind = 0, section = 0;
        u32 offset = 0, rva = 0;
        take(raw, o, size);
        take(raw, o + 2, kind);
        // S_GPROC32, S_LPROC32 and the same with another kind of type number
        if ((kind == 0x1110 || kind == 0x110f || kind == 0x1146 || kind == 0x1147) && size >= 37 &&
            take(raw, o + 32, offset) && take(raw, o + 36, section) && address(section, offset, rva))
            r.functions.push_back({rva, keep(r.text, textAt(raw, o + 39, o + 2 + size)), 0});
        if (size < 2)
            break;
        o += 2 + u64(size);
    }
    order(r.functions);
    const u64 begin = u64(m.symbols) + m.c11;
    u64 files = 0;
    auto parts = [&](u32 wantedKind, auto &&use) {
        for (u64 o = begin; o + 8 <= raw.size();) {
            u32 kind = 0, size = 0;
            take(raw, o, kind);
            take(raw, o + 4, size);
            if (kind == wantedKind)
                use(o + 8, std::min<u64>(o + 8 + size, raw.size()));
            o += 8 + ((u64(size) + 3) & ~u64(3));
        }
    };
    parts(0xf4, [&](u64 from, u64) { files = from; });
    parts(0xf2, [&](u64 from, u64 to) {
        u32 offset = 0, bytes = 0, rva = 0;
        u16 section = 0;
        if (!take(raw, from, offset) || !take(raw, from + 4, section) || !take(raw, from + 8, bytes) ||
            !address(section, offset, rva))
            return;
        for (u64 o = from + 12; o + 12 <= to;) { // one block for each source file
            u32 file = 0, count = 0, size = 0, name = 0;
            take(raw, o, file);
            take(raw, o + 4, count);
            take(raw, o + 8, size);
            take(raw, files + file, name);
            for (u64 k = 0; k < count && 12 + 8 * k + 8 <= size && o + 12 + 8 * k + 8 <= to; k++) {
                u32 at = 0, line = 0, next = bytes;
                take(raw, o + 12 + 8 * k, at);
                take(raw, o + 16 + 8 * k, line);
                if (k + 1 < count)
                    take(raw, o + 20 + 8 * k, next);
                line &= 0xffffff;
                if (files && next > at && line < 0xf00000) // larger ones mean "no line"
                    r.lines.push_back({rva + at, rva + next, line, name});
            }
            if (size < 12)
                break;
            o += size;
        }
    });
    order(r.lines);
    return r;
}

Origin Symbols::at(u32 rva) const {
    Origin o;
    const Piece *p = piece(rva);
    if (modules.empty()) { // MinGW
        if (auto s = upTo(starts, rva)) {
            o.function = &text[s->name];
            if (s->file)
                o.source = &text[s->file];
        }
        if (p && p->module)
            o.source = &text[p->module];
        // Go: "crypto/aes.(*aesCipherAsm).Encrypt" is in the package crypto/aes
        if (const size_t slash = o.function.rfind('/', o.function.find('(')); go)
            o.source = o.function.substr(0, o.function.find('.', slash == string::npos ? 0 : slash));
        return o;
    }
    if (!p)
        return o;
    o.object = modules[p->module].object;
    o.library = modules[p->module].library;
    const Read &r = detail(p->module);
    const Start *s = upTo(r.functions, rva);
    if (s && s->at >= p->at)
        o.function = &r.text[s->name];
    else if (s = upTo(starts, rva); s && s->at >= p->at)
        o.function = &text[s->name];
    if (const Line *l = upTo(r.lines, rva); l && rva < l->end) {
        o.source = lastPart(textAt(names, l->file));
        o.line = l->line;
    }
    return o;
}

string Symbols::name(u32 rva) const {
    if (const Piece *p = modules.empty() ? nullptr : piece(rva)) {
        const Read &r = detail(p->module);
        if (auto s = upTo(r.functions, rva); s && s->at == rva)
            return &r.text[s->name];
    }
    auto s = upTo(starts, rva);
    return s && s->at == rva ? &text[s->name] : "";
}
