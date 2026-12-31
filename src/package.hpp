// Files inside of packages: .zip and what is built on it (.nupkg, .whl, .vsix, .jar, .msix), .tar and
// .tar.gz. Nothing is written to the disk.
#pragma once
#include "pe.hpp"
#include <filesystem>
#include <istream>
#include <memory>
#include <unordered_map>

// The bytes of a file on the disk, or of a file that was in a package
class Bytes {
  public:
    explicit Bytes(std::filesystem::path path);
    explicit Bytes(string content);
    u64 size() const { return length; }
    // N bytes at AT, false when there are fewer
    bool read(u64 at, void *to, size_t n) const;
    std::unique_ptr<std::istream> open() const;

  private:
    std::filesystem::path path;
    std::shared_ptr<const string> content;
    u64 length = 0;
};

struct Packed { // a file in a package
    string name;
    u64 size = 0, at = 0, bytes = 0; // unpacked; place and size of its data in the package
    u32 sum = 0;                     // CRC-32, or 0
    u16 method = 0;                  // 0: as it is, 8: deflate
    bool locked = false, local = false;
};

class Package {
  public:
    // By the ending of its name
    static bool named(const string &name);
    // Reads the list of its files. FAULT says what is wrong when there is none.
    explicit Package(Bytes bytes);
    string fault;
    vector<Packed> files;
    // The content, unpacked while it is read. Null, with the reason in WHY, when it cannot be unpacked.
    std::unique_ptr<std::istream> open(const Packed &file, string &why) const;
    // by its whole name, whatever the case, or null
    const Packed *find(const string &name) const;

  private:
    Bytes bytes;
    std::unordered_map<string, size_t> names; // in small letters
    void add(Packed file);
    void gzip();
    void zip();
    void tar();
};

// Where a program is: a file, or a file in a package
struct Place {
    std::filesystem::path path;
    std::shared_ptr<const Package> package;
    size_t file = 0; // in the package

    Place() = default;
    Place(std::filesystem::path p) : path(std::move(p)) {}
    // null when it cannot be read, and WHY can say more
    std::unique_ptr<std::istream> open(string *why = nullptr) const;
    // Another file in the same folder. False when there is none.
    bool sibling(const string &name, Place &out) const;
};
