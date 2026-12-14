#include "ExtPackage.h"

#include "Sha256.h"

#include "WDL/zlib/zlib.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <set>
#include <system_error>

namespace fs = std::filesystem;

namespace orc::ext {
namespace {

uint16_t u16(const std::string& s, std::size_t at)
{
    return static_cast<uint16_t>(static_cast<unsigned char>(s[at]) | (static_cast<unsigned char>(s[at + 1]) << 8));
}

uint32_t u32(const std::string& s, std::size_t at)
{
    return static_cast<uint32_t>(u16(s, at)) | (static_cast<uint32_t>(u16(s, at + 2)) << 16);
}

void put16(std::string& s, uint32_t v)
{
    s.push_back(static_cast<char>(v & 0xff));
    s.push_back(static_cast<char>((v >> 8) & 0xff));
}

void put32(std::string& s, uint32_t v)
{
    put16(s, v & 0xffff);
    put16(s, v >> 16);
}

constexpr uint32_t kLocal = 0x04034b50, kCentral = 0x02014b50, kEnd = 0x06054b50;

std::string lower(std::string s)
{
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// What the Finder adds to a zip it makes: skipped, not refused.
bool finderNoise(const std::string& name)
{
    if (name.compare(0, 9, "__MACOSX/") == 0) return true;
    const std::size_t slash = name.rfind('/');
    return name.substr(slash == std::string::npos ? 0 : slash + 1) == ".DS_Store";
}

bool inflateRaw(const std::string& in, std::size_t want, std::string& out)
{
    out.assign(want, '\0');
    z_stream z{};
    if (inflateInit2(&z, -MAX_WBITS) != Z_OK) return false;
    z.next_in   = reinterpret_cast<Bytef*>(const_cast<char*>(in.data()));
    z.avail_in  = static_cast<uInt>(in.size());
    z.next_out  = reinterpret_cast<Bytef*>(out.empty() ? nullptr : &out[0]);
    z.avail_out = static_cast<uInt>(want);
    int r = inflate(&z, Z_FINISH);
    // An empty file deflates to a few bytes that still end the stream.
    if (r == Z_BUF_ERROR && want == 0 && z.avail_in == 0) r = Z_STREAM_END;
    const bool ok = r == Z_STREAM_END && z.total_out == want;
    inflateEnd(&z);
    return ok;
}

std::string deflateRaw(const std::string& in)
{
    z_stream z{};
    if (deflateInit2(&z, 9, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK) return {};
    std::string out(deflateBound(&z, static_cast<uLong>(in.size())), '\0');
    z.next_in   = reinterpret_cast<Bytef*>(const_cast<char*>(in.data()));
    z.avail_in  = static_cast<uInt>(in.size());
    z.next_out  = reinterpret_cast<Bytef*>(&out[0]);
    z.avail_out = static_cast<uInt>(out.size());
    const int r = deflate(&z, Z_FINISH);
    out.resize(z.total_out);
    deflateEnd(&z);
    return r == Z_STREAM_END ? out : std::string();
}

uint32_t crcOf(const std::string& s)
{
    return static_cast<uint32_t>(crc32(0L, reinterpret_cast<const Bytef*>(s.data()), static_cast<uInt>(s.size())));
}

} // namespace

bool readPackage(const std::string& zip, std::vector<PackFile>& out, std::string& err, PackLimits lim)
{
    out.clear();
    // The end record: the last 22 bytes plus a comment of up to 65535.
    if (zip.size() < 22) { err = "not a zip file"; return false; }
    std::size_t end = std::string::npos;
    const std::size_t lowest = zip.size() > 22 + 65535 ? zip.size() - 22 - 65535 : 0;
    for (std::size_t at = zip.size() - 22 + 1; at-- > lowest;)
        if (u32(zip, at) == kEnd && at + 22 + u16(zip, at + 20) == zip.size()) { end = at; break; }
    if (end == std::string::npos) { err = "not a zip file"; return false; }
    const uint16_t disk = u16(zip, end + 4), cdDisk = u16(zip, end + 6);
    const uint16_t here = u16(zip, end + 8), count = u16(zip, end + 10);
    const uint32_t cdSize = u32(zip, end + 12), cdAt = u32(zip, end + 16);
    if (count == 0xffff || cdSize == 0xffffffffu || cdAt == 0xffffffffu) { err = "zip64 is not supported"; return false; }
    if (disk != 0 || cdDisk != 0 || here != count) { err = "a zip in several parts"; return false; }
    if (static_cast<uint64_t>(cdAt) + cdSize > end) { err = "the zip's directory is broken"; return false; }
    if (count > lim.files) { err = "more than " + std::to_string(lim.files) + " files"; return false; }

    std::set<std::string> seen;
    std::size_t total = 0, at = cdAt;
    for (uint16_t i = 0; i < count; ++i) {
        if (at + 46 > static_cast<std::size_t>(cdAt) + cdSize || u32(zip, at) != kCentral) {
            err = "the zip's directory is broken";
            return false;
        }
        const uint16_t madeBy = u16(zip, at + 4), flags = u16(zip, at + 8), method = u16(zip, at + 10);
        const uint32_t crc = u32(zip, at + 16), csize = u32(zip, at + 20), usize = u32(zip, at + 24);
        const uint16_t nameLen = u16(zip, at + 28), extraLen = u16(zip, at + 30), commentLen = u16(zip, at + 32);
        const uint32_t attr = u32(zip, at + 38), local = u32(zip, at + 42);
        if (at + 46 + nameLen > zip.size()) { err = "the zip's directory is broken"; return false; }
        const std::string name = zip.substr(at + 46, nameLen);
        at += 46 + static_cast<std::size_t>(nameLen) + extraLen + commentLen;

        if (flags & 1) { err = "encrypted: " + name; return false; }
        if (csize == 0xffffffffu || usize == 0xffffffffu || local == 0xffffffffu) {
            err = "zip64 is not supported";
            return false;
        }
        if (finderNoise(name)) continue;
        const bool folder = !name.empty() && name.back() == '/';
        const std::string path = folder ? name.substr(0, name.size() - 1) : name;
        if (!safeRelativePath(path)) { err = "a path that is not allowed: " + name; return false; }
        for (std::size_t from = 0;;) {
            if (path[from] == '.') { err = "a hidden file: " + name; return false; }
            const std::size_t s = path.find('/', from);
            if (s == std::string::npos) break;
            from = s + 1;
        }
        if (path == "data" || path.compare(0, 5, "data/") == 0) {
            err = "data/ is the extension's own folder, not the package's: " + name;
            return false;
        }
        // A link: unix attributes in the upper half, S_IFLNK.
        if ((madeBy >> 8) == 3 && ((attr >> 16) & 0170000) == 0120000) { err = "a link: " + name; return false; }
        if (folder) continue;
        if (!seen.insert(lower(path)).second) { err = "a file twice: " + name; return false; }
        if (usize > lim.fileBytes) { err = "a file larger than allowed: " + name; return false; }
        total += usize;
        if (total > lim.totalBytes) { err = "more bytes than allowed"; return false; }

        if (static_cast<uint64_t>(local) + 30 > cdAt || u32(zip, local) != kLocal) {
            err = "the zip is broken at " + name;
            return false;
        }
        const std::size_t data = local + 30 + static_cast<std::size_t>(u16(zip, local + 26)) + u16(zip, local + 28);
        if (static_cast<uint64_t>(data) + csize > cdAt) { err = "the zip is broken at " + name; return false; }
        PackFile f;
        f.path = path;
        if (method == 0) {
            if (csize != usize) { err = "the zip is broken at " + name; return false; }
            f.data = zip.substr(data, csize);
        } else if (method == 8) {
            if (!inflateRaw(zip.substr(data, csize), usize, f.data)) { err = "cannot unpack " + name; return false; }
        } else {
            err = "a compression ORC does not read: " + name;
            return false;
        }
        if (crcOf(f.data) != crc) { err = "the checksum does not match: " + name; return false; }
        out.push_back(std::move(f));
    }
    std::sort(out.begin(), out.end(), [](const PackFile& a, const PackFile& b) { return a.path < b.path; });
    return true;
}

std::string writePackage(std::vector<PackFile> files)
{
    std::sort(files.begin(), files.end(), [](const PackFile& a, const PackFile& b) { return a.path < b.path; });
    std::string zip, dir;
    // 1980-01-01 00:00, the first DOS date: the bytes depend on the files only.
    const uint16_t kTime = 0, kDate = (0 << 9) | (1 << 5) | 1;
    for (const PackFile& f : files) {
        const uint32_t crc = crcOf(f.data);
        std::string body = deflateRaw(f.data);
        uint16_t method = 8;
        if (body.empty() || body.size() >= f.data.size()) { body = f.data; method = 0; }
        const uint32_t local = static_cast<uint32_t>(zip.size());
        put32(zip, kLocal); put16(zip, 20); put16(zip, 0); put16(zip, method); put16(zip, kTime); put16(zip, kDate);
        put32(zip, crc); put32(zip, static_cast<uint32_t>(body.size())); put32(zip, static_cast<uint32_t>(f.data.size()));
        put16(zip, static_cast<uint32_t>(f.path.size())); put16(zip, 0);
        zip += f.path;
        zip += body;
        put32(dir, kCentral); put16(dir, (3 << 8) | 20); put16(dir, 20); put16(dir, 0); put16(dir, method);
        put16(dir, kTime); put16(dir, kDate); put32(dir, crc); put32(dir, static_cast<uint32_t>(body.size()));
        put32(dir, static_cast<uint32_t>(f.data.size())); put16(dir, static_cast<uint32_t>(f.path.size()));
        put16(dir, 0); put16(dir, 0); put16(dir, 0); put16(dir, 0);
        put32(dir, 0100644u << 16);   // a plain file, rw-r--r--
        put32(dir, local);
        dir += f.path;
    }
    const uint32_t cdAt = static_cast<uint32_t>(zip.size());
    zip += dir;
    put32(zip, kEnd); put16(zip, 0); put16(zip, 0);
    put16(zip, static_cast<uint32_t>(files.size())); put16(zip, static_cast<uint32_t>(files.size()));
    put32(zip, static_cast<uint32_t>(dir.size())); put32(zip, cdAt); put16(zip, 0);
    return zip;
}

bool checkPackage(const std::string& zip, const std::string& orcVersion, Manifest& m, std::vector<PackFile>& files,
                  std::string& err, PackLimits lim)
{
    if (!readPackage(zip, files, err, lim)) return false;
    const auto it = std::find_if(files.begin(), files.end(), [](const PackFile& f) { return f.path == "extension.json"; });
    if (it == files.end()) { err = "no extension.json at the top of the package"; return false; }
    if (!parseManifest(it->data, orcVersion, m, err)) return false;
    if (std::none_of(files.begin(), files.end(), [&](const PackFile& f) { return f.path == m.main; })) {
        err = "the package has no " + m.main;
        return false;
    }
    for (const std::string& c : m.permissions.companionFiles)
        if (std::none_of(files.begin(), files.end(), [&](const PackFile& f) { return f.path == c; })) {
            err = "the package has no " + c + " (its companion)";
            return false;
        }
    return true;
}

bool writeFolder(const std::vector<PackFile>& files, const std::string& dir, std::string& err)
{
    std::error_code ec;
    if (fs::exists(dir, ec)) { err = "already there: " + dir; return false; }
    if (!fs::create_directories(dir, ec)) { err = "cannot make " + dir; return false; }
    for (const PackFile& f : files) {
        const fs::path to = fs::path(dir) / fs::path(f.path);
        fs::create_directories(to.parent_path(), ec);
        std::ofstream o(to, std::ios::binary);
        o.write(f.data.data(), static_cast<std::streamsize>(f.data.size()));
        o.close();
        if (!o) {
            err = "cannot write " + f.path;
            fs::remove_all(dir, ec);
            return false;
        }
    }
    return true;
}

std::string sha256Hex(const std::string& bytes)
{
    unsigned char h[32];
    reasixty::sha256(bytes.data(), bytes.size(), h);
    static const char* hex = "0123456789abcdef";
    std::string out;
    for (unsigned char c : h) { out.push_back(hex[c >> 4]); out.push_back(hex[c & 15]); }
    return out;
}

} // namespace orc::ext
