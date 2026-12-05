#include "AnalysisCache.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>
#include <vector>

namespace dj {

namespace {

std::mutex gDirMutex;
std::string gDir;
std::mutex gFileMutex;

constexpr char kMagic[4] = {'D', 'J', 'A', '1'};

struct Stamp {
    long long size = -1;
    long long mtime = 0;
    bool ok = false;
};

std::string dirCopy() {
    std::lock_guard<std::mutex> lock(gDirMutex);
    return gDir;
}

uint64_t fnv1a(const std::string& s) {
    uint64_t h = 1469598103934665603ULL;
    for (unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    return h;
}

std::string cachePath(const std::string& dir, const std::string& trackPath) {
    char name[40];
    std::snprintf(name, sizeof name, "%016llx.dja",
                  static_cast<unsigned long long>(fnv1a(trackPath)));
    return dir + "/" + name;
}

Stamp stampOf(const std::string& path) {
    namespace fs = std::filesystem;
    Stamp s;
    std::error_code ec;
    const uintmax_t sz = fs::file_size(path, ec);
    if (ec) return s;
    const auto mt = fs::last_write_time(path, ec);
    if (ec) return s;
    s.size = static_cast<long long>(sz);
    s.mtime = static_cast<long long>(mt.time_since_epoch().count());
    s.ok = true;
    return s;
}

template <typename T>
void wr(std::ofstream& f, const T& v) {
    f.write(reinterpret_cast<const char*>(&v), sizeof(T));
}

template <typename T>
bool rd(std::ifstream& f, T& v) {
    f.read(reinterpret_cast<char*>(&v), sizeof(T));
    return static_cast<bool>(f);
}

bool readCache(const std::string& file, std::string& trackPath,
               long long& sizeOut, long long& mtimeOut, Analysis& a) {
    std::ifstream f(file, std::ios::binary);
    if (!f) return false;
    char magic[4];
    if (!f.read(magic, 4) || std::memcmp(magic, kMagic, 4) != 0) return false;

    uint32_t pathLen = 0, keyLen = 0, beatCount = 0, dbCount = 0;
    int32_t dbOffset = 0;
    double bpm = 0.0, gridBpm = 0.0;
    if (!rd(f, pathLen) || pathLen > (1u << 20)) return false;
    trackPath.resize(pathLen);
    if (pathLen) f.read(&trackPath[0], pathLen);
    if (!f) return false;
    if (!rd(f, sizeOut) || !rd(f, mtimeOut) || !rd(f, bpm)) return false;
    if (!rd(f, keyLen) || keyLen > (1u << 20)) return false;
    a.key.resize(keyLen);
    if (keyLen) f.read(&a.key[0], keyLen);
    if (!f) return false;
    if (!rd(f, gridBpm) || !rd(f, dbOffset)) return false;
    if (!rd(f, beatCount) || beatCount > (1u << 24)) return false;
    a.grid.beats.resize(beatCount);
    for (uint32_t i = 0; i < beatCount; ++i)
        if (!rd(f, a.grid.beats[i])) return false;
    if (!rd(f, dbCount) || dbCount != beatCount) return false;
    a.grid.downbeat.assign(dbCount, 0);
    for (uint32_t i = 0; i < dbCount; ++i)
        if (!rd(f, a.grid.downbeat[i])) return false;

    a.bpm = bpm;
    a.grid.bpm = gridBpm;
    a.grid.downbeatOffset = dbOffset;
    return true;
}

} // namespace

void AnalysisCache::configure(const std::string& dir) {
    std::lock_guard<std::mutex> lock(gDirMutex);
    gDir = dir;
    std::error_code ec;
    std::filesystem::create_directories(gDir, ec);
}

std::string AnalysisCache::directory() { return dirCopy(); }

bool AnalysisCache::load(const std::string& trackPath, Analysis& out) {
    const std::string dir = dirCopy();
    if (dir.empty() || trackPath.empty()) return false;
    const Stamp cur = stampOf(trackPath);
    if (!cur.ok) return false;

    std::lock_guard<std::mutex> lock(gFileMutex);
    std::string cachedPath;
    long long csize = 0, cmtime = 0;
    Analysis a;
    if (!readCache(cachePath(dir, trackPath), cachedPath, csize, cmtime, a))
        return false;
    if (cachedPath != trackPath) return false;
    if (csize != cur.size || cmtime != cur.mtime) return false;
    out = std::move(a);
    return out.bpm > 0.0;
}

bool AnalysisCache::save(const std::string& trackPath, const Analysis& in) {
    const std::string dir = dirCopy();
    if (dir.empty() || trackPath.empty() || in.bpm <= 0.0) return false;
    const Stamp st = stampOf(trackPath);
    if (!st.ok) return false;

    std::lock_guard<std::mutex> lock(gFileMutex);
    const std::string file = cachePath(dir, trackPath);
    const std::string tmp = file + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f.write(kMagic, 4);
        const uint32_t pathLen = static_cast<uint32_t>(trackPath.size());
        wr(f, pathLen);
        f.write(trackPath.data(), trackPath.size());
        wr(f, st.size);
        wr(f, st.mtime);
        wr(f, in.bpm);
        const uint32_t keyLen = static_cast<uint32_t>(in.key.size());
        wr(f, keyLen);
        f.write(in.key.data(), in.key.size());
        wr(f, in.grid.bpm);
        const int32_t dbOffset = in.grid.downbeatOffset;
        wr(f, dbOffset);
        const uint32_t beatCount = static_cast<uint32_t>(in.grid.beats.size());
        wr(f, beatCount);
        for (double b : in.grid.beats) wr(f, b);
        const uint32_t dbCount = static_cast<uint32_t>(in.grid.downbeat.size());
        wr(f, dbCount);
        for (unsigned char d : in.grid.downbeat) wr(f, d);
        f.close();
        if (!f) return false;
    }
    std::error_code ec;
    std::filesystem::rename(tmp, file, ec);
    if (ec) {
        std::filesystem::remove(tmp, ec);
        return false;
    }
    return true;
}

void AnalysisCache::loadBpmIndex(std::unordered_map<std::string, double>& out) {
    const std::string dir = dirCopy();
    if (dir.empty()) return;
    std::error_code ec;
    std::lock_guard<std::mutex> lock(gFileMutex);
    for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
        if (ec) { ec.clear(); continue; }
        if (!e.is_regular_file()) continue;
        if (e.path().extension() != ".dja") continue;
        std::string path;
        long long csize = 0, cmtime = 0;
        Analysis a;
        if (!readCache(e.path().string(), path, csize, cmtime, a)) continue;
        if (a.bpm <= 0.0) continue;
        const Stamp cur = stampOf(path);
        if (!cur.ok || cur.size != csize || cur.mtime != cmtime) continue;
        out[path] = a.bpm;
    }
}

} // namespace dj
