// Kerosene - Police Siren (Vehicle > Vehicle Modifications, 0.11.0): a police siren, lights and sound on any car or
// motorbike, run with the horn like a police car's. From Gamen0ut's pull request #70, reworked.
//
// How the game does it (found in game on 1.0.2.1 under larp, 2026-12-10, research\vehicles\NOTES.md):
//   - a police car is the plain model with a police preset; its siren isn't a native (none in this build sets it, and the
//     horn turning a police car's siren on and off calls no script native: traced), it comes with its parts;
//   - four parts every police preset shares (4FD248B1, E98F6CA0, ECEABCD5, 8B99F1D5, no known names) are the siren: put
//     on a plain off-road car with the game's own add routine (vmods::addPart, no kit check), its horn ran a siren, and
//     its look didn't change (the lightbar, livery and the rest are other parts). Also on a sedan and a motorbike.
// addPart takes the game's item definition, not the hash. Changes from #70:
//   - the definitions are taken from the game's mod item catalog first (vmods::findItems: the one the paint list reads,
//     an instant lookup), trusted only when the catalog's entry for one of the car's own parts is the very definition
//     the car holds; otherwise #70's scan finds them (around the car's own definitions, then their block, 8 MB a frame on
//     the worker fiber, about 2 s, once a session). The log says which way it went (`siren:` lines);
//   - the car is read again after the search (a 2 s search could outlive it, or its parts), and the parts are read with
//     guarded copies by vmods::parts itself, so presets and trackers got #70's speed-up too (VirtualQuery costs about
//     3 ms a call under larp);
//   - it builds in the simulator (the MSVC-only code is kept apart), and a refused part says how many went on.
#include "kerosene.h"

#include <algorithm>
#include <cstring>

namespace siren {

#if defined(_WIN32) && defined(_MSC_VER)
namespace {
constexpr uint32_t kParts[] = {0x4FD248B1u, 0xE98F6CA0u, 0xECEABCD5u, 0x8B99F1D5u};
constexpr int kCount = int(sizeof kParts / sizeof kParts[0]);
constexpr uint32_t kHashOff = 0x20;
constexpr uint64_t kTagAt8 = 0xFFFF;  // the low 16 bits of +0x08 of every item definition seen (the rest varies)
constexpr size_t kChunk = 0x10000, kPerFrame = size_t(8) << 20;
constexpr uintptr_t kNear = uintptr_t(128) << 20;  // read this far around the car's own definitions first
constexpr size_t kMaxBlock = size_t(4) << 30;
constexpr uint64_t kImageSize = 0x0B06D000;  // 1.0.2.1's image (vehmods.cpp checks it)

uint64_t g_defs[kCount] = {};
uint64_t g_imageLo = 0, g_imageHi = 0;  // the game's image: a definition's type points into it
bool g_busy = false;

// ---- guarded memory access. No C++ objects live in this function (SEH rules). ---------------------------------------
bool guardedCopy(void* dst, uintptr_t src, size_t n) {
    __try {
        memcpy(dst, reinterpret_cast<const void*>(src), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

int indexOf(uint32_t hash) {
    for (int i = 0; i < kCount; ++i) if (kParts[i] == hash) return i;
    return -1;
}

bool knownType(uint64_t t) { return t >= g_imageLo && t < g_imageHi; }

// def is still part `i`'s definition: a type in the game's image, the tag and the hash.
bool isDef(uint64_t def, int i) {
    uint64_t head[2] = {};
    uint32_t hash = 0;
    return def && guardedCopy(head, def, sizeof head) && guardedCopy(&hash, def + kHashOff, 4) && knownType(head[0]) &&
           (head[1] & 0xFFFF) == kTagAt8 && hash == kParts[i];
}

bool haveAll() {
    for (int i = 0; i < kCount; ++i) if (!isDef(g_defs[i], i)) return false;
    return true;
}

// The catalog way: an entry per item definition. Trusted when the catalog's entry for one of the car's own parts is the
// definition the car holds (so its entries are the definitions addPart takes), and each found one checks out.
bool fromCatalog(const std::vector<vmods::Part>& car) {
    if (car.empty()) return false;
    const uint32_t probe = car.front().hash;
    uint32_t hashes[kCount + 1];
    for (int i = 0; i < kCount; ++i) hashes[i] = kParts[i];
    hashes[kCount] = probe;
    uint64_t found[kCount + 1] = {};
    if (!vmods::findItems(hashes, kCount + 1, found)) {
        util::log("siren: the item catalog couldn't be read");
        return false;
    }
    if (found[kCount] != car.front().def) {
        util::log("siren: the catalog's %08X is %llX, the car's %llX: not the definitions, searching", probe,
                  (unsigned long long)found[kCount], (unsigned long long)car.front().def);
        return false;
    }
    for (int i = 0; i < kCount; ++i)
        if (!isDef(found[i], i)) {
            util::log("siren: %08X isn't in the catalog as a definition (%llX)", kParts[i], (unsigned long long)found[i]);
            return false;
        }
    for (int i = 0; i < kCount; ++i) g_defs[i] = found[i];
    return true;
}

// Looks for the four in [lo, hi), committed readable memory only. Worker fiber: waits a frame every 8 MB.
void scanRange(uintptr_t lo, uintptr_t hi, std::vector<uint8_t>& buf, size_t& frame, size_t& total) {
    const DWORD readable = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE |
                           PAGE_EXECUTE_WRITECOPY;
    const uintptr_t own = reinterpret_cast<uintptr_t>(buf.data());
    uintptr_t at = lo;
    MEMORY_BASIC_INFORMATION mi{};
    while (at < hi && !haveAll() && VirtualQuery(reinterpret_cast<const void*>(at), &mi, sizeof mi)) {
        const uintptr_t rb = reinterpret_cast<uintptr_t>(mi.BaseAddress), re = std::min<uintptr_t>(rb + mi.RegionSize, hi);
        if (re <= at) break;
        const bool ok = mi.State == MEM_COMMIT && (mi.Protect & readable) && !(mi.Protect & (PAGE_GUARD | PAGE_NOACCESS));
        for (uintptr_t p = ok ? (at & ~uintptr_t(15)) : re; p < re; p += kChunk) {
            const size_t len = size_t(std::min<uintptr_t>(kChunk, re - p));
            // Not our own copy of what we just read: it holds the definitions too, and changes with the next chunk
            // (reading it made #70's first scan keep addresses inside the buffer and find nothing).
            if (p < own + kChunk && p + len > own) continue;
            if (!guardedCopy(buf.data(), p, len)) continue;
            for (size_t o = 0; o + kHashOff + 4 <= len; o += 16) {
                uint32_t hash;
                memcpy(&hash, &buf[o + kHashOff], 4);
                const int i = indexOf(hash);
                if (i < 0) continue;
                uint64_t tag;
                memcpy(&tag, &buf[o + 8], 8);
                if ((tag & 0xFFFF) != kTagAt8) continue;
                uint64_t type;
                memcpy(&type, &buf[o], 8);
                if (knownType(type) && !isDef(g_defs[i], i)) g_defs[i] = p + o;
            }
            frame += len;
            total += len;
            if (frame >= kPerFrame) { frame = 0; WAIT(0); }
        }
        at = re;
    }
}

// #70's way: near the car's own definitions first, then the rest of the blocks they sit in.
void scan(const std::vector<vmods::Part>& car) {
    std::vector<uint8_t> buf(kChunk);
    size_t frame = 0, total = 0;
    uintptr_t lo = UINTPTR_MAX, hi = 0;
    std::vector<std::pair<uintptr_t, uintptr_t>> blocks;  // the allocations the car's definitions sit in
    for (const auto& f : car) {
        lo = std::min<uintptr_t>(lo, f.def);
        hi = std::max<uintptr_t>(hi, f.def);
        MEMORY_BASIC_INFORMATION mi{};
        if (blocks.size() >= 4 || !VirtualQuery(reinterpret_cast<const void*>(f.def), &mi, sizeof mi)) continue;
        const uintptr_t ab = reinterpret_cast<uintptr_t>(mi.AllocationBase);
        bool seen = false;
        for (const auto& b : blocks) seen = seen || b.first == ab;
        if (!seen) blocks.push_back({ab, ab + kMaxBlock});
    }
    if (hi) scanRange(lo > kNear ? lo - kNear : 0x10000, hi + kNear, buf, frame, total);
    const size_t nearMb = total >> 20;
    for (const auto& b : blocks) if (!haveAll()) scanRange(b.first, b.second, buf, frame, total);
    util::log("siren: %d block(s), %llu MB read (%llu MB near the car's parts)", int(blocks.size()),
              (unsigned long long)(total >> 20), (unsigned long long)nearMb);
}

bool readCar(const Vehicle& v, vmods::Info* in, std::vector<vmods::Part>* parts) {
    return game::exists(v) && vmods::inspect(v, in) && in->compC1E && vmods::parts(*in, parts);
}

void addTo(Vehicle v) {
    vmods::Info in;
    std::vector<vmods::Part> now;
    if (!readCar(v, &in, &now)) return util::notify("Police Siren: can't read this vehicle's parts");
    if (!g_imageLo) {
        g_imageLo = reinterpret_cast<uint64_t>(getGameBase());
        g_imageHi = g_imageLo + kImageSize;
    }
    if (!haveAll()) {
        const double t0 = util::now();
        const bool catalog = fromCatalog(now);
        if (!catalog) {
            if (now.empty()) return util::notify("Police Siren: can't read this vehicle's parts");
            scan(now);
        }
        util::log("siren: definitions %s in %.1f s (%s)", haveAll() ? "found" : "NOT found", util::now() - t0,
                  catalog ? "the item catalog" : "a memory search");
        if (!haveAll()) return util::notify("Police Siren: the game's siren parts weren't found");
        // The search waited frames: the car may be gone, or its parts changed. Read it again.
        if (!readCar(v, &in, &now)) return util::notify("Police Siren: the vehicle is gone");
    }
    int added = 0, had = 0;
    for (int i = 0; i < kCount; ++i) {
        bool has = false;
        for (const auto& f : now) has = has || f.hash == kParts[i];
        if (has) { ++had; continue; }
        if (!vmods::addPart(in, g_defs[i])) {
            util::log("siren: the game refused %08X after %d added", kParts[i], added);
            return util::notify(i18n::tr("Police Siren: the game refused a part (%d of 4 on)").c_str(), had + added);
        }
        ++added;
    }
    util::log("siren: %d part(s) added, %d already on", added, had);
    util::notify(added ? "Police siren added: the horn turns it on and off" : "This vehicle already has a siren: use the horn");
}
}  // namespace

bool supported() { return getGameVersion() == KEROSENE_GAME_BUILD; }

void add(const Vehicle& v) {
    if (!supported()) return util::notify("Police Siren: needs game build 1.0.2.1");
    if (g_busy) return util::notify("Police Siren: a moment, still adding");
    g_busy = true;
    if (!jobs::post("police siren", [v] { addTo(v); g_busy = false; })) g_busy = false;
}

#else  // the simulator, and builds that aren't MSVC: no game memory to read
bool supported() { return false; }
void add(const Vehicle&) { util::notify("Police Siren: needs game build 1.0.2.1"); }
#endif

}  // namespace siren
