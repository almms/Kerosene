// Kerosene - First Person: the game's own first-person view, which GTA VI ships but doesn't offer.
//
// How (game build 1.0.2.1 only; research\camera\NOTES.md has the disassembly):
//   The game keeps the on-foot view mode in a camera component (vtable RVA 0x65B7D70, 0x100 bytes, made by a
//   factory, so no global points at it). Its per-frame update (RVA 0x42240E0, vtable slot 5) calls the view-mode
//   switch (RVA 0xAA00F0) with the component in rcx, once, at RVA 0x4224457. The switch reads:
//     +0x98 current mode (0 third person, 2 first person)  +0x9C previous  +0xA4 one-shot override (-1 none)
//     +0xA8 requested mode
//   and when the effective request (the override, else +0xA8) differs from the current mode it runs the game's
//   own switching logic (head hiding, aim, controls). Kerosene sets +0xA8 to 2 every frame while First Person is
//   on. The game's own value is -1 (no request), and -1 never switches back, so Off requests 0 (third person),
//   waits for the switch, then puts the game's value back. That's the whole feature; ChuangHoward902/first-person-native
//   (MIT) found the fields and the call.
//   To find the component, Kerosene redirects that one call (its 4-byte target) to a 21-byte stub that stores rcx
//   and jumps on to the switch; as soon as the component is caught, the original target goes back. The stub sits
//   in its own page near the game and is never freed, so a game thread inside it can never fall into freed memory.
//   The component is checked by its vtable every frame and caught again if the game replaces it (new character,
//   death, a loaded save).
// What keeps it from hurting anything:
//   - nothing happens until you switch it on (row or hotkey);
//   - the game's build stamp, image size and the bytes at the call site, the switch and the class's vtable are
//     checked first; a call site another mod already changed (first-person-native, say) is left alone;
//   - every read and write of game memory is under SEH; a fault turns the feature off for the session;
//   - Off, Unload and a hot reload put the request back and the call site back.
#include "kerosene.h"

#include <cstring>

namespace firstperson {
namespace {

#if defined(_WIN32) && defined(_MSC_VER)
constexpr uint32_t kImageSize = 0x0B06D000u;
constexpr uint64_t kCallSite = 0x04224457;   // call rel32 -> view-mode switch, rcx = the component
constexpr uint64_t kSwitchRva = 0x00AA00F0;  // void (component*)
constexpr uint64_t kVtableRva = 0x065B7D70;  // the component's vtable
constexpr uint64_t kUpdateRva = 0x042240E0;  // its slot 5, the per-frame update that makes the call
constexpr uint64_t kModeOff = 0x98, kPrevOff = 0x9C, kOverrideOff = 0xA4, kRequestOff = 0xA8;
constexpr int kFirst = 2, kThird = 0;

struct Sig { uint64_t rva; uint8_t n; uint8_t b[24]; };
const Sig kSigs[] = {
    // mov rcx,rsi; call +0xFC87BC94 (-> 0xAA00F0); mov rcx,rsi
    {kCallSite - 3, 11, {0x48, 0x89, 0xF1, 0xE8, 0x94, 0xBC, 0x87, 0xFC, 0x48, 0x89, 0xF1}},
    // push rsi/rdi/rbx; sub rsp,20h; mov rsi,rcx; mov ecx,[rcx+0A4h]; mov ebx,[rsi+0A8h]
    {kSwitchRva, 22, {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x89, 0xCE, 0x8B, 0x89, 0xA4, 0x00, 0x00, 0x00,
                      0x8B, 0x9E, 0xA8, 0x00, 0x00, 0x00}},
    // cmp dword [rsi+98h], 2: +0x98 is the current mode and 2 is first person
    {kSwitchRva + 0x41, 7, {0x83, 0xBE, 0x98, 0x00, 0x00, 0x00, 0x02}},
};
#endif

bool g_on = false, g_inVehicles = false;
bool g_applied = false;     // +0xA8 is ours right now
int g_saved = -1;           // what +0xA8 held before we set it (the game's default is -1, no request)
bool g_restoring = false;   // we asked for third person; put g_saved back once the view has switched
double g_restoreBy = 0;
std::string g_why;          // why it can't run
int g_state = 0;            // 0 not checked, 1 usable, -1 not usable
bool g_faulted = false;
double g_waitSince = 0, g_nextVerify = 0;
bool g_warnedWait = false;

#if defined(_WIN32) && defined(_MSC_VER)
uint64_t g_base = 0;
uint8_t* g_stub = nullptr;  // never freed (see top)
int32_t g_origRel = 0;
bool g_patched = false;
uint64_t g_comp = 0;        // the caught component

bool peek(uint64_t p, void* out, size_t n) {
    __try {
        memcpy(out, reinterpret_cast<const void*>(p), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool check() {
    if (g_state) return g_state > 0;
    g_state = -1;
    g_base = reinterpret_cast<uint64_t>(getGameBase());
    uint32_t pe = 0, stamp = 0, size = 0;
    if (!g_base || !peek(g_base + 0x3C, &pe, 4) || pe < 0x40 || pe > 0x1000 || !peek(g_base + pe + 8, &stamp, 4) ||
        !peek(g_base + pe + 0x18 + 0x38, &size, 4)) {
        g_why = "the game image can't be read";
        return false;
    }
    if (stamp != KEROSENE_GAME_BUILD || size != kImageSize) {
        g_why = util::fmt("needs game build 1.0.2.1 (this one is %08X)", stamp);
        return false;
    }
    for (const Sig& s : kSigs) {
        uint8_t now[24] = {};
        if (!peek(g_base + s.rva, now, s.n) || memcmp(now, s.b, s.n) != 0) {
            g_why = s.rva == kCallSite - 3 ? "another mod already changed the game's camera call (a first-person plugin?)"
                                           : util::fmt("the game's code at %08X isn't the expected one", uint32_t(s.rva));
            util::log("firstperson: locked: the bytes at RVA %08X don't match", uint32_t(s.rva));
            return false;
        }
    }
    uint64_t slot5 = 0;
    if (!peek(g_base + kVtableRva + 5 * 8, &slot5, 8) || slot5 != g_base + kUpdateRva) {
        g_why = "the camera class isn't where it was expected";
        util::log("firstperson: locked: vtable slot 5 is %llX", (unsigned long long)slot5);
        return false;
    }
    if (!peek(g_base + kCallSite + 1, &g_origRel, 4)) { g_why = "the game image can't be read"; return false; }
    g_state = 1;
    util::log("firstperson: bound (image %llX)", (unsigned long long)g_base);
    return true;
}

// A page within +-2 GB of the call site, so a rel32 call can reach it.
uint8_t* allocNear(uint64_t at) {
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    const uint64_t gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
    const uint64_t lo = at > 0x7FF00000ull ? at - 0x7FF00000ull : gran, hi = at + 0x7FF00000ull;
    for (uint64_t d = gran; d < 0x7FF00000ull; d += gran) {
        for (int sgn = 0; sgn < 2; ++sgn) {
            const uint64_t a = sgn ? ((at + d) & ~(gran - 1)) : ((at - d) & ~(gran - 1));
            if (a < lo || a > hi) continue;
            MEMORY_BASIC_INFORMATION mi;
            if (!VirtualQuery(reinterpret_cast<void*>(a), &mi, sizeof(mi)) || mi.State != MEM_FREE) continue;
            void* p = VirtualAlloc(reinterpret_cast<void*>(a), 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
            if (p) return static_cast<uint8_t*>(p);
        }
    }
    return nullptr;
}

// Stub: mov [rip+0x39], rcx  (slot at +0x40) ; jmp [rip+0] ; dq switch
bool buildStub() {
    if (g_stub) return true;
    g_stub = allocNear(g_base + kCallSite);
    if (!g_stub) return false;
    static const uint8_t code[] = {0x48, 0x89, 0x0D, 0x39, 0x00, 0x00, 0x00, 0xFF, 0x25, 0x00, 0x00, 0x00, 0x00};
    memcpy(g_stub, code, sizeof code);
    const uint64_t target = g_base + kSwitchRva;
    memcpy(g_stub + sizeof code, &target, 8);
    memset(g_stub + 0x40, 0, 8);
    FlushInstructionCache(GetCurrentProcess(), g_stub, 0x48);
    return true;
}

volatile uint64_t* slotPtr() { return reinterpret_cast<volatile uint64_t*>(g_stub + 0x40); }

// One aligned-enough 4-byte store (it doesn't cross a cache line), so a game thread sees the old or the new target.
bool writeRel(int32_t rel) {
    void* at = reinterpret_cast<void*>(g_base + kCallSite + 1);
    DWORD old = 0;
    if (!VirtualProtect(at, 4, PAGE_EXECUTE_READWRITE, &old)) return false;
    bool ok = true;
    __try {
        *static_cast<volatile int32_t*>(at) = rel;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = false;
    }
    DWORD tmp = 0;
    VirtualProtect(at, 4, old, &tmp);
    FlushInstructionCache(GetCurrentProcess(), at, 4);
    return ok;
}

bool arm() {
    if (g_patched) return true;
    if (!buildStub()) { g_why = "no memory near the game for the catch stub"; return false; }
    const int64_t rel = int64_t(reinterpret_cast<uint64_t>(g_stub)) - int64_t(g_base + kCallSite + 5);
    if (rel < INT32_MIN || rel > INT32_MAX) { g_why = "the catch stub is out of reach"; return false; }
    *slotPtr() = 0;
    if (!writeRel(int32_t(rel))) { g_why = "the game's code can't be changed"; return false; }
    g_patched = true;
    util::log("firstperson: armed (stub %p)", g_stub);
    return true;
}

void disarm() {
    if (!g_patched) return;
    if (writeRel(g_origRel)) g_patched = false;
    util::log("firstperson: call site restored%s", g_patched ? " FAILED" : "");
}

bool isComponent(uint64_t c) {
    uint64_t vt = 0;
    return c > 0x10000 && peek(c, &vt, 8) && vt == g_base + kVtableRva;
}

bool readInt(uint64_t a, int* v) { return peek(a, v, 4); }
bool writeInt(uint64_t a, int v) {
    __try {
        *reinterpret_cast<volatile int*>(a) = v;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void fault(const char* what) {
    g_faulted = true;
    g_on = false;
    g_applied = false;
    g_comp = 0;
    disarm();
    g_why = "a game memory access failed; First Person is off until you restart";
    util::log("firstperson: fault (%s): switched off for the session", what);
    util::toast("First Person: %s", g_why.c_str());  // the line above is its log entry
}

void adopt(uint64_t c) {
    if (g_comp) util::log("firstperson: the game replaced the camera component (%llX -> %llX)", (unsigned long long)g_comp, (unsigned long long)c);
    g_comp = c;
    g_applied = false;
    g_restoring = false;
    int req = -1;
    readInt(c + kRequestOff, &req);
    g_saved = req == kFirst ? -1 : req;
    g_warnedWait = false;
    util::log("firstperson: component %llX (mode %d, request %d)", (unsigned long long)c, mode(), req);
}

// The component, caught and checked; 0 while it's being caught. While First Person is on, the call is
// redirected for one camera frame every 3 s to confirm the game still passes the same component, so a new
// character, a death or a loaded save never leaves Kerosene writing to an old one.
uint64_t component(double now) {
    if (g_comp && !isComponent(g_comp)) {
        util::log("firstperson: component %llX gone, catching again", (unsigned long long)g_comp);
        g_comp = 0;
        g_applied = false;
        g_restoring = false;
    }
    if (g_patched) {
        const uint64_t c = *slotPtr();
        if (c && isComponent(c)) {
            disarm();
            g_nextVerify = now + 3.0;
            if (c != g_comp) adopt(c);
        } else if (!g_comp && !g_warnedWait && now - g_waitSince > 5.0) {
            g_warnedWait = true;
            util::log("firstperson: the camera update hasn't run for 5 s (pause menu, loading, cutscene?), still waiting");
        }
    } else if (!g_comp || now >= g_nextVerify) {
        if (arm()) g_waitSince = now;
        else if (!g_comp) {
            g_on = false;
            util::log("firstperson: can't catch the camera: %s", g_why.c_str());
            util::toast("First Person: not available: %s", g_why.c_str());  // the line above is its log entry
        } else g_nextVerify = now + 30.0;  // keep the one we have; try again later
    }
    return g_comp;
}

// Back to the view you had: ask for third person (a -1 request would leave you in first person), then
// finishRestore() puts the game's own value back once the switch has happened.
void putBack(double now) {
    if (!g_applied || !g_comp) { g_applied = false; return; }
    g_applied = false;
    int cur = 0;
    if (!readInt(g_comp + kRequestOff, &cur)) return fault("read request");
    if (cur != kFirst) return;  // the game changed it itself: leave it
    const int to = g_saved >= 0 && g_saved != kFirst ? g_saved : kThird;
    if (!writeInt(g_comp + kRequestOff, to)) return fault("restore request");
    g_restoring = to != g_saved;
    g_restoreBy = now + 2.0;
}

void finishRestore(double now) {
    if (!g_restoring) return;
    if (!g_comp || !isComponent(g_comp)) { g_restoring = false; return; }
    int m = 0, req = 0;
    if (!readInt(g_comp + kModeOff, &m) || !readInt(g_comp + kRequestOff, &req)) return fault("read mode");
    if (m == kFirst && now < g_restoreBy) return;  // still switching
    if (req == kThird && !writeInt(g_comp + kRequestOff, g_saved)) return fault("write request");
    g_restoring = false;
}
#endif

void loadSettings() {
    static bool done = false;
    if (done) return;
    done = true;
    util::Ini ini;
    ini.load(util::dataDir() + L"settings.ini");
    g_inVehicles = ini.geti("first_person_vehicles", 0) != 0;
}
void saveSettings() {
    util::Ini ini;
    ini.load(util::dataDir() + L"settings.ini");
    ini.seti("first_person_vehicles", g_inVehicles ? 1 : 0);
    ini.save(util::dataDir() + L"settings.ini", "# Kerosene settings (written by the menu; safe to edit while the game is closed)\n");
}

// Why First Person shouldn't be forced right now ("" = go ahead).
const char* pauseReason() {
    if (freecam::active() || freecam::ghostOn()) return "freecam";
    if (!g_inVehicles) {
        Vehicle v = game::vehicle();
        if (v.valid()) return "vehicle";
    }
    return "";
}
}  // namespace

bool supported(std::string* why) {
#if defined(_WIN32) && defined(_MSC_VER)
    const bool ok = !g_faulted && check();
#else
    const bool ok = false;
    g_why = "Windows build only";
#endif
    if (why) *why = ok ? std::string() : g_why;
    return ok;
}

int mode() {
#if defined(_WIN32) && defined(_MSC_VER)
    int m = -1;
    if (g_comp && readInt(g_comp + kModeOff, &m)) return m;
#endif
    return -1;
}

bool on() { return g_on; }

void set(bool want) {
    loadSettings();
    if (want == g_on) return;
    std::string why;
    if (want && !supported(&why)) {
        util::notify("First Person: not available: %s", why.c_str());
        return;
    }
    g_on = want;
#if defined(_WIN32) && defined(_MSC_VER)
    if (!want) {
        putBack(util::now());
        disarm();
    }
#endif
    util::notify(want ? "First Person on" : "First Person off");
}

void tick(double now) {
    loadSettings();
    if (ui::hotkeyPressed(ui::Hotkey::FirstPerson)) set(!g_on);
#if defined(_WIN32) && defined(_MSC_VER)
    if (g_faulted) return;
    finishRestore(now);
    if (!g_on) return;
    const uint64_t c = component(now);
    if (!c) return;
    const char* why = pauseReason();
    if (*why) return putBack(now);
    g_restoring = false;
    int req = 0;
    if (!readInt(c + kRequestOff, &req)) return fault("read request");
    if (req != kFirst) {
        if (!g_applied) g_saved = req;
        if (!writeInt(c + kRequestOff, kFirst)) return fault("write request");
    }
    g_applied = true;
#else
    (void)now;
#endif
}

void off() {
#if defined(_WIN32) && defined(_MSC_VER)
    putBack(util::now());
    disarm();
#endif
    g_on = false;
}

// DllMain (process detach): no natives, no notifications, no waiting; just put the game back. The request is
// left at third person (0), the game's normal view, because there's no next frame to restore -1 on.
void shutdown() {
#if defined(_WIN32) && defined(_MSC_VER)
    if (g_state > 0 && !g_faulted) {
        putBack(0);
        g_restoring = false;
        disarm();
    }
#endif
    g_on = false;
}

std::string status() {
    std::string why;
    if (!supported(&why)) return "N/A";
    if (!g_on) return "Off";
#if defined(_WIN32) && defined(_MSC_VER)
    if (!g_comp) return "Finding camera...";
    const char* p = pauseReason();
    if (!strcmp(p, "freecam")) return "Paused (freecam)";
    if (!strcmp(p, "vehicle")) return "Paused (in vehicle)";
    const int m = mode();
    return m == kFirst ? "First person" : "Switching...";
#else
    return "N/A";
#endif
}

void rows(ui::Menu& m) {
    loadSettings();
    std::string why;
    const bool ok = supported(&why);
    m.toggle("First Person", &g_on,
             ok ? i18n::tr("The game's own first-person view, which GTA VI has but doesn't offer: your character's eyes, with the "
                           "game's own head hiding and aiming. Off goes back to the view you had. Pauses in the freecam and Ghost "
                           "Observer, and in vehicles unless First Person In Vehicles is on. Hotkey: see Settings > Hotkeys. "
                           "Game build 1.0.2.1 only.") +
                  (ui::layer() == ui::Layer::Larp
                      ? " " + i18n::tr("larp has its own first person (F7, and its F10 menu); use one of the two: while larp's is on, "
                                       "this one can't turn it off.")
                      : ui::layer() == ui::Layer::Vodka
                      ? " " + i18n::tr("Vodka has its own first person (F7, and its F10 menu); use one of the two: while Vodka's is on, "
                                       "this one can't turn it off.")
                      : std::string())
                : util::fmt("Not available: %s.", i18n::tr(why).c_str()),
             [] { const bool want = g_on; g_on = !want; set(want); });
    if (!ok) m.na();
    m.toggle("First Person In Vehicles", &g_inVehicles,
             "Keep first person while you drive or ride. Off: vehicles use the normal camera and first person comes back "
             "when you get out.",
             [] { saveSettings(); });
    if (!ok) m.na();
    m.info("First Person View", "What the camera is doing: Off, First person, Paused (freecam or vehicle), or Finding camera "
           "for a moment right after you switch it on.", [] { return status(); });
    if (!ok) m.na();
}

void lab(const std::string& sub) {
#if defined(_WIN32) && defined(_MSC_VER)
    std::string why;
    const bool ok = supported(&why);
    util::log("lab: fp: supported %d%s%s, on %d, patched %d, component %llX, applied %d, saved %d, restoring %d, in vehicles %d",
              ok, ok ? "" : " (", ok ? "" : (why + ")").c_str(), g_on, g_patched, (unsigned long long)g_comp, g_applied,
              g_saved, g_restoring, g_inVehicles);
    if (!ok) return;
    if (sub == "on") set(true);
    else if (sub == "off") set(false);
    else if (sub == "catch") {
        if (!g_comp) { arm(); g_waitSince = util::now(); }
        util::log("lab: fp catch: armed %d, slot %llX", g_patched, g_stub ? (unsigned long long)*slotPtr() : 0ull);
    }
    if (g_comp) {
        int f[8] = {};
        if (peek(g_comp + kModeOff, f, sizeof f))
            util::log("lab: fp fields: mode %d, previous %d, +A0 %d, override %d, request %d, +AC %d, +B0 %d, +B4 %d",
                      f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7]);
        uint8_t flags[0x18] = {};
        if (peek(g_comp + 0xD0, flags, sizeof flags)) {
            std::string s;
            for (uint8_t b : flags) s += util::fmt("%02X ", b);
            util::log("lab: fp flags +D0..+E7: %s", s.c_str());
        }
    }
#else
    (void)sub;
#endif
}

}  // namespace firstperson
