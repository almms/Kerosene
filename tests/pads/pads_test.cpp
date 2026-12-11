// Kerosene - test for pads.cpp, without the game: tests\pads\run-pads-test.cmd builds and runs it.
//   run-pads-test.cmd          the GameInput filter (on a fake layer), the HID reader thread's start and stop, and the
//                              Xbox-pad emulation for a layer that doesn't read the pad (fake_layer.dll: a module that
//                              imports XInput, as VIctory does), with its decision against the layer's GameInput
//   run-pads-test.cmd live     shows what Kerosene reads from your controllers for 20 s: press buttons and move the
//                              sticks (PlayStation and Switch Pro pads through Kerosene's own HID reader, Xbox pads
//                              through XInput)
// Nothing here touches the game, ViceHook or your settings.
#define VICEHOOK_BUILDING  // getGameBase is defined below, not imported from ViceHook.dll
#include "../../src/pads.cpp"
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <xinput.h>

// ---- what pads.cpp needs from the rest of Kerosene and ViceHook ------------------------------------------------
namespace util {
void log(const char* f, ...) { va_list ap; va_start(ap, f); printf("  log: "); vprintf(f, ap); printf("\n"); va_end(ap); }
std::string fmt(const char* f, ...) { char b[1024]; va_list ap; va_start(ap, f); vsnprintf(b, sizeof b, f, ap); va_end(ap); return b; }
std::wstring dataDir() { return L".\\"; }
bool Ini::load(const std::wstring&) { return false; }
int Ini::geti(const std::string&, int def) const { return def; }
}
extern "C" void* getGameBase() { return GetModuleHandleW(nullptr); }
static uint32_t g_vhBlock = 0;  // what was asked of ViceHook
extern "C" void blockGameInput(uint32_t what) { g_vhBlock |= what; }
namespace ui {
int hotkey(Hotkey) { return VK_F5; }
std::string keyName(int) { return "F5"; }
bool keyDown(int) { return false; }
}
namespace util {
std::string toUtf8(const std::wstring& w) { std::string s; for (wchar_t c : w) s += char(c); return s; }
}
namespace instance { bool otherCopyOwns() { return false; } }
static bool g_inDriverSeat = false;
namespace game { bool driverSeat() { return g_inDriverSeat; } }

// ---- a layer's GameInput: IGameInput (slot 2 Release, 4 GetCurrentReading) and a reading (slot 2, 22) ------------
static int g_releases = 0, g_creates = 0;
static ULONG WINAPI fRelease(void*) { ++g_releases; return 0; }
static uint32_t g_layerButtons = 0xFFFF;  // what the fake layer hands the game
static float g_layerLT = 0, g_layerRT = 0, g_layerLY = 0;
static bool WINAPI fGamepadState(void*, uint32_t* out) {
    if (!out) return true;
    out[0] = g_layerButtons;
    const float f[6] = {g_layerLT, g_layerRT, 0, g_layerLY, 0, 0};
    memcpy(out + 1, f, sizeof f);
    return true;
}
static void* g_readingVtbl[25];
static void* g_reading[1] = {g_readingVtbl};
// The keyboard reading: W, Up and Enter held (GameInputKeyState: scan code, code point, virtual key, dead key).
struct GiKey { uint32_t sc, cp; uint8_t vk, dead, p0, p1; };
static const uint8_t kHeldKeys[] = {'W', VK_UP, VK_RETURN};
static uint32_t WINAPI fKeyCount(void*) { return sizeof(kHeldKeys); }
static uint32_t WINAPI fKeyState(void*, uint32_t count, GiKey* out) {
    uint32_t n = 0;
    for (uint8_t v : kHeldKeys) { if (!out || n >= count) break; out[n] = GiKey{uint32_t(v) + 0x100, v, v, 0, 0, 0}; ++n; }
    return n;
}
static void* g_kbVtbl[25];
static void* g_kbReading[1] = {g_kbVtbl};
static HRESULT WINAPI fCurrent(void*, uint32_t kind, void*, void** out) {
    *out = kind == 0x40000 ? (void*)g_reading : kind == 0x10 ? (void*)g_kbReading : nullptr;
    return *out ? S_OK : E_FAIL;
}
static void* g_inputVtbl[8];
static void* g_input[1] = {g_inputVtbl};
static HRESULT WINAPI fCreate(void** out) { ++g_creates; *out = g_input; return S_OK; }

// The game's import record for GameInput.dll, as a layer leaves it (import directory no longer pointing at it).
static char g_name[] = "GameInput.dll";
static IMAGE_THUNK_DATA64 g_iat[2];
alignas(4) static IMAGE_IMPORT_DESCRIPTOR g_desc[2];

static int fails = 0;
#define CHECK(c, m) do { if (c) printf("PASS %s\n", m); else { printf("FAIL %s\n", m); ++fails; } } while (0)
typedef bool(WINAPI* PadFn)(void*, uint32_t*);
static uint32_t g_padOut[7];  // GameInputGamepadState as the game last got it
static uint32_t padNow() { memset(g_padOut, 0, sizeof g_padOut); reinterpret_cast<PadFn>(g_readingVtbl[22])(g_reading, g_padOut); return g_padOut[0]; }
static float padFloat(int i) { float f; memcpy(&f, &g_padOut[i], 4); return f; }

static int live() {
    printf("Reading your controllers for 20 s: press buttons, move the sticks. Ctrl+C stops.\n");
    typedef DWORD(WINAPI* XGetFn)(DWORD, XINPUT_STATE*);
    HMODULE x = LoadLibraryW(L"xinput1_4.dll");
    XGetFn xget = x ? reinterpret_cast<XGetFn>(reinterpret_cast<void*>(GetProcAddress(x, "XInputGetState"))) : nullptr;
    static const char* const kNames[16] = {"Up", "Down", "Left", "Right", "Start", "Back", "LS", "RS", "LB", "RB", "", "", "A", "B", "X", "Y"};
    WORD lastHid = 0xFFFF, lastX = 0xFFFF;
    const ULONGLONG end = GetTickCount64() + 20000;
    while (GetTickCount64() < end) {
        util::Pad p{};
        int fam = -1;
        const bool hid = pads::readHid(&p, &fam);
        WORD xb = 0;
        bool xin = false;
        for (DWORD i = 0; xget && i < 4; ++i) {
            XINPUT_STATE st{};
            if (xget(i, &st) == ERROR_SUCCESS) xin = true, xb |= st.Gamepad.wButtons;
        }
        pads::tick();  // prints the reader's lines (which pads it opened)
        if ((hid ? p.buttons : 0xFFFE) != lastHid || (xin ? xb : 0xFFFE) != lastX) {
            lastHid = hid ? p.buttons : 0xFFFE, lastX = xin ? xb : 0xFFFE;
            printf("  HID reader: %s", hid ? "" : "no PlayStation / Switch Pro pad");
            for (int b = 0; hid && b < 16; ++b) if (p.buttons & (1 << b)) printf("%s ", kNames[b]);
            if (hid) printf(" (sticks %d,%d %d,%d  triggers %d %d  labels %s)", p.lx, p.ly, p.rx, p.ry, p.leftTrigger,
                            p.rightTrigger, fam == 1 ? "PlayStation" : fam == 2 ? "Nintendo" : "-");
            printf("   |  XInput: %s", xin ? "" : "no Xbox pad");
            for (int b = 0; xin && b < 16; ++b) if (xb & (1 << b)) printf("%s ", kNames[b]);
            printf("\n");
        }
        Sleep(15);
    }
    return 0;
}

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "live") == 0) return live();
    for (auto& v : g_readingVtbl) v = (void*)&fRelease;
    g_readingVtbl[22] = (void*)&fGamepadState;
    for (auto& v : g_inputVtbl) v = (void*)&fRelease;
    for (auto& v : g_kbVtbl) v = (void*)&fRelease;
    g_kbVtbl[14] = (void*)&fKeyCount;
    g_kbVtbl[15] = (void*)&fKeyState;
    g_inputVtbl[4] = (void*)&fCurrent;
    // GameInputCreate as the layer binds it: an address outside the game image (a jump in memory of its own).
    BYTE* jmp = (BYTE*)VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    jmp[0] = 0xFF; jmp[1] = 0x25; memset(jmp + 2, 0, 4); void* target = (void*)&fCreate; memcpy(jmp + 6, &target, 8);
    BYTE* base = (BYTE*)GetModuleHandleW(nullptr);
    g_iat[0].u1.Function = (ULONGLONG)jmp;
    g_desc[0].Name = DWORD((BYTE*)g_name - base);
    g_desc[0].FirstThunk = DWORD((BYTE*)g_iat - base);
    g_desc[0].OriginalFirstThunk = 0;

    CHECK(padNow() == 0xFFFF, "before: the game reads every button");
    pads::tick();  // no pad yet: the keyboard filter and the gamepad reading's stub (W and S when driving) both go in
    CHECK(g_creates == 1 && pads::g_stubs.size() == 1 && pads::g_giKeyTables == 1,
          "GameInputCreate found by name in the image; the keyboard reading filtered and the pad reading hooked before any pad");
    pads::padSeen();
    pads::g_giNext = 0;
    pads::tick();
    CHECK(g_creates == 1 && pads::g_stubs.size() == 1, "once a pad is seen: the same stub, no second one, no second input object");
    CHECK(g_releases == 2, "both readings released (the input object is kept: the emulation asks it what the game gets)");
    CHECK(g_readingVtbl[22] != (void*)&fGamepadState, "slot 22 now points at the stub");
    CHECK(padNow() == 0xFFFF, "menu closed: the game still reads every button");
    pads::keepFromGame();
    CHECK(padNow() == (0xFFFFu & ~0x3CCu), "menu open: d-pad, A and B left out, the rest kept");
    Sleep(450);
    CHECK(padNow() == 0xFFFF, "0.4 s after the last frame: every button again (Kerosene stopped)");
    // A second Kerosene (hot reload) finds the stub and shares it instead of stacking another.
    void* before = g_readingVtbl[22];
    pads::g_stubs.clear();
    CHECK(pads::hookReadingTable((void**)g_readingVtbl) && g_readingVtbl[22] == before && pads::g_stubs.size() == 1,
          "a second copy takes over the stub already there (no second layer)");
    pads::keepFromGame();
    CHECK(padNow() == (0xFFFFu & ~0x3CCu), "and blocks through it");
    pads::shutdown();
    CHECK(padNow() == 0xFFFF, "shutdown: every button at once, the stub passing through");

    // ---- W and S in the driver's seat ------------------------------------------------------------------------------
    printf("-- keyboard driving\n");
    {
        const ULONGLONG t = GetTickCount64();
        g_layerButtons = 0;
        g_layerLY = 1.0f;  // the layer made W the stick (its seat check failed)
        g_inDriverSeat = false;
        pads::driveStep(true, false, t);
        padNow();
        CHECK(padFloat(2) == 0.0f, "on foot: W left alone (the layer's stick)");
        g_inDriverSeat = true;
        pads::driveStep(true, false, t + 300);
        padNow();
        CHECK(padFloat(2) == 1.0f && padFloat(1) == 0.0f, "driver's seat, the layer leaving W out: full throttle added, no brake");
        pads::driveStep(true, true, t + 420);
        padNow();
        CHECK(padFloat(1) == 1.0f && padFloat(2) == 1.0f, "W and S: throttle and brake");
        pads::driveStep(false, false, t + 450);
        padNow();
        CHECK(padFloat(1) == 0.0f && padFloat(2) == 0.0f, "keys let go: the triggers are the layer's again at once");
        g_layerRT = 1.0f;  // a layer that gets it right
        pads::driveStep(true, false, t + 600);
        padNow();
        CHECK(!pads::g_driveNeedRT && padFloat(2) == 1.0f, "a layer that makes W the throttle itself: nothing added");
        g_layerRT = 0.6f;  // the pad's own trigger, half pressed, with W held on a layer that has W right
        padNow();
        CHECK(padFloat(2) > 0.59f && padFloat(2) < 0.61f, "and its own value kept (never raised or replaced)");
        pads::driveStep(false, false, t + 700);
        g_layerRT = 0.3f;
        pads::driveStep(true, false, t + 800);
        padNow();
        CHECK(padFloat(2) == 1.0f, "a trigger below half with W held: raised to full");
        pads::shutdown();
        padNow();
        CHECK(padFloat(2) > 0.29f && padFloat(2) < 0.31f, "shutdown: the layer's own trigger at once");
        pads::driveStop();
        g_layerRT = 0, g_layerLY = 0, g_inDriverSeat = false;
        g_layerButtons = 0xFFFF;
    }

    // ---- the keyboard ----------------------------------------------------------------------------------------------
    printf("-- keyboard\n");
    typedef uint32_t(WINAPI* GiCountFn)(void*);
    typedef uint32_t(WINAPI* GiStateFn)(void*, uint32_t, GiKey*);
    auto kCount = [] { return reinterpret_cast<GiCountFn>(g_kbVtbl[14])(g_kbReading); };
    auto kState = [](GiKey* out, uint32_t n) { return reinterpret_cast<GiStateFn>(g_kbVtbl[15])(g_kbReading, n, out); };
    GiKey keys[8];
    CHECK(kCount() == 3 && kState(keys, 8) == 3, "menu closed: the game reads W, Up and Enter");
    pads::g_xiNextScan = 0;
    pads::scanTick();  // no layer module with keyboard imports yet; the GameInput keyboard filter is in
    CHECK(pads::keyFilterOn(), "the keyboard filter is in (GameInput)");
    g_vhBlock = 0;
    pads::block(pads::kBlockMenuKeys | VH_BLOCK_PAD_NAV);
    CHECK(g_vhBlock == VH_BLOCK_PAD_NAV, "menu open: ViceHook asked for the pad only, not the whole keyboard");
    pads::tick();  // publishes the frame's request
    CHECK(kCount() == 1 && kState(keys, 8) == 1 && keys[0].vk == 'W', "menu open: the game still reads W, not Up or Enter");
    CHECK(pads::g_kb->bits[VK_F5 >> 3] & (1 << (VK_F5 & 7)), "the menu key is kept too");
    g_vhBlock = 0;
    pads::block(VH_BLOCK_KEYBOARD | VH_BLOCK_PAD_NAV);
    pads::tick();
    CHECK(g_vhBlock == (VH_BLOCK_KEYBOARD | VH_BLOCK_PAD_NAV) && kCount() == 0 && kState(keys, 8) == 0, "typing: every key kept, ViceHook's block too");
    pads::block(pads::kBlockMenuKeys);
    pads::tick();
    CHECK(kCount() == 1, "back in the menu: only its keys again");
    Sleep(450);
    pads::tick();
    CHECK(kCount() == 3 && kState(keys, 8) == 3, "0.4 s after the menu closed: every key again");

    // The HID reader thread: starts on the first read, ends by itself 3 s after the last.
    pads::g_stop = false;
    util::Pad p{}; int fam = -1;
    pads::readHid(&p, &fam);
    Sleep(200);
    CHECK(pads::g_running.load(), "a read starts the reader thread");
    Sleep(3600);
    CHECK(!pads::g_running.load(), "it ends by itself once Kerosene stops asking");
    pads::readHid(&p, &fam);
    Sleep(200);
    CHECK(pads::g_running.load(), "and starts again on the next read");
    pads::tick();

    // ---- Xbox-pad emulation ------------------------------------------------------------------------------------
    printf("-- Xbox-pad emulation\n");
    pads::g_stop = true;  // the reader thread isn't wanted for this part: the pad's state is set by hand
    Sleep(300);
    wchar_t dll[MAX_PATH];
    GetModuleFileNameW(nullptr, dll, MAX_PATH);
    wcscpy(wcsrchr(dll, L'\\') + 1, L"fake_layer.dll");
    HMODULE layer = LoadLibraryW(dll);
    CHECK(layer != nullptr, "fake_layer.dll (imports XInput like VIctory) loaded");
    if (layer) {
        typedef DWORD(*GetFn)(DWORD, XINPUT_STATE*);
        typedef DWORD(*CapsFn)(DWORD, XINPUT_CAPABILITIES*);
        typedef DWORD(*SetFn)(DWORD);
        auto lGet = reinterpret_cast<GetFn>(reinterpret_cast<void*>(GetProcAddress(layer, "fakeGetState")));
        auto lCaps = reinterpret_cast<CapsFn>(reinterpret_cast<void*>(GetProcAddress(layer, "fakeGetCaps")));
        auto lSet = reinterpret_cast<SetFn>(reinterpret_cast<void*>(GetProcAddress(layer, "fakeSetState")));
        // Its keyboard imports (GetAsyncKeyState, GetKeyboardState, GetRawInputData) get the key stubs.
        pads::g_xiNextScan = 0;
        pads::g_xiScans = 0;
        pads::scanTick();
        CHECK(pads::g_keyImports >= 3, "the layer's keyboard imports have key stubs (GetAsyncKeyState, GetKeyboardState, GetRawInputData)");
        typedef SHORT(*KeyFn)(int);
        typedef BOOL(*KbFn)(BYTE*);
        auto lKey = reinterpret_cast<KeyFn>(reinterpret_cast<void*>(GetProcAddress(layer, "fakeKey")));
        auto lKb = reinterpret_cast<KbFn>(reinterpret_cast<void*>(GetProcAddress(layer, "fakeKeyboard")));
        BYTE kb1[256], kb2[256];
        // Compared on the held bit only, a few times: GetAsyncKeyState's low bit ("pressed since the last call") is
        // used up by whichever call comes first, and a key you press while the test runs changes between two calls.
        bool same = false;
        for (int i = 0; i < 5 && !same; ++i) {
            same = (lKey('W') & 0x8000) == (GetAsyncKeyState('W') & 0x8000) && (lKey(VK_SHIFT) & 0x8000) == (GetAsyncKeyState(VK_SHIFT) & 0x8000);
            if (!same) Sleep(50);
        }
        CHECK(same && lKb(kb1) && GetKeyboardState(kb2), "they pass through while nothing is kept");
        pads::block(VH_BLOCK_KEYBOARD);
        pads::tick();
        CHECK(lKey(VK_NUMLOCK) == 0 && lKb(kb1) && !(kb1['W'] & 0x80), "typing: the layer reads no key (toggle bits aside)");
        Sleep(450);
        pads::tick();
        XINPUT_STATE xs{};
        const bool realPad = lGet(0, &xs) == ERROR_SUCCESS;  // a real Xbox pad (or DS4Windows / Steam) in slot 1
        if (realPad) printf("   (an XInput pad is connected in slot 1: the checks that need it empty are skipped)\n");
        pads::g_lastKeep = 0;
        pads::g_assumeInFront = true;  // the console running the test may not be in front

        // What the layer reads itself, from its program (0.11.0). This test program has pads.cpp's table of readers in
        // it, so as a layer it would "read" PlayStation pads: each case sets what was found by hand.
        printf("-- what the layer reads itself\n");
        CHECK(pads::programHas("PlayStation pad connected"), "the program's text is read: a reader's log line is found");
        char absent[] = "rekram tnesba enesoreK";  // reversed, so the text itself is in no section of the program
        std::reverse(absent, absent + std::strlen(absent));
        CHECK(!pads::programHas(absent), "and a text that isn't there isn't found");
        pads::g_darnerSettingsRead = true;  // never the tester's own darner settings: each case sets the text by hand
        auto look = [](int readers) {
            pads::g_readersFound = readers;
            pads::g_lookNext = 0;
            pads::layerLook(GetTickCount64());
        };
        look(1 << 0);  // larp's PlayStation reader: LarpCity, larp-amd, MiniXS, Vodka, larp-dilih, darner
        CHECK(pads::g_layerOwn == pads::kSonyBits && !pads::emulable(pads::kDualSense) && !pads::emulable(pads::kDs4) &&
                  pads::emulable(pads::kSwitchPro),
              "larp's PlayStation reader in the layer: DualShock 4 and DualSense never emulated, a Switch Pro pad may be");
        SetEnvironmentVariableA("LARP_DUALSENSE", " Off ");
        look(1 << 0);
        CHECK(pads::g_layerOwn == 0 && pads::emulable(pads::kDualSense), "LARP_DUALSENSE=off: the layer's reader is off, so they may be");
        SetEnvironmentVariableA("LARP_DUALSENSE", nullptr);
        pads::g_darnerSettings = "DARNER_MODS=1\r\nDARNER_DUALSENSE = 0\r\n";
        look(1 << 0);
        CHECK(pads::g_layerOwn == 0, "darner with DARNER_DUALSENSE=0 in darner-settings.txt: the same");
        SetEnvironmentVariableA("DARNER_DUALSENSE", "1");
        look(1 << 0);
        CHECK(pads::g_layerOwn == pads::kSonyBits, "the environment comes before the settings file (DARNER_DUALSENSE=1: on)");
        SetEnvironmentVariableA("DARNER_DUALSENSE", nullptr);
        pads::g_darnerSettings.clear();
        look((1 << 0) | (1 << 2));  // darner: larp's PlayStation reader and its generic one
        CHECK(pads::g_layerOwn == pads::kPadBits && !pads::emulable(pads::kSwitchPro),
              "darner's generic reader too: Switch Pro pads never emulated either");
        pads::g_darnerSettings = "DARNER_GENERIC_PADS=0\n";
        look((1 << 0) | (1 << 2));
        CHECK(pads::g_layerOwn == pads::kSonyBits && pads::emulable(pads::kSwitchPro), "DARNER_GENERIC_PADS=0: a Switch Pro pad may be");
        pads::g_darnerSettings.clear();
        look(1 << 1);  // foxhound's reader
        CHECK(pads::g_layerOwn == pads::kSonyBits, "foxhound's own reader: DualShock 4 and DualSense never emulated");
        SetEnvironmentVariableA("VICTORY_HID_PADS", "0");
        look(1 << 1);
        CHECK(pads::g_layerOwn == 0, "foxhound with VICTORY_HID_PADS=0: they may be");
        SetEnvironmentVariableA("VICTORY_HID_PADS", nullptr);
        {
            // SDL3.dll in the process (a copy of fake_layer.dll by that name stands in for it): SDL reads every kind.
            wchar_t sdl[MAX_PATH];
            wcscpy(sdl, dll);
            wcscpy(wcsrchr(sdl, L'\\') + 1, L"SDL3.dll");
            HMODULE sdlMod = CopyFileW(dll, sdl, FALSE) ? LoadLibraryW(sdl) : nullptr;
            look(0);
            CHECK(sdlMod && pads::g_layerOwn == pads::kPadBits && !pads::emulable(pads::kSwitchPro),
                  "SDL3.dll in the layer: no kind emulated (SDL reads DualShock 4, DualSense and Switch Pro pads)");
            pads::g_emuForce = true;
            CHECK(pads::emulable(pads::kSwitchPro) && pads::emulable(pads::kDualSense), "pad_emulation=2: every kind may be");
            pads::g_emuForce = false;
            if (sdlMod) FreeLibrary(sdlMod);
            DeleteFileW(sdl);
        }
        look(0);
        CHECK(pads::g_layerOwn == 0 && pads::emulable(pads::kDualSense) && pads::emulable(pads::kSwitchPro),
              "a layer with none of them (VIctory, larp or GIMZZY's build without SDL3.dll): every kind may be");
        pads::g_lookNext = ~0ULL;  // the rest decides from what the game gets

        pads::g_hidKind = pads::kDualSense;
        // The layer reads the pad itself: GameInput shows the presses.
        pads::g_hidButtons = 0x1000;  // A held
        g_layerButtons = 0x4;         // GameInput's A
        for (int i = 0; i < 5; ++i) pads::emuTick();
        CHECK(pads::g_xiPatched >= 3, "the layer's XInputGetState, GetCapabilities and SetState imports have stubs");
        CHECK(pads::g_emuMode == pads::kEmuUndecided && !pads::emulable(pads::kDualSense),
              "a pad the layer reads itself (the game gets its presses): that kind is the layer's, no emulation");
        CHECK(lGet(0, &xs) == (realPad ? ERROR_SUCCESS : ERROR_DEVICE_NOT_CONNECTED), "and the layer's XInput passes through");
        // The layer doesn't: GameInput shows nothing. One long press isn't enough (a layer holding its input back, as
        // LarpCity does while it prewarms its pipelines, looks the same): three presses over two seconds.
        pads::g_layerSeen = 0;
        pads::emuResetCounts();
        g_layerButtons = 0;
        pads::g_xinputPad = realPad;
        for (int i = 0; i < 60; ++i) pads::emuTick();
        CHECK(pads::g_emuMode != pads::kEmuOn, "one long press: not emulated yet");
        for (int i = 0; i < 90 && pads::g_emuMode != pads::kEmuOn; ++i) {
            pads::g_hidButtons = (i % 8 < 6) ? 0x1000 : 0;
            pads::emuTick();
            Sleep(35);
        }
        pads::g_hidButtons = 0x1000;
        if (!realPad) {
            CHECK(pads::g_emuMode == pads::kEmuOn && pads::g_emu && pads::g_emu->slot == 0,
                  "a pad the layer doesn't read: shown to it as an Xbox pad in slot 1");
            // The reader thread's write, by hand: A and d-pad up held, left stick pushed.
            pads::g_latest.clear();
            pads::State st;
            st.buttons = 0x1000 | 0x0001;
            st.lx = 12345;
            pads::g_latest.push_back(pads::Latest{1, pads::kDualSense, st, GetTickCount64()});
            pads::emuWrite(GetTickCount64());
            XINPUT_STATE got{};
            CHECK(lGet(0, &got) == ERROR_SUCCESS && got.Gamepad.wButtons == (0x1000 | 0x0001) && got.Gamepad.sThumbLX == 12345,
                  "the layer's XInputGetState(slot 1) gets the pad: buttons and stick");
            const DWORD packet = got.dwPacketNumber;
            pads::emuWrite(GetTickCount64());
            CHECK(lGet(0, &got) == ERROR_SUCCESS && got.dwPacketNumber == packet, "no change, same packet number");
            pads::g_latest[0].state.buttons = 0x2000;
            pads::emuWrite(GetTickCount64());
            CHECK(lGet(0, &got) == ERROR_SUCCESS && got.dwPacketNumber != packet && got.Gamepad.wButtons == 0x2000,
                  "a change, a new packet number");
            CHECK(lGet(1, &got) == ERROR_DEVICE_NOT_CONNECTED, "slots 2-4 stay empty");
            XINPUT_CAPABILITIES caps{};
            CHECK(lCaps(0, &caps) == ERROR_SUCCESS && caps.Type == XINPUT_DEVTYPE_GAMEPAD && caps.SubType == XINPUT_DEVSUBTYPE_GAMEPAD,
                  "XInputGetCapabilities: an Xbox gamepad");
            CHECK(lSet(0) == ERROR_SUCCESS && lSet(1) == ERROR_DEVICE_NOT_CONNECTED, "XInputSetState (rumble) accepted for slot 1");
            pads::g_latest[0].state.buttons = 0x2000 | 0x0002 | 0x4000;
            pads::emuWrite(GetTickCount64());
            pads::keepFromGame();
            CHECK(lGet(0, &got) == ERROR_SUCCESS && got.Gamepad.wButtons == 0x4000, "menu open: d-pad, A and B left out, X kept");
            Sleep(450);
            CHECK(lGet(0, &got) == ERROR_SUCCESS && got.Gamepad.wButtons == (0x2000 | 0x0002 | 0x4000), "menu closed: every button");
            // A layer that reads the pad itself too (larp-dilih reads PlayStation pads beside an XInput pad): with the
            // menu open the emulated pad holds A back, so an A that still reaches the game came from the layer's own
            // reading. Two such presses: emulation off, and that kind is the layer's for the run.
            g_layerButtons = 0x4;
            for (int press = 0; press < 2; ++press) {
                pads::keepFromGame();
                pads::g_hidButtons = 0;
                pads::emuTick();
                pads::keepFromGame();
                pads::g_hidButtons = 0x1000;
                pads::emuTick();
                Sleep(320);
            }
            CHECK(pads::g_emuMode == pads::kEmuUndecided && pads::g_emu->slot == 0xFFFFFFFFu && !pads::emulable(pads::kDualSense),
                  "the layer hands the game an A the emulated pad held back (menu open): emulation off, the kind is the layer's");
            pads::g_layerSeen = 0;
            g_layerButtons = 0;
            Sleep(450);
            // A pad the layer reads itself beside one it doesn't: no Xbox pad (larp's forks and foxhound would drop their
            // own reading of the first for it).
            pads::emuStart("test");
            pads::g_latest.push_back(pads::Latest{2, pads::kSwitchPro, st, GetTickCount64()});
            pads::g_layerOwn = pads::kSonyBits;
            pads::emuWrite(GetTickCount64());
            CHECK(lGet(0, &got) == ERROR_DEVICE_NOT_CONNECTED,
                  "a Switch Pro pad beside a DualSense the layer reads itself: no Xbox pad while both are connected");
            pads::g_latest.erase(pads::g_latest.begin());
            pads::emuWrite(GetTickCount64());
            CHECK(lGet(0, &got) == ERROR_SUCCESS, "the Switch Pro pad alone: shown as an Xbox pad");
            pads::g_layerOwn = 0;
            // A real XInput pad turns up: the emulation stops at once.
            pads::g_xinputPad = true;
            pads::emuTick();
            pads::emuWrite(GetTickCount64());
            CHECK(pads::g_emuMode == pads::kEmuUndecided && pads::g_emu->slot == 0xFFFFFFFFu && lGet(0, &got) == ERROR_DEVICE_NOT_CONNECTED,
                  "an XInput pad connected: emulation off, slot 1 empty again");
            // Kerosene goes (no reader): the pad lapses by itself.
            pads::g_xinputPad = false;
            pads::emuStart("test");
            pads::emuWrite(GetTickCount64());
            CHECK(lGet(0, &got) == ERROR_SUCCESS, "on again");
            pads::g_emuOn = false;  // as when the reader is gone: nothing renews it
            Sleep(1100);
            CHECK(lGet(0, &got) == ERROR_DEVICE_NOT_CONNECTED, "a second after the reader stops: disconnected");
            // A second copy (hot reload) finds the stubs and the pad block, and shares them.
            pads::EmuState* before = pads::g_emu;
            pads::g_emu = nullptr;
            pads::g_xiPatched = 0;
            pads::g_xiNextScan = 0;
            pads::g_xiScans = 0;
            pads::g_emuMode = pads::kEmuUndecided;
            before->slot = 0;
            pads::scanTick();
            CHECK(pads::g_emu == before && pads::g_emuMode == pads::kEmuOn, "a second copy shares the stubs and carries the pad on");
        } else {
            CHECK(pads::g_emuMode != pads::kEmuOn, "with an XInput pad connected nothing is emulated");
        }
    }
    printf("%d failed\n", fails);
    return fails;
}
