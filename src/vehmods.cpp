// Kerosene - vehicle parts, read through the game's own code (research; used by the lab command `vmod`).
//
// Why: the natives that fit / remove / read a vehicle's mod items (0xF8D9..., 0xBAF4..., 0x5F92...) ran from a plugin
// but changed nothing in the 2026-12-04 tests (research\paint\NOTES.md). Their stubs resolve the car and its
// "CVehicleModComponent" and quietly do nothing when either is missing, so a no-op could mean "this car has no
// component" rather than "the game blocks plugins". letilav0/VISE (MIT, plugins/vise-menu/src/scarlett_runtime.cpp)
// shows the game's own functions that resolve the car, find its mod component and read a slot. Calling those
// (read only) says which case it is. Same build only (PE timestamp 1794606036), every call under SEH, nothing
// written, and nothing runs unless the lab file asks.
#include "kerosene.h"

#include <cstring>

namespace vmods {

#if defined(_WIN32) && defined(_MSC_VER)
namespace {
constexpr uint32_t kImageSize = 0x0B06D000u;
constexpr uint64_t kEntityResolveRva = 0x007BA630;  // entity* (const guid16*)
constexpr uint64_t kVehicleResolveRva = 0x00D35050; // CVehicle* (const guid16*)
constexpr uint64_t kModCompRva = 0x04E681D0;        // CVehicleModComponent* (uint32 ecs handle), the one VISE reads through
constexpr uint64_t kModCompC1ERva = 0x04E68150;     // the same component through the ECS accessor
constexpr uint64_t kPartGetRva = 0x01244DC0;        // void (uint32* out, uint32 ecs handle, uint32 slot hash)
// The game's own "add this item to the car" (0.10.0): (CVehicleModComponent* via the ECS accessor, const item def*, uint32
// flag, bool). Applying a preset calls it for each new part (0x03815BE0, flag as given, then 1); it has no kit check,
// unlike the fit native. If the item is waiting to be taken off, adding it keeps it. Its first bytes are checked.
constexpr uint64_t kAddPartRva = 0x03D1E560;
const uint8_t kAddPartSig[] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53,
                               0x48, 0x81, 0xEC, 0x58, 0x04, 0x00, 0x00, 0x48, 0x89, 0xCE};
using AddPartFn = void(__fastcall*)(uint64_t comp, uint64_t def, uint32_t flag, uint8_t b);
// The paint catalog (0.10.2, PR #23 by Marek-Codex; offsets from letilav0/VISE, MIT, static research of this build):
// g_ModItemCatalog (+0x14 count, +0x18 u32 offsets into the item database) and g_ItemDatabaseBase. An entry is a mod
// item when its +0x19 byte is 1; +0x20 its hash; a paint when its meta (+0x10, slot hash at +0x0C) names a paint slot,
// or one of its traits (+0x50 table, ids from +0x71 x4, +0x2C total, +0x70 first) is 0x03, the paint trait.
constexpr uint64_t kItemDatabaseBaseRva = 0x0AB83EC0;
constexpr uint64_t kModItemCatalogRva = 0x0AB83EB8;
constexpr uint64_t kModItemSlotNative = 0xAC7E989CA0303B7Aull;   // (item) -> slot hash
constexpr uint64_t kPaintRgbNative = 0xCC9674C536710C5Cull;      // (item, int* r, int* g, int* b) -> bool
constexpr uint32_t kTraitPaint = 0x03u;
constexpr size_t kMaxPaintCandidates = 65536;

using ResolveFn = uint64_t(__fastcall*)(const void*);
using CompFn = uint64_t(__fastcall*)(uint32_t);
using PartGetFn = void(__fastcall*)(uint32_t*, uint32_t, uint32_t);

uint64_t g_base = 0;
int g_state = 0;

bool pointerLike(uint64_t p) { return p >= 0x10000ull && (p >> 47) == 0; }

bool readable(uint64_t p, size_t n) {
    if (p < 0x10000 || p + n < p) return false;
    MEMORY_BASIC_INFORMATION mi;
    for (uint64_t q = p & ~0xFFFull; q < p + n; q += 0x1000)
        if (!VirtualQuery(reinterpret_cast<void*>(q), &mi, sizeof(mi)) || mi.State != MEM_COMMIT ||
            (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) || !(mi.Protect & 0xEE))
            return false;
    return true;
}
bool peek(uint64_t p, void* out, size_t n) {
    if (!readable(p, n)) return false;
    memcpy(out, reinterpret_cast<const void*>(p), n);
    return true;
}
bool executable(uint64_t rva) {
    MEMORY_BASIC_INFORMATION mi;
    return VirtualQuery(reinterpret_cast<void*>(g_base + rva), &mi, sizeof(mi)) && mi.State == MEM_COMMIT &&
           (mi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY));
}

bool check() {
    if (g_state) return g_state > 0;
    g_state = -1;
    g_base = reinterpret_cast<uint64_t>(getGameBase());
    uint32_t pe = 0, stamp = 0, size = 0;
    if (!g_base || !peek(g_base + 0x3C, &pe, 4) || pe < 0x40 || pe > 0x1000 || !peek(g_base + pe + 8, &stamp, 4) ||
        !peek(g_base + pe + 0x18 + 0x38, &size, 4))
        return false;
    if (stamp != KEROSENE_GAME_BUILD || size != kImageSize) return false;
    for (uint64_t rva : {kEntityResolveRva, kVehicleResolveRva, kModCompRva, kModCompC1ERva, kPartGetRva})
        if (!executable(rva)) return false;
    g_state = 1;
    return true;
}

uint64_t guardedResolve(uint64_t rva, uint64_t a, uint64_t b) {
    alignas(16) uint64_t guid[2] = {a, b};
    __try {
        return reinterpret_cast<ResolveFn>(g_base + rva)(guid);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}
uint64_t guardedComp(uint64_t rva, uint32_t ecs) {
    __try {
        return reinterpret_cast<CompFn>(g_base + rva)(ecs);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}
bool guardedPartGet(uint32_t ecs, uint32_t slot, uint32_t* out) {
    *out = 0;
    __try {
        reinterpret_cast<PartGetFn>(g_base + kPartGetRva)(out, ecs, slot);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *out = 0;
        return false;
    }
}
}  // namespace

bool inspect(const Entity& veh, Info* out) {
    *out = Info{};
    if (!check()) return false;
    out->entity = guardedResolve(kEntityResolveRva, veh.a, veh.b);
    out->vehicle = guardedResolve(kVehicleResolveRva, veh.a, veh.b);
    const uint64_t at = out->vehicle ? out->vehicle : out->entity;
    uint32_t ecs = 0;
    if (at && peek(at + 0x9C, &ecs, 4)) out->ecs = ecs;
    if (out->ecs) {
        out->comp = guardedComp(kModCompRva, out->ecs);
        out->compC1E = guardedComp(kModCompC1ERva, out->ecs);
    }
    return true;
}

bool slot(const Info& info, uint32_t slotHash, uint32_t* out) {
    *out = 0;
    if (!check() || !info.ecs || !info.comp) return false;
    return guardedPartGet(info.ecs, slotHash, out);
}

// The mod kit the car was made with (CVehicleModComponent +0x2E0, fittedModKitHash: VISE player-swap-and-mods doc).
// A police car's parts belong to its kit, so a copy needs the kit before the parts.
uint32_t kit(const Info& info) {
    const uint64_t c = info.compC1E ? info.compC1E : info.comp;
    uint32_t k = 0;
    if (!check() || !c || !peek(c + 0x2E0, &k, 4)) return 0;
    return k;
}

namespace {
// Reads the fitted items in one guarded pass (no C++ objects here: __try can't unwind them). 0.11.0, from Gamen0ut's
// Police Siren (#70): peek's VirtualQuery per pointer costs about 3 ms a call under larp, so a car's 145 parts took a
// second that way; heap pointers the game's own component holds are read directly, a fault ending the read.
int guardedParts(uint64_t comp, uint64_t* defs, uint32_t* hashes, int cap) {
    __try {
        const uint32_t n = *reinterpret_cast<const uint32_t*>(comp + 0x304);
        const uint64_t arr = *reinterpret_cast<const uint64_t*>(comp + 0x308);
        if (n > uint32_t(cap) || (n && !pointerLike(arr))) return -1;
        for (uint32_t i = 0; i < n; ++i) {
            const uint64_t d = reinterpret_cast<const uint64_t*>(arr)[i];
            if (!pointerLike(d)) return -1;
            defs[i] = d;
            hashes[i] = *reinterpret_cast<const uint32_t*>(d + 0x20);
        }
        return int(n);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

// Every catalog entry is one of the game's item definitions (+0x19 is 1 for a mod item, +0x20 its hash): the address
// of the one with each hash, or 0.
bool guardedFindItems(const uint32_t* hashes, int n, uint64_t* out) {
    __try {
        const uint64_t cat = *reinterpret_cast<const uint64_t*>(g_base + kModItemCatalogRva);
        const uint64_t db = *reinterpret_cast<const uint64_t*>(g_base + kItemDatabaseBaseRva);
        if (!pointerLike(cat) || !pointerLike(db)) return false;
        const uint32_t count = *reinterpret_cast<const uint32_t*>(cat + 0x14);
        const uint64_t offsetsAt = *reinterpret_cast<const uint64_t*>(cat + 0x18);
        if (count == 0 || count > 262144 || !pointerLike(offsetsAt)) return false;
        const auto* offsets = reinterpret_cast<const uint32_t*>(offsetsAt);
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t off = offsets[i];
            if (!off) continue;
            const auto* e = reinterpret_cast<const uint8_t*>(db + off);
            if (e[0x19] != 1) continue;
            const uint32_t h = *reinterpret_cast<const uint32_t*>(e + 0x20);
            for (int k = 0; k < n; ++k) if (h == hashes[k] && !out[k]) out[k] = db + off;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
}  // namespace

// The parts fitted now: CVehicleModComponent +0x304 count, +0x308 array of item defs, each def's hash at +0x20 (the
// layout the game's apply-preset routine 0x03815BE0 walks).
bool parts(const Info& info, std::vector<Part>* out) {
    out->clear();
    if (!check() || !info.compC1E) return false;
    constexpr int kCap = 1024;
    std::vector<uint64_t> defs(kCap);
    std::vector<uint32_t> hashes(kCap);
    const int n = guardedParts(info.compC1E, defs.data(), hashes.data(), kCap);
    if (n < 0) return false;
    for (int i = 0; i < n; ++i) out->push_back({defs[size_t(i)], hashes[size_t(i)]});
    return true;
}

bool findItems(const uint32_t* hashes, int n, uint64_t* out) {
    for (int k = 0; k < n; ++k) out[k] = 0;
    return check() && guardedFindItems(hashes, n, out);
}

bool addPart(const Info& info, uint64_t def) {
    static int s_sig = 0;  // 0 unchecked, 1 matches, -1 doesn't
    if (!check() || !info.compC1E || !def) return false;
    if (!s_sig) {
        uint8_t got[sizeof kAddPartSig] = {};
        s_sig = peek(g_base + kAddPartRva, got, sizeof got) && memcmp(got, kAddPartSig, sizeof got) == 0 ? 1 : -1;
        if (s_sig < 0) util::log("vmods: the game's add-part routine isn't where 1.0.2.1 has it: parts can't be put back");
    }
    if (s_sig < 0) return false;
    __try {
        reinterpret_cast<AddPartFn>(g_base + kAddPartRva)(info.compC1E, def, 0, 1);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        s_sig = -1;  // never again this session
        util::log("vmods: the game's add-part routine faulted: switched off for this session");
        return false;
    }
}

namespace {
bool paintSlot(uint32_t s) { return s == 0xFDB508CBu || s == 0x96853611u || s == 0x5A3D8325u || s == 0x32A87BF6u; }
uint8_t toByte(int32_t v) { return uint8_t(v < 0 ? 0 : v > 255 ? 255 : v); }

// Walks the catalog under SEH (no C++ objects here: __try can't unwind them). The item hashes that are paints go to
// out (at most cap); *total is the catalog's size. False: the catalog couldn't be read.
bool guardedPaintHashes(uint32_t* out, size_t cap, size_t* found, uint32_t* total) {
    *found = 0;
    *total = 0;
    __try {
        const uint64_t cat = *reinterpret_cast<const uint64_t*>(g_base + kModItemCatalogRva);
        const uint64_t db = *reinterpret_cast<const uint64_t*>(g_base + kItemDatabaseBaseRva);
        if (!pointerLike(cat) || !pointerLike(db)) return false;
        const uint32_t count = *reinterpret_cast<const uint32_t*>(cat + 0x14);
        const uint64_t offsetsAt = *reinterpret_cast<const uint64_t*>(cat + 0x18);
        *total = count;
        if (count == 0 || count > 262144 || !pointerLike(offsetsAt)) return false;
        const auto* offsets = reinterpret_cast<const uint32_t*>(offsetsAt);
        for (uint32_t i = 0; i < count && *found < cap; ++i) {
            const uint32_t off = offsets[i];
            if (!off) continue;
            const auto* e = reinterpret_cast<const uint8_t*>(db + off);
            if (e[0x19] != 1) continue;  // not a mod item
            const uint32_t hash = *reinterpret_cast<const uint32_t*>(e + 0x20);
            if (!hash) continue;
            bool paint = false;
            const uint64_t meta = *reinterpret_cast<const uint64_t*>(e + 0x10);
            if (pointerLike(meta)) paint = paintSlot(*reinterpret_cast<const uint32_t*>(meta + 0x0C));
            if (!paint) {
                const uint32_t all = *reinterpret_cast<const uint32_t*>(e + 0x2C);
                const uint32_t first = e[0x70];
                const uint64_t traits = *reinterpret_cast<const uint64_t*>(e + 0x50);
                if (pointerLike(traits) && all > first && all - first <= 64) {
                    const auto* ids = reinterpret_cast<const uint32_t*>(traits + uint32_t(e[0x71]) * 4u);
                    for (uint32_t j = 0; j < all - first && !paint; ++j) paint = ids[j] == kTraitPaint;
                }
            }
            if (paint) out[(*found)++] = hash;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
}  // namespace

// Read once (a second or so of native calls the first time: ~4,000 paints in 1.0.2.1), on the UI fiber. A catalog that
// can't be read is tried again at most twice, then left empty for the session (the menu says so).
const std::vector<PaintItem>& paints() {
    static std::vector<PaintItem> list;
    static int tries = 0;
    static bool done = false;
    if (done || tries >= 3 || !check()) return list;
    ++tries;
    std::vector<uint32_t> hashes(kMaxPaintCandidates);
    size_t found = 0;
    uint32_t total = 0;
    if (!guardedPaintHashes(hashes.data(), hashes.size(), &found, &total) || total == 0) {
        util::log("vmods: the paint catalog couldn't be read (try %d of 3: %u entries, %zu paints)", tries, total, found);
        return list;
    }
    done = true;
    if (!nativeExists(kPaintRgbNative) || !nativeExists(kModItemSlotNative)) {
        util::log("vmods: the paint natives aren't in this game: no paint catalog");
        return list;
    }
    size_t perSlot[4] = {};
    list.reserve(found);
    for (size_t i = 0; i < found; ++i) {
        const uint32_t h = hashes[i];
        alignas(16) int32_t r = 0, g = 0, b = 0;
        nativeInit(kPaintRgbNative);
        nativePush64(h);
        nativePush64(reinterpret_cast<uint64_t>(&r));
        nativePush64(reinterpret_cast<uint64_t>(&g));
        nativePush64(reinterpret_cast<uint64_t>(&b));
        if ((nativeCall()[0] & 0xFF) == 0) continue;  // no colour: not a purchasable paint
        nativeInit(kModItemSlotNative);
        nativePush64(h);
        const uint32_t slot = uint32_t(nativeCall()[0]);
        if (!paintSlot(slot)) continue;
        list.push_back({h, slot, toByte(r), toByte(g), toByte(b)});
        ++perSlot[slot == 0xFDB508CBu ? 0 : slot == 0x96853611u ? 1 : slot == 0x5A3D8325u ? 2 : 3];
    }
    util::log("vmods: paint catalog: %u mod catalog entries, %zu paint items, %zu with a colour (primary %zu, secondary %zu, "
              "third %zu, 0x32A87BF6 %zu)%s", total, found, list.size(), perSlot[0], perSlot[1], perSlot[2], perSlot[3],
              found >= kMaxPaintCandidates ? " (the candidate list was full: some may be missing)" : "");
    return list;
}

const PaintItem* nearestPaint(uint32_t slotHash, int r, int g, int b) {
    const PaintItem* best = nullptr;
    int64_t bestDist = INT64_MAX;
    for (const PaintItem& p : paints()) {
        if (p.slot != slotHash) continue;
        const int64_t dr = int64_t(p.r) - r, dg = int64_t(p.g) - g, db = int64_t(p.b) - b;
        const int64_t d = dr * dr + dg * dg + db * db;
        if (d < bestDist) {
            bestDist = d;
            best = &p;
            if (!d) break;
        }
    }
    return best;
}

#else  // the simulator, and builds that aren't MSVC
bool inspect(const Entity&, Info* out) {
    *out = Info{};
    return false;
}
bool slot(const Info&, uint32_t, uint32_t* out) {
    *out = 0;
    return false;
}
uint32_t kit(const Info&) { return 0; }
bool parts(const Info&, std::vector<Part>* out) {
    out->clear();
    return false;
}
bool addPart(const Info&, uint64_t) { return false; }
bool findItems(const uint32_t*, int n, uint64_t* out) {
    for (int k = 0; k < n; ++k) out[k] = 0;
    return false;
}
const std::vector<PaintItem>& paints() {
    static const std::vector<PaintItem> none;
    return none;
}
const PaintItem* nearestPaint(uint32_t, int, int, int) { return nullptr; }
#endif

}  // namespace vmods
