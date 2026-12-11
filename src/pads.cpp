// Kerosene - controllers: pads Kerosene reads itself for the menu, and keeping the menu's buttons from the game
// whatever the layer reads the pad with (0.10.2).
//
// The problem (larp builds and the rest): a pad that works in the game, but not in the menu. ViceHook shows plugins two
// kinds of pad: XInput ones (Xbox pads, and whatever Steam Input or DS4Windows shows as one) and, under a layer that
// loads SDL3.dll, what the layer itself reads through SDL_GetGamepadButton (ViceHook src/input.cpp, "from its own
// reads"). Every other pad never reached Kerosene:
//   - PlayStation pads (DualShock 4, DualSense, DualSense Edge) under VIctory, foxhound, Ocean Drive and darner, which
//     read them from HID themselves;
//   - pads under a larp fork whose SDL isn't a separate SDL3.dll, or that reads its pads another way;
//   - Switch Pro controllers (and 8BitDo pads in Switch mode), the same way.
// So Kerosene reads those pads itself, straight from HID, over USB or Bluetooth (as the VISE port does,
// Kerosene-VISE src/vise/vise_pads.cpp; Switch Pro added here). Read only: devices are opened for reading and shared,
// and nothing is ever written to them, so the layer's own reading, rumble, light bar and adaptive triggers are untouched
// (Windows hands every open handle its own copy of each input report). Report layouts: the public ones Linux's
// hid-sony, hid-playstation and hid-nintendo drivers and SDL's HIDAPI drivers read. Nothing to install: HID is part of
// Windows.
//
// A thread of its own reads them, so a pad that stalls (a Bluetooth drop) can never hold up the game's frame. It holds a
// reference to Kerosene.asi and ends by itself 3 s after Kerosene stops asking for pads (unloaded, a hot reload, the
// pause menu), so Kerosene is never unmapped under it; the next read starts it again.
//
// The game: while the menu is open ViceHook hides the d-pad, A and B from XInput and SDL. A pad the layer reads from HID
// still reached the game, so the d-pad moved the menu and the game at once. Every layer hands the game its input
// through the Xbox GameInput interface the game imports (GameInputCreate, gameinput.dll): Kerosene asks that object for a
// reading and filters IGameInputReading::GetGamepadState for the game while the menu is open (d-pad, A, B), which
// covers every pad and every way a layer reads it. The filter is a small stub in memory of its own, never freed (no
// pointer into Kerosene.asi, so unloading or reloading Kerosene can't leave the game calling into nothing); it hides
// the buttons only until a time Kerosene renews every frame, so they come back by themselves 0.4 s after Kerosene stops.
// GameInput layout (GDK GameInput.h, v0; as larp's gameinput.rs implements it; VISE-PORT.md step 5):
//   IGameInput          slot 2 Release, 4 GetCurrentReading(kind, device, IGameInputReading**)
//   IGameInputReading   slot 2 Release, 22 GetGamepadState(GameInputGamepadState*) -> bool
//   GameInputGamepadState.buttons (first field): A 0x4, B 0x8, d-pad up 0x40, down 0x80, left 0x100, right 0x200
// settings.ini: pad_game_filter=0 turns the GameInput filter off (ViceHook's own XInput and SDL blocking stay).
#include "kerosene.h"

#if defined(_WIN32)
extern "C" {
#include <hidsdi.h>  // some SDKs' hidsdi.h has no extern "C" of its own; wrapping it is harmless where it does
}
#include <setupapi.h>
#include <tlhelp32.h>
#ifdef _MSC_VER
#pragma comment(lib, "hid.lib")
#pragma comment(lib, "setupapi.lib")
#endif

#include <atomic>
#include <cctype>
#include <cstddef>
#include <cstring>
#include <cwctype>
#include <mutex>
#include <string>
#include <vector>

namespace pads {
namespace {

// ---- which pads ----------------------------------------------------------------------------------------------
enum Kind { kOther, kDs4, kDualSense, kSwitchPro };
Kind kindOf(USHORT vid, USHORT pid) {
    if (vid == 0x054C) {  // Sony
        if (pid == 0x05C4 || pid == 0x09CC || pid == 0x0BA0) return kDs4;  // DualShock 4 v1, v2, DS4 wireless adapter
        if (pid == 0x0CE6 || pid == 0x0DF2) return kDualSense;            // DualSense, DualSense Edge
    }
    if (vid == 0x057E && pid == 0x2009) return kSwitchPro;  // Nintendo Switch Pro (8BitDo pads in Switch mode too)
    return kOther;
}
const char* kindName(Kind k) {
    return k == kDs4 ? "DualShock 4" : k == kDualSense ? "DualSense" : k == kSwitchPro ? "Switch Pro controller" : "pad";
}
int familyOf(Kind k) { return k == kSwitchPro ? 2 : (k == kDs4 || k == kDualSense) ? 1 : 0; }

// The pad kinds the layer reads by itself (0.11.0), as bits (1 << kDs4, 1 << kDualSense, 1 << kSwitchPro): Kerosene
// never shows such a pad to the layer as an Xbox pad (below). Shown one, the layer would get the same pad twice
// (larp-dilih reads PlayStation pads in the slots XInput leaves free), or drop its own reading for Kerosene's copy and
// with it the DualSense's triggers, light bar, touchpad and the layer's own mouse and keyboard hand-off (LarpCity,
// larp-amd, MiniXS and Vodka read PlayStation pads only while no XInput pad is connected; foxhound the same). What the
// layer's program shows (layerLook) and what the layer was seen doing (emuTick) both go in.
std::atomic<unsigned> g_layerOwn{0};     // from the layer's program and SDL3.dll (layerLook)
std::atomic<unsigned> g_layerSeen{0};    // seen in play: the layer handed the game this kind's presses itself
std::atomic<bool> g_emuForce{false};     // settings.ini pad_emulation=2: emulate even a pad the layer reads itself
unsigned kindBit(Kind k) { return 1u << unsigned(k); }
constexpr unsigned kSonyBits = (1u << kDs4) | (1u << kDualSense);
constexpr unsigned kPadBits = kSonyBits | (1u << kSwitchPro);
// May this kind of pad be shown to the layer as an Xbox pad?
bool emulable(Kind k) {
    return k != kOther && (g_emuForce.load() || !((g_layerOwn.load() | g_layerSeen.load()) & kindBit(k)));
}

struct State {
    WORD buttons = 0;
    BYTE lt = 0, rt = 0;
    SHORT lx = 0, ly = 0, rx = 0, ry = 0;
};

// ---- reports -> XInput's layout ------------------------------------------------------------------------------
WORD hatToDpad(BYTE hat) {  // 0 up, then clockwise; 8 (or more) none
    static const WORD kHat[8] = {0x0001, 0x0001 | 0x0008, 0x0008, 0x0002 | 0x0008,
                                 0x0002, 0x0002 | 0x0004, 0x0004, 0x0001 | 0x0004};
    return hat < 8 ? kHat[hat] : 0;
}
SHORT clampAxis(int v) { return SHORT(v < -32768 ? -32768 : v > 32767 ? 32767 : v); }
SHORT axisX(BYTE v) { return SHORT(int(v) * 257 - 32768); }  // 0..255 -> -32768..32767
SHORT axisY(BYTE v) { return SHORT(32767 - int(v) * 257); }  // down positive -> up positive

// PlayStation: hat + face buttons, then shoulders / sticks / share / options. The PS button and the touchpad click
// have no XInput bit.
void sonyButtons(BYTE b0, BYTE b1, State& s) {
    WORD w = hatToDpad(b0 & 0x0F);
    if (b0 & 0x10) w |= 0x4000;  // square   -> X
    if (b0 & 0x20) w |= 0x1000;  // cross    -> A
    if (b0 & 0x40) w |= 0x2000;  // circle   -> B
    if (b0 & 0x80) w |= 0x8000;  // triangle -> Y
    if (b1 & 0x01) w |= 0x0100;  // L1 -> LB
    if (b1 & 0x02) w |= 0x0200;  // R1 -> RB
    if (b1 & 0x10) w |= 0x0020;  // share / create -> Back
    if (b1 & 0x20) w |= 0x0010;  // options -> Start
    if (b1 & 0x40) w |= 0x0040;  // L3
    if (b1 & 0x80) w |= 0x0080;  // R3
    s.buttons = w;
}
// DualShock 4 layout (also the short report either pad sends over Bluetooth until an app asks for the full one):
// lx ly rx ry b0 b1 b2 l2 r2, from p.
void ds4Layout(const BYTE* p, State& s) {
    s.lx = axisX(p[0]), s.ly = axisY(p[1]), s.rx = axisX(p[2]), s.ry = axisY(p[3]);
    sonyButtons(p[4], p[5], s);
    s.lt = p[7], s.rt = p[8];
}
// DualSense layout (full report): lx ly rx ry l2 r2 counter b0 b1 b2, from p.
void dualSenseLayout(const BYTE* p, State& s) {
    s.lx = axisX(p[0]), s.ly = axisY(p[1]), s.rx = axisX(p[2]), s.ry = axisY(p[3]);
    s.lt = p[4], s.rt = p[5];
    sonyButtons(p[7], p[8], s);
}
bool parseSony(Kind kind, size_t reportSize, const BYTE* b, DWORD n, State& s) {
    if (n < 10) return false;
    switch (b[0]) {
        case 0x01:
            // A DualSense on USB (64-byte reports) sends the full layout as report 1; over Bluetooth report 1 is the short
            // DS4-style one (Windows may pad it to the device's 78-byte report size).
            if (kind == kDualSense && reportSize == 64 && n >= 11) dualSenseLayout(b + 1, s);
            else ds4Layout(b + 1, s);
            return true;
        case 0x11:  // DualShock 4 over Bluetooth, full report
            if (n < 12) return false;
            ds4Layout(b + 3, s);
            return true;
        case 0x31:  // DualSense over Bluetooth, full report
            if (n < 12) return false;
            dualSenseLayout(b + 2, s);
            return true;
        default:
            return false;
    }
}

// Switch Pro, mapped by position (the bottom face button selects, as A does on an Xbox pad): B -> A, A -> B, Y -> X,
// X -> Y. Full reports 0x30 (and 0x21 / 0x31, which carry the same state) once something switched the pad to them (the
// layer's SDL, Steam); 0x3F, the simple report a pad sends over Bluetooth until then.
SHORT axis12(int v) { return clampAxis((v - 2048) * 16); }  // 12-bit, centre about 2048, up positive
bool parseSwitch(const BYTE* b, DWORD n, State& s) {
    if (b[0] == 0x30 || b[0] == 0x21 || b[0] == 0x31) {
        if (n < 12) return false;
        const BYTE r = b[3], m = b[4], l = b[5];
        WORD w = 0;
        if (l & 0x02) w |= 0x0001;  // up
        if (l & 0x01) w |= 0x0002;  // down
        if (l & 0x08) w |= 0x0004;  // left
        if (l & 0x04) w |= 0x0008;  // right
        if (r & 0x04) w |= 0x1000;  // B (bottom) -> A
        if (r & 0x08) w |= 0x2000;  // A (right)  -> B
        if (r & 0x01) w |= 0x4000;  // Y (left)   -> X
        if (r & 0x02) w |= 0x8000;  // X (top)    -> Y
        if (l & 0x40) w |= 0x0100;  // L -> LB
        if (r & 0x40) w |= 0x0200;  // R -> RB
        if (m & 0x01) w |= 0x0020;  // minus -> Back
        if (m & 0x02) w |= 0x0010;  // plus -> Start
        if (m & 0x08) w |= 0x0040;  // left stick click
        if (m & 0x04) w |= 0x0080;  // right stick click
        s.buttons = w;
        s.lt = (l & 0x80) ? 255 : 0;  // ZL
        s.rt = (r & 0x80) ? 255 : 0;  // ZR
        s.lx = axis12(b[6] | ((b[7] & 0x0F) << 8)), s.ly = axis12((b[7] >> 4) | (b[8] << 4));
        s.rx = axis12(b[9] | ((b[10] & 0x0F) << 8)), s.ry = axis12((b[10] >> 4) | (b[11] << 4));
        return true;
    }
    if (b[0] == 0x3F) {
        if (n < 12) return false;
        const BYTE b1 = b[1], b2 = b[2];
        WORD w = hatToDpad(b[3]);
        if (b1 & 0x01) w |= 0x1000;  // B -> A
        if (b1 & 0x02) w |= 0x2000;  // A -> B
        if (b1 & 0x04) w |= 0x4000;  // Y -> X
        if (b1 & 0x08) w |= 0x8000;  // X -> Y
        if (b1 & 0x10) w |= 0x0100;  // L
        if (b1 & 0x20) w |= 0x0200;  // R
        if (b2 & 0x01) w |= 0x0020;  // minus
        if (b2 & 0x02) w |= 0x0010;  // plus
        if (b2 & 0x04) w |= 0x0040;  // left stick click
        if (b2 & 0x08) w |= 0x0080;  // right stick click
        s.buttons = w;
        s.lt = (b1 & 0x40) ? 255 : 0, s.rt = (b1 & 0x80) ? 255 : 0;
        auto u16 = [&](int o) { return int(b[o]) | (int(b[o + 1]) << 8); };  // 0..65535, centre 0x8000, down positive
        s.lx = clampAxis(u16(4) - 32768), s.ly = clampAxis(32767 - u16(6));
        s.rx = clampAxis(u16(8) - 32768), s.ry = clampAxis(32767 - u16(10));
        return true;
    }
    return false;
}

// ---- what the reader thread hands over ----------------------------------------------------------------------
struct Latest {
    int id;
    Kind kind;
    State state;
    ULONGLONG at;  // when its newest report came
};
std::mutex g_mutex;               // guards g_latest and g_logs
std::vector<Latest> g_latest;     // one entry per open pad
std::vector<std::string> g_logs;  // lines for Kerosene's log, written on the script thread (pads::tick)

// Each pad's line once per game session (the reader thread starts again after every pause, load or hot reload).
std::vector<std::wstring> g_said;  // guarded by g_mutex
bool firstTime(const std::wstring& key) {
    std::lock_guard<std::mutex> lk(g_mutex);
    for (const std::wstring& k : g_said)
        if (k == key) return false;
    if (g_said.size() < 64) g_said.push_back(key);
    return true;
}

void logLater(const std::string& line) {
    std::lock_guard<std::mutex> lk(g_mutex);
    if (g_logs.size() < 64) g_logs.push_back(line);
}
void publish(int id, Kind kind, const State& s) {
    std::lock_guard<std::mutex> lk(g_mutex);
    for (Latest& l : g_latest)
        if (l.id == id) {
            l.state = s, l.at = GetTickCount64();
            return;
        }
    g_latest.push_back(Latest{id, kind, s, GetTickCount64()});
}
void forget(int id) {
    std::lock_guard<std::mutex> lk(g_mutex);
    for (size_t i = 0; i < g_latest.size(); ++i)
        if (g_latest[i].id == id) {
            g_latest.erase(g_latest.begin() + long(i));
            return;
        }
}

// ---- the reader thread ---------------------------------------------------------------------------------------
struct Dev {
    std::wstring path;
    HANDLE h = INVALID_HANDLE_VALUE;
    HANDLE ev = nullptr;
    OVERLAPPED ov{};
    std::vector<BYTE> buf;
    bool pending = false;
    Kind kind = kOther;
    int id = 0;
};
int g_nextId = 1;                      // reader thread only
std::atomic<ULONGLONG> g_wanted{0};    // the last time Kerosene asked for pads
std::atomic<bool> g_running{false};
std::atomic<bool> g_stop{false};
std::atomic<int> g_open{0};
std::atomic<bool> g_emuOn{false};      // a pad is emulated for the layer: the reader writes it (and keeps running)

void closeDev(Dev& d) {
    forget(d.id);
    if (d.h != INVALID_HANDLE_VALUE) {
        if (d.pending) {
            CancelIoEx(d.h, &d.ov);
            DWORD got = 0;
            GetOverlappedResult(d.h, &d.ov, &got, TRUE);  // the buffer stays ours until the cancelled read is done
        }
        CloseHandle(d.h);
    }
    if (d.ev) CloseHandle(d.ev);
    d.h = INVALID_HANDLE_VALUE;
    d.ev = nullptr;
    d.pending = false;
}

bool icontains(std::wstring s, const wchar_t* what) {
    for (auto& c : s) c = wchar_t(towlower(c));
    return s.find(what) != std::wstring::npos;
}

// Pads present now that devs doesn't have open yet.
void scan(std::vector<Dev>& devs) {
    GUID hid;
    HidD_GetHidGuid(&hid);
    HDEVINFO set = SetupDiGetClassDevsW(&hid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) return;
    SP_DEVICE_INTERFACE_DATA ifd{};
    ifd.cbSize = sizeof(ifd);
    for (DWORD i = 0; SetupDiEnumDeviceInterfaces(set, nullptr, &hid, i, &ifd); ++i) {
        DWORD need = 0;
        SetupDiGetDeviceInterfaceDetailW(set, &ifd, nullptr, 0, &need, nullptr);
        if (!need) continue;
        std::vector<BYTE> mem(need);
        auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(mem.data());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!SetupDiGetDeviceInterfaceDetailW(set, &ifd, detail, need, nullptr, nullptr)) continue;
        const std::wstring path = detail->DevicePath;
        bool have = false;
        for (const Dev& d : devs) have = have || d.path == path;
        if (have) continue;
        // Attributes first, with no access asked (keyboards and mice can be opened this way too, harmlessly).
        HANDLE probe = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (probe == INVALID_HANDLE_VALUE) continue;
        HIDD_ATTRIBUTES at{};
        at.Size = sizeof(at);
        const Kind kind = HidD_GetAttributes(probe, &at) ? kindOf(at.VendorID, at.ProductID) : kOther;
        // Only the pad's main collection (usage page 1, gamepad 5 or joystick 4): a pad can have others.
        bool padCollection = false;
        PHIDP_PREPARSED_DATA pp = nullptr;
        HIDP_CAPS caps{};
        if (kind != kOther && HidD_GetPreparsedData(probe, &pp)) {
            if (HidP_GetCaps(pp, &caps) == HIDP_STATUS_SUCCESS)
                padCollection = caps.UsagePage == 0x01 && (caps.Usage == 0x05 || caps.Usage == 0x04);
            HidD_FreePreparsedData(pp);
        }
        CloseHandle(probe);
        if (kind == kOther || !padCollection) continue;
        Dev d;
        d.path = path;
        d.kind = kind;
        d.id = g_nextId++;
        d.h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                          FILE_FLAG_OVERLAPPED, nullptr);
        if (d.h == INVALID_HANDLE_VALUE) {
            // Hidden (HidHide) or held exclusively: then a remapper shows it as an XInput pad, read through ViceHook.
            // Tried again at every look (it may come free); said once.
            if (firstTime(L"x" + path)) {
                logLater(util::fmt("pads: a %s is connected but can't be opened for reading (hidden by HidHide, or held "
                                   "by another program): it reaches the menu if a remapper shows it as an Xbox pad",
                                   kindName(kind)));
            }
            continue;
        }
        d.buf.assign(caps.InputReportByteLength ? caps.InputReportByteLength : 128, 0);
        d.ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        const bool bt = icontains(path, L"00001124-0000-1000-8000-00805f9b34fb") || icontains(path, L"bthledevice");
        if (firstTime(L"o" + path))
            logLater(util::fmt("pads: %s (%s) read for the menu by Kerosene itself (HID, read only)", kindName(kind),
                               bt ? "Bluetooth" : "USB"));
        devs.push_back(std::move(d));
    }
    SetupDiDestroyDeviceInfoList(set);
}

void emuWrite(ULONGLONG now);
void xinputLook(ULONGLONG now);

void threadBody() {
    std::vector<Dev> devs;
    ULONGLONG nextScan = 0;
    while (!g_stop.load()) {
        const ULONGLONG now = GetTickCount64();
        // Kerosene stopped asking: end (a new read starts the thread again). The script thread may have written a time
        // just after `now` was taken, so a newer one counts as "just asked", never as an unsigned wrap. While the pad is
        // emulated for the layer the thread goes on (the game's pause menu stops Kerosene's frames, not the pad), unless
        // another copy of Kerosene runs the game now (after a hot reload): its own reader takes over.
        const ULONGLONG wanted = g_wanted.load();
        const bool idle = now > wanted && now - wanted > 3000;
        if (idle && (!g_emuOn.load() || instance::otherCopyOwns())) break;
        if (now >= nextScan) {
            nextScan = now + 2000;  // pads come and go: look for new ones every 2 s
            scan(devs);
        }
        // Start a read on every pad that has none running.
        for (Dev& d : devs) {
            if (d.h == INVALID_HANDLE_VALUE || d.pending) continue;
            ResetEvent(d.ev);
            d.ov = OVERLAPPED{};
            d.ov.hEvent = d.ev;
            if (ReadFile(d.h, d.buf.data(), DWORD(d.buf.size()), nullptr, &d.ov) || GetLastError() == ERROR_IO_PENDING) {
                d.pending = true;
            } else {
                logLater(util::fmt("pads: %s disconnected", kindName(d.kind)));
                closeDev(d);
            }
        }
        HANDLE evs[MAXIMUM_WAIT_OBJECTS];
        DWORD n = 0;
        for (Dev& d : devs)
            if (d.pending && n < MAXIMUM_WAIT_OBJECTS) evs[n++] = d.ev;
        if (n) WaitForMultipleObjects(n, evs, FALSE, 20);
        else Sleep(50);
        // Collect finished reads.
        for (Dev& d : devs) {
            if (!d.pending) continue;
            DWORD got = 0;
            if (!GetOverlappedResult(d.h, &d.ov, &got, FALSE)) {
                if (GetLastError() == ERROR_IO_INCOMPLETE) continue;
                d.pending = false;
                logLater(util::fmt("pads: %s disconnected", kindName(d.kind)));
                closeDev(d);
                continue;
            }
            d.pending = false;
            State s;
            const bool ok = d.kind == kSwitchPro ? parseSwitch(d.buf.data(), got, s)
                                                 : parseSony(d.kind, d.buf.size(), d.buf.data(), got, s);
            if (ok) publish(d.id, d.kind, s);
        }
        // Drop pads that went away (found again at the next look if they come back).
        for (size_t i = devs.size(); i-- > 0;)
            if (devs[i].h == INVALID_HANDLE_VALUE) devs.erase(devs.begin() + long(i));
        g_open.store(int(devs.size()));
        xinputLook(now);
        emuWrite(now);
    }
    for (Dev& d : devs) closeDev(d);
    g_open.store(0);
}

#ifdef _MSC_VER
DWORD runGuarded() {
    __try {
        threadBody();
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return GetExceptionCode();
    }
}
#else
DWORD runGuarded() {
    threadBody();
    return 0;
}
#endif

DWORD WINAPI threadMain(void* self) {
    const DWORD code = runGuarded();
    if (code) logLater(util::fmt("pads: the HID reader stopped (exception 0x%08lX); pads read through ViceHook still work",
                                 static_cast<unsigned long>(code)));
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        g_latest.clear();
    }
    g_running.store(false);
    // Lets Kerosene.asi go: if it was unloaded meanwhile, it unloads now, from this thread.
    FreeLibraryAndExitThread(static_cast<HMODULE>(self), 0);
    return 0;
}

std::atomic<bool> g_failedStart{false};
void ensureThread() {
    g_wanted.store(GetTickCount64());
    if (g_running.load() || g_stop.load() || g_failedStart.load()) return;
    // The thread's own reference to Kerosene.asi, so it is never unmapped while the thread runs.
    HMODULE self = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&threadMain), &self)) {
        g_failedStart = true;
        return;
    }
    g_running.store(true);
    HANDLE t = CreateThread(nullptr, 0, threadMain, self, 0, nullptr);
    if (!t) {
        g_running.store(false);
        g_failedStart = true;
        FreeLibrary(self);
        return;
    }
    CloseHandle(t);
}

// ---- the game: GameInput ---------------------------------------------------------------------------------------
// The stub that takes IGameInputReading::GetGamepadState's place (x64, assembled and checked; see the top). With its
// data block d: call d->orig(self, out); if it returned true and out isn't null: t = GetTickCount64(); if t < d->until,
// out->buttons &= d->keep (the menu's buttons); if t < d->injUntil, out->leftTrigger = max(it, d->injLT) and
// out->rightTrigger = max(it, d->injRT) (W and S in the driver's seat, below); return what the original returned.
// The three zeroed imm64 fields take d's address. (A stub of 0.10.2's first builds, without the triggers, is left in
// place after a hot reload and called by the new one.)
const unsigned char kStub[] = {
    0x56, 0x53, 0x48, 0x83, 0xEC, 0x28, 0x48, 0x89, 0xD6, 0x49, 0xBA, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x41,
    0xFF, 0x12, 0x89, 0xC3, 0x84, 0xDB, 0x74, 0x50, 0x48, 0x85, 0xF6, 0x74, 0x4B, 0x49, 0xBA, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x41, 0xFF, 0x52, 0x10, 0x49, 0xBA, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x49, 0x3B, 0x42,
    0x08, 0x73, 0x07, 0x45, 0x8B, 0x5A, 0x18, 0x44, 0x21, 0x1E, 0x49, 0x3B, 0x42, 0x20, 0x73, 0x20, 0xF3, 0x0F, 0x10, 0x46,
    0x04, 0xF3, 0x41, 0x0F, 0x5F, 0x42, 0x28, 0xF3, 0x0F, 0x11, 0x46, 0x04, 0xF3, 0x0F, 0x10, 0x46, 0x08, 0xF3, 0x41, 0x0F,
    0x5F, 0x42, 0x2C, 0xF3, 0x0F, 0x11, 0x46, 0x08, 0x89, 0xD8, 0x48, 0x83, 0xC4, 0x28, 0x5B, 0x5E, 0xC3};
const size_t kStubImm[3] = {11, 35, 49};
struct StubData {
    void* orig;                 // +0  the reading's own GetGamepadState
    volatile ULONGLONG until;   // +8  hide the buttons while GetTickCount64() is below this
    void* now;                  // +16 GetTickCount64
    uint32_t keep;              // +24 the buttons left in
    uint32_t magic;             // +28 kMagic: a stub of Kerosene's (any copy's)
    volatile ULONGLONG injUntil;  // +32 add the triggers below while GetTickCount64() is below this
    volatile float injLT;       // +40 the least left trigger the game gets (brake / reverse)
    volatile float injRT;       // +44 the least right trigger (throttle)
};
static_assert(offsetof(StubData, until) == 8 && offsetof(StubData, now) == 16 && offsetof(StubData, keep) == 24 &&
                  offsetof(StubData, injUntil) == 32 && offsetof(StubData, injLT) == 40 && offsetof(StubData, injRT) == 44,
              "the stub reads these offsets");
constexpr uint32_t kMagic = 0x4E53524B;  // "KRSN"
constexpr uint32_t kGiNav = 0x4 | 0x8 | 0x40 | 0x80 | 0x100 | 0x200;  // A, B, d-pad
constexpr uint32_t kKindKeyboard = 0x10, kKindGamepad = 0x40000;
constexpr int kSlotGamepadState = 22;

std::vector<StubData*> g_stubs;  // script thread only
bool g_settingsRead = false;
bool g_filterEnabled = true;     // settings.ini pad_game_filter
bool g_emuEnabled = true;        // settings.ini pad_emulation
bool g_keysEnabled = true;       // settings.ini menu_keys_only
bool g_driveEnabled = true;      // settings.ini keyboard_driving
void* g_giInput = nullptr;       // the layer's IGameInput, created once through the game's import and kept
bool g_giUnreachable = false;    // no GameInputCreate to be had (said in the log)
bool g_giPadDone = false;        // the gamepad reading's table has the pad filter (or it can't: said in the log)
bool g_giKeysDone = false;       // the keyboard reading's table has the key filter (or it can't)
ULONGLONG g_giNext = 0;
char g_giWhy[256] = "";
bool g_padSeen = false;
ULONGLONG g_lastKeep = 0;        // the last frame keepFromGame was asked for (the menu is open)

bool readable(const void* p, size_t n) {
    MEMORY_BASIC_INFORMATION mbi{};
    if (!p || !VirtualQuery(p, &mbi, sizeof(mbi)) || mbi.State != MEM_COMMIT) return false;
    if (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) return false;
    return static_cast<const BYTE*>(p) + n <= static_cast<const BYTE*>(mbi.BaseAddress) + mbi.RegionSize;
}

// Is `code` a copy of `tmpl` (its imm64 fields aside)? Then its data block (the first imm64), else null.
void* stubDataOf(const void* code, const unsigned char* tmpl, size_t size, const size_t* imm, int nimm) {
    if (!readable(code, size)) return nullptr;
    const BYTE* c = static_cast<const BYTE*>(code);
    for (size_t i = 0; i < size; ++i) {
        bool inImm = false;
        for (int k = 0; k < nimm; ++k) inImm = inImm || (i >= imm[k] && i < imm[k] + 8);
        if (!inImm && c[i] != tmpl[i]) return nullptr;
    }
    void* d = nullptr;
    std::memcpy(&d, c + imm[0], sizeof(d));
    return d;
}

// A stub already in the slot (put there by an earlier copy of Kerosene, before a hot reload): its data, else null.
StubData* stubAt(void* code) {
    auto* d = static_cast<StubData*>(stubDataOf(code, kStub, sizeof(kStub), kStubImm, 3));
    return d && readable(d, sizeof(StubData)) && d->magic == kMagic ? d : nullptr;
}

// Code from a template with its imm64 fields set to `data`, in executable memory of its own, never freed (the layer
// may call it at any time from then on). Null if memory can't be had.
void* makeCode(const unsigned char* tmpl, size_t size, const size_t* imm, int nimm, void* data) {
    auto* code = static_cast<BYTE*>(VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!code) return nullptr;
    std::memcpy(code, tmpl, size);
    for (int k = 0; k < nimm; ++k) std::memcpy(code + imm[k], &data, sizeof(data));
    DWORD old = 0;
    if (!VirtualProtect(code, size, PAGE_EXECUTE_READ, &old)) {
        VirtualFree(code, 0, MEM_RELEASE);
        return nullptr;
    }
    FlushInstructionCache(GetCurrentProcess(), code, size);
    return code;
}
void* tickCount64() { return reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetTickCount64")); }

// A new GetGamepadState stub calling orig: its data (code: where its code is). Null if memory can't be had.
StubData* makeStub(void* orig, void** codeOut) {
    auto* d = static_cast<StubData*>(VirtualAlloc(nullptr, sizeof(StubData), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!d) return nullptr;
    d->orig = orig;
    d->until = 0;
    d->now = tickCount64();
    d->keep = ~kGiNav;
    d->magic = kMagic;
    d->injUntil = 0;
    d->injLT = d->injRT = 0.0f;
    void* code = d->now ? makeCode(kStub, sizeof(kStub), kStubImm, 3, d) : nullptr;
    if (!code) {
        VirtualFree(d, 0, MEM_RELEASE);
        return nullptr;
    }
    *codeOut = code;
    return d;  // never freed, like its code
}

bool writeSlot(void** slot, void* value) {
    DWORD old = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) return false;
    InterlockedExchangePointer(slot, value);
    VirtualProtect(slot, sizeof(void*), old, &old);
    return true;
}

void useStub(StubData* d) {
    for (StubData* s : g_stubs)
        if (s == d) return;
    g_stubs.push_back(d);
}

// ---- the keyboard: only the menu's keys kept from the game ----------------------------------------------------
// Up to 0.10.1 the open menu kept the whole keyboard from the game (ViceHook's blockGameInput hides every key from
// GetAsyncKeyState): you couldn't walk or drive with WASD while it was open. As in the VISE port (Kerosene-VISE
// src/vise/vise_input.cpp, plan step 5, tested on every layer it scanned): with the menu open only the keys the menu
// uses are kept from the game (arrows, numpad 0 2 4 5 6 8, Enter, Backspace and the menu key); typing in a text box,
// setting a hotkey, freecam and noclip still keep every key. Every way a layer reads the keyboard is covered:
//   GetAsyncKeyState, GetKeyState   (larp and its forks poll every key with GetAsyncKeyState)  a blocked key reads 0
//   GetKeyboardState                a blocked key isn't held (its toggle bit stays)
//   GetRawInputData                 (VIctory, darner, Vodka, GIMZZY's build)  a blocked key's press becomes an unassigned
//                                   key (0xFF); its release passes, so nothing sticks
//   the game's GameInput reading    GetKeyCount / GetKeyState (slots 14 and 15) leave the blocked keys out
// The first four in the layer's own modules' import tables (its .exe and the DLLs beside it, and the game image), the
// last in the reading's vtable. Unlike VISE's (functions inside the plugin, put back on unload) these are stubs in
// memory of their own, never freed, reading one block (KeyBlock): the keys, and until when. Kerosene renews the time
// every frame it needs it, so the keys come back by themselves 0.4 s after the menu closes or Kerosene stops, and a hot
// reload's copy shares the same stubs. If none of the layer's keyboard imports turns up, the menu keeps the whole
// keyboard as before (ViceHook). settings.ini: menu_keys_only=0 does that anyway.
// Each stub: d->orig is the function it replaced, d->kb the block, d->now GetTickCount64 (and for GetKeyCount, d->orig2
// the reading's own GetKeyState). Assembled, and checked with Windows' calling convention (tests\pads\pads_test.cpp).
const unsigned char kKeyStub[] = {  // GetAsyncKeyState / GetKeyState(int vk) -> SHORT
    0x56, 0x53, 0x48, 0x83, 0xEC, 0x28, 0x89, 0xCE, 0x49, 0xBA, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x41, 0xFF,
    0x12, 0x89, 0xC3, 0x81, 0xFE, 0xFF, 0x00, 0x00, 0x00, 0x77, 0x2B, 0x49, 0xBA, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x41, 0xFF, 0x52, 0x10, 0x49, 0xBA, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x4D, 0x8B, 0x5A, 0x08, 0x49,
    0x3B, 0x43, 0x08, 0x73, 0x09, 0x41, 0x0F, 0xA3, 0x73, 0x10, 0x73, 0x02, 0x31, 0xDB, 0x89, 0xD8, 0x48, 0x83, 0xC4, 0x28,
    0x5B, 0x5E, 0xC3};
const unsigned char kKbsStub[] = {  // GetKeyboardState(BYTE[256]) -> BOOL
    0x56, 0x53, 0x48, 0x83, 0xEC, 0x28, 0x48, 0x89, 0xCE, 0x49, 0xBA, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x41,
    0xFF, 0x12, 0x89, 0xC3, 0x85, 0xDB, 0x74, 0x3E, 0x48, 0x85, 0xF6, 0x74, 0x39, 0x49, 0xBA, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x41, 0xFF, 0x52, 0x10, 0x49, 0xBA, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x4D, 0x8B, 0x5A,
    0x08, 0x49, 0x3B, 0x43, 0x08, 0x73, 0x17, 0x31, 0xC9, 0x41, 0x0F, 0xA3, 0x4B, 0x10, 0x73, 0x04, 0x80, 0x24, 0x0E, 0x7F,
    0xFF, 0xC1, 0x81, 0xF9, 0x00, 0x01, 0x00, 0x00, 0x72, 0xEB, 0x89, 0xD8, 0x48, 0x83, 0xC4, 0x28, 0x5B, 0x5E, 0xC3};
const unsigned char kRawStub[] = {  // GetRawInputData(h, cmd, data, size, headerSize) -> UINT
    0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x89, 0xD6, 0x4C, 0x89, 0xC7, 0x48, 0x8B, 0x44, 0x24, 0x70, 0x48, 0x89, 0x44,
    0x24, 0x20, 0x49, 0xBA, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x41, 0xFF, 0x12, 0x89, 0xC3, 0x81, 0xFE, 0x03,
    0x00, 0x00, 0x10, 0x75, 0x5D, 0x48, 0x85, 0xFF, 0x74, 0x58, 0x83, 0xFB, 0xFF, 0x74, 0x53, 0x83, 0xFB, 0x28, 0x72, 0x4E,
    0x83, 0x3F, 0x01, 0x75, 0x49, 0x66, 0xF7, 0x47, 0x1A, 0x01, 0x00, 0x75, 0x41, 0x49, 0xBA, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x41, 0xFF, 0x52, 0x10, 0x49, 0xBA, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x4D, 0x8B, 0x5A,
    0x08, 0x49, 0x3B, 0x43, 0x08, 0x73, 0x1F, 0x0F, 0xB7, 0x4F, 0x1E, 0x81, 0xF9, 0xFF, 0x00, 0x00, 0x00, 0x77, 0x13, 0x41,
    0x0F, 0xA3, 0x4B, 0x10, 0x73, 0x0C, 0x66, 0xC7, 0x47, 0x1E, 0xFF, 0x00, 0x66, 0xC7, 0x47, 0x18, 0x00, 0x00, 0x89, 0xD8,
    0x48, 0x83, 0xC4, 0x30, 0x5B, 0x5F, 0x5E, 0xC3};
const unsigned char kGisStub[] = {  // IGameInputReading::GetKeyState(count, GameInputKeyState*) -> uint32
    0x56, 0x57, 0x53, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x48, 0x81, 0xEC, 0x28, 0x0C, 0x00, 0x00, 0x48, 0x89, 0xCE, 0x41,
    0x89, 0xD4, 0x4D, 0x89, 0xC5, 0x49, 0xBA, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x41, 0xFF, 0x52, 0x10, 0x49,
    0xBA, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x4D, 0x8B, 0x5A, 0x08, 0x49, 0x3B, 0x43, 0x08, 0x73, 0x7B, 0x4D,
    0x85, 0xED, 0x74, 0x76, 0x48, 0x89, 0xF1, 0xBA, 0x00, 0x01, 0x00, 0x00, 0x4C, 0x8D, 0x44, 0x24, 0x20, 0x41, 0xFF, 0x12,
    0x89, 0xC3, 0x81, 0xFB, 0x00, 0x01, 0x00, 0x00, 0x76, 0x05, 0xBB, 0x00, 0x01, 0x00, 0x00, 0x45, 0x31, 0xF6, 0x31, 0xFF,
    0x39, 0xDF, 0x73, 0x42, 0x48, 0x6B, 0xC7, 0x0C, 0x48, 0x8D, 0x4C, 0x04, 0x20, 0x0F, 0xB6, 0x51, 0x08, 0x49, 0xBA, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x4D, 0x8B, 0x5A, 0x08, 0x41, 0x0F, 0xA3, 0x53, 0x10, 0x72, 0x1C, 0x45, 0x39,
    0xE6, 0x73, 0x14, 0x4D, 0x6B, 0xCE, 0x0C, 0x48, 0x8B, 0x01, 0x4B, 0x89, 0x44, 0x0D, 0x00, 0x8B, 0x41, 0x08, 0x43, 0x89,
    0x44, 0x0D, 0x08, 0x41, 0xFF, 0xC6, 0xFF, 0xC7, 0xEB, 0xBA, 0x44, 0x89, 0xF0, 0x44, 0x39, 0xE0, 0x41, 0x0F, 0x47, 0xC4,
    0xEB, 0x16, 0x48, 0x89, 0xF1, 0x44, 0x89, 0xE2, 0x4D, 0x89, 0xE8, 0x49, 0xBA, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x41, 0xFF, 0x12, 0x48, 0x81, 0xC4, 0x28, 0x0C, 0x00, 0x00, 0x41, 0x5E, 0x41, 0x5D, 0x41, 0x5C, 0x5B, 0x5F, 0x5E,
    0xC3};
const unsigned char kGicStub[] = {  // IGameInputReading::GetKeyCount() -> uint32
    0x56, 0x57, 0x53, 0x41, 0x56, 0x48, 0x81, 0xEC, 0x28, 0x0C, 0x00, 0x00, 0x48, 0x89, 0xCE, 0x49, 0xBA, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x41, 0xFF, 0x52, 0x10, 0x49, 0xBA, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x4D,
    0x8B, 0x5A, 0x08, 0x49, 0x3B, 0x43, 0x08, 0x73, 0x53, 0x48, 0x89, 0xF1, 0xBA, 0x00, 0x01, 0x00, 0x00, 0x4C, 0x8D, 0x44,
    0x24, 0x20, 0x41, 0xFF, 0x52, 0x20, 0x89, 0xC3, 0x81, 0xFB, 0x00, 0x01, 0x00, 0x00, 0x76, 0x05, 0xBB, 0x00, 0x01, 0x00,
    0x00, 0x45, 0x31, 0xF6, 0x31, 0xFF, 0x39, 0xDF, 0x73, 0x25, 0x48, 0x6B, 0xC7, 0x0C, 0x0F, 0xB6, 0x54, 0x04, 0x28, 0x49,
    0xBA, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x4D, 0x8B, 0x5A, 0x08, 0x41, 0x0F, 0xA3, 0x53, 0x10, 0x72, 0x03,
    0x41, 0xFF, 0xC6, 0xFF, 0xC7, 0xEB, 0xD7, 0x44, 0x89, 0xF0, 0xEB, 0x10, 0x48, 0x89, 0xF1, 0x49, 0xBA, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x41, 0xFF, 0x12, 0x48, 0x81, 0xC4, 0x28, 0x0C, 0x00, 0x00, 0x41, 0x5E, 0x5B, 0x5F, 0x5E,
    0xC3};
const size_t kKeyStubImm[] = {10, 33, 47};
const size_t kKbsStubImm[] = {11, 35, 49};
const size_t kRawStubImm[] = {24, 75, 89};
const size_t kGisStubImm[] = {27, 41, 119, 193};
const size_t kGicStubImm[] = {17, 31, 101, 137};
struct KeyBlock {
    uint32_t magic;
    uint32_t unused;
    volatile ULONGLONG until;  // +8  the keys are kept while GetTickCount64() is below this
    BYTE bits[32];             // +16 bit vk: kept from the game
};
static_assert(offsetof(KeyBlock, until) == 8 && offsetof(KeyBlock, bits) == 16, "the stubs read these offsets");
struct KeyData {
    void* orig;      // +0
    KeyBlock* kb;    // +8
    void* now;       // +16 GetTickCount64
    uint32_t magic;  // +24
    uint32_t kind;   // +28 the stub's template (KeyKind)
    void* orig2;     // +32 GetKeyCount's: the reading's own GetKeyState
};
static_assert(offsetof(KeyData, kb) == 8 && offsetof(KeyData, now) == 16 && offsetof(KeyData, orig2) == 32,
              "the stubs read these offsets");
enum KeyKind { kKeyPoll, kKeyBoard, kKeyRaw, kKeyGiState, kKeyGiCount };
struct KeyTemplate { const unsigned char* code; size_t size; const size_t* imm; int nimm; };
const KeyTemplate kKeyTemplates[] = {
    {kKeyStub, sizeof(kKeyStub), kKeyStubImm, 3}, {kKbsStub, sizeof(kKbsStub), kKbsStubImm, 3},
    {kRawStub, sizeof(kRawStub), kRawStubImm, 3}, {kGisStub, sizeof(kGisStub), kGisStubImm, 4},
    {kGicStub, sizeof(kGicStub), kGicStubImm, 4}};
constexpr uint32_t kKbMagic = 0x424B4B52;  // "RKKB"
constexpr uint32_t kKdMagic = 0x444B4B52;  // "RKKD"
constexpr int kSlotKeyCount = 14, kSlotKeyState = 15;

KeyBlock* g_kb = nullptr;  // made once (or found through an earlier copy's stub); never freed
int g_keyImports = 0;      // keyboard import slots of the layer with a stub
int g_giKeyTables = 0;     // GameInput reading tables with the key stubs
BYTE g_keyReq[32];         // this frame's requests (pads::block), put in g_kb by the next pads::tick
bool g_keyReqAny = false;
bool g_allKeysReq = false;       // this frame asked for every key (typing, a hotkey being set, freecam, noclip)
bool g_allKeysLast = false;      // ... and last frame's, as publishKeys saw it
bool g_menuKeysAsked = false;     // last frame asked for the menu's keys only (the menu is open): the check below
void** g_layerAsyncSlot = nullptr;  // the layer .exe's own GetAsyncKeyState import (with its stub), for the check

KeyData* keyStubAt(void* code) {
    for (const KeyTemplate& t : kKeyTemplates) {
        auto* d = static_cast<KeyData*>(stubDataOf(code, t.code, t.size, t.imm, t.nimm));
        if (d && readable(d, sizeof(KeyData)) && d->magic == kKdMagic && readable(d->kb, sizeof(KeyBlock)) &&
            d->kb->magic == kKbMagic)
            return d;
    }
    return nullptr;
}

KeyBlock* keyBlock() {
    if (g_kb) return g_kb;
    auto* b = static_cast<KeyBlock*>(VirtualAlloc(nullptr, sizeof(KeyBlock), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!b) return nullptr;
    b->magic = kKbMagic;
    g_kb = b;
    return b;
}

// A key stub of `kind` for orig in slot (an import or a vtable entry), or the one already there (an earlier copy's).
bool putKeyStub(void** slot, KeyKind kind, void* orig2 = nullptr) {
    void* cur = *slot;
    if (KeyData* x = keyStubAt(cur)) {
        if (!g_kb) g_kb = x->kb;
        return true;
    }
    if (!readable(cur, 1) || !keyBlock()) return false;
    auto* d = static_cast<KeyData*>(VirtualAlloc(nullptr, sizeof(KeyData), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!d) return false;
    d->orig = cur;
    d->kb = g_kb;
    d->now = tickCount64();
    d->magic = kKdMagic;
    d->kind = uint32_t(kind);
    d->orig2 = orig2;
    const KeyTemplate& t = kKeyTemplates[kind];
    void* code = d->now ? makeCode(t.code, t.size, t.imm, t.nimm, d) : nullptr;
    return code && writeSlot(slot, code);  // on failure the data (and code) stay unused: harmless
}

// GameInput keyboard readings: GetKeyState, then GetKeyCount (which reads the keys through the original GetKeyState).
bool hookReadingKeys(void** vtbl) {
    if (!readable(vtbl + kSlotKeyCount, 2 * sizeof(void*))) return false;
    void* state = vtbl[kSlotKeyState];
    if (KeyData* x = keyStubAt(state)) state = x->orig;  // the original, for GetKeyCount's stub
    if (!putKeyStub(&vtbl[kSlotKeyState], kKeyGiState)) return false;
    return putKeyStub(&vtbl[kSlotKeyCount], kKeyGiCount, state);
}

// The keys the open menu uses (VISE-PORT.md step 5), or every key but the mouse buttons.
void addMenuKeys(BYTE* bits) {
    static const int kKeys[] = {VK_UP,      VK_DOWN,    VK_LEFT,    VK_RIGHT,   VK_RETURN,  VK_BACK,
                                VK_NUMPAD0, VK_NUMPAD2, VK_NUMPAD4, VK_NUMPAD5, VK_NUMPAD6, VK_NUMPAD8,
                                VK_OEM_MINUS};  // - : Back too (0.11.0)
    for (int vk : kKeys) bits[vk >> 3] |= BYTE(1 << (vk & 7));
    const int menu = ui::hotkey(ui::Hotkey::Menu);
    if (menu > 0 && menu < 256) bits[menu >> 3] |= BYTE(1 << (menu & 7));
}
void addAllKeys(BYTE* bits) {
    for (int vk = 0x08; vk < 0xFF; ++vk) bits[vk >> 3] |= BYTE(1 << (vk & 7));
}

// The keyboard filter is in (some keyboard path of the layer, or of the game, has a stub).
bool keyFilterOn() { return g_keysEnabled && g_kb && (g_keyImports > 0 || g_giKeyTables > 0); }

// Script thread, start of every frame: last frame's requests go into the block (they hold 0.4 s, renewed each frame).
void publishKeys() {
    g_allKeysLast = g_allKeysReq;
    g_allKeysReq = false;
    if (!g_kb) {
        g_keyReqAny = false;
        return;
    }
    if (g_keyReqAny) {
        for (int i = 0; i < 32; ++i) g_kb->bits[i] = g_keyReq[i];
        g_kb->until = GetTickCount64() + 400;
    }
    std::memset(g_keyReq, 0, sizeof(g_keyReq));
    g_keyReqAny = false;
}

// Puts a stub in a gamepad reading vtable's GetGamepadState slot, or takes over the one an earlier copy of Kerosene put
// there.
bool hookReadingTable(void** vtbl) {
    if (!vtbl || !readable(vtbl + kSlotGamepadState, sizeof(void*))) return false;
    void* cur = vtbl[kSlotGamepadState];
    if (StubData* d = stubAt(cur)) {
        useStub(d);
        return true;
    }
    if (!readable(cur, 1)) return false;
    void* code = nullptr;
    StubData* d = makeStub(cur, &code);
    if (!d) return false;
    if (!writeSlot(&vtbl[kSlotGamepadState], code)) return false;  // the stub stays unused: harmless
    useStub(d);
    return true;
}

// The layer's GameInputCreate, as the game imported it (the game image's import of gameinput.dll).
typedef HRESULT(WINAPI* GiCreateFn)(void** out);
typedef HRESULT(WINAPI* GiCurrentFn)(void* self, uint32_t kind, void* device, void** out);
typedef ULONG(WINAPI* GiReleaseFn)(void* self);
typedef bool(WINAPI* GiPadFn)(void* self, uint32_t* out);

GiCreateFn findGameInputCreate(BYTE* base) {
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return nullptr;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return nullptr;
    const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    std::snprintf(g_giWhy, sizeof(g_giWhy), "import directory rva 0x%X size 0x%X", unsigned(dir.VirtualAddress),
                  unsigned(dir.Size));
    if (!dir.VirtualAddress || dir.VirtualAddress >= nt->OptionalHeader.SizeOfImage) return nullptr;
    int descriptors = 0;
    for (auto* d = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); d->Name && descriptors < 512;
         ++d, ++descriptors) {
        if (d->Name >= nt->OptionalHeader.SizeOfImage) break;
        if (_stricmp(reinterpret_cast<const char*>(base + d->Name), "gameinput.dll") != 0) continue;
        auto* names = d->OriginalFirstThunk ? reinterpret_cast<IMAGE_THUNK_DATA64*>(base + d->OriginalFirstThunk) : nullptr;
        auto* iat = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + d->FirstThunk);
        for (size_t i = 0; iat[i].u1.Function; ++i) {
            bool match = !names;  // no names: GameInputCreate is gameinput.dll's only export
            if (names) {
                if (IMAGE_SNAP_BY_ORDINAL64(names[i].u1.Ordinal)) {
                    match = IMAGE_ORDINAL64(names[i].u1.Ordinal) == 1;
                } else {
                    const auto* ibn = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + names[i].u1.AddressOfData);
                    match = std::strcmp(reinterpret_cast<const char*>(ibn->Name), "GameInputCreate") == 0;
                }
            }
            if (match) return reinterpret_cast<GiCreateFn>(iat[i].u1.Function);
        }
        return nullptr;
    }
    std::snprintf(g_giWhy + std::strlen(g_giWhy), sizeof(g_giWhy) - std::strlen(g_giWhy),
                  "; %d descriptors, none named GameInput.dll", descriptors);
    return nullptr;
}

// Layers may point the game's import directory at its last, empty entry once they have bound the imports (larp and
// its forks do). The entries are still there: find GameInput.dll's by its name, the 20-byte record whose Name field
// (offset 12) holds that name's address (VISE-PORT.md step 5; checked against the game file: entry at rva 0x6791DD4).
GiCreateFn findGameInputCreateByName(BYTE* base) {
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const DWORD imageSize = nt->OptionalHeader.SizeOfImage;
    const auto* sec = IMAGE_FIRST_SECTION(nt);
    static const char kName[] = "GameInput.dll";
    for (WORD si = 0; si < nt->FileHeader.NumberOfSections; ++si) {
        const DWORD ch = sec[si].Characteristics;  // initialized, readable, not code (.rdata and the like)
        if ((ch & IMAGE_SCN_MEM_EXECUTE) || !(ch & IMAGE_SCN_MEM_READ) || sec[si].VirtualAddress >= imageSize) continue;
        BYTE* lo = base + sec[si].VirtualAddress;
        const size_t len = std::min<size_t>(sec[si].Misc.VirtualSize, imageSize - sec[si].VirtualAddress);
        if (!readable(lo, len)) continue;
        for (size_t i = 0; i + sizeof(kName) <= len; ++i) {
            if (lo[i] != 'G' || std::memcmp(lo + i, kName, sizeof(kName)) != 0) continue;  // includes the NUL
            const DWORD nameRva = DWORD(lo + i - base);
            for (size_t j = 12; j + 8 <= len; j += 4) {
                DWORD v;
                std::memcpy(&v, lo + j, 4);
                if (v != nameRva) continue;
                IMAGE_IMPORT_DESCRIPTOR d;
                std::memcpy(&d, lo + j - 12, sizeof(d));
                if (!d.FirstThunk || d.FirstThunk >= imageSize || d.OriginalFirstThunk >= imageSize) continue;
                const auto* iat = reinterpret_cast<const IMAGE_THUNK_DATA64*>(base + d.FirstThunk);
                std::snprintf(g_giWhy, sizeof(g_giWhy), "found by name: entry at rva 0x%X, IAT rva 0x%X",
                              unsigned(lo + j - 12 - base), unsigned(d.FirstThunk));
                const uintptr_t fn = uintptr_t(iat[0].u1.Function);
                const uintptr_t b = uintptr_t(base);
                // Bound: an address outside the game image (the layer's code), not an unbound ordinal or name RVA.
                if (fn && (fn < b || fn >= b + imageSize) && !(fn >> 63)) return reinterpret_cast<GiCreateFn>(fn);
                return nullptr;
            }
        }
    }
    std::snprintf(g_giWhy + std::strlen(g_giWhy), sizeof(g_giWhy) - std::strlen(g_giWhy),
                  "; the name GameInput.dll was not found in the image either");
    return nullptr;
}

// The layer's input object, made once through the game's own import. 0: have it; 1: no import; 2: create failed;
// 3: the game isn't found yet; 4: a fault.
int giCreate() {
    auto* base = static_cast<BYTE*>(getGameBase());
    if (!base) return 3;
    GiCreateFn create = findGameInputCreate(base);
    if (!create) create = findGameInputCreateByName(base);
    if (!create) return 1;
    void* input = nullptr;
    if (FAILED(create(&input)) || !input) return 2;
    g_giInput = input;  // kept (never released): asked for readings while the game runs
    return 0;
}
// Asks the input object for a reading of `kind` and puts the stubs in its table. False: the layer has no such reading
// yet (a gamepad reading only once it sees a pad).
bool giHookKind(uint32_t kind) {
    void** ivt = *static_cast<void***>(g_giInput);
    void* reading = nullptr;
    if (FAILED(reinterpret_cast<GiCurrentFn>(ivt[4])(g_giInput, kind, nullptr, &reading)) || !reading) return false;
    void** vtbl = *static_cast<void***>(reading);
    if (kind == kKindKeyboard) {
        if (hookReadingKeys(vtbl)) ++g_giKeyTables;  // the keyboard reading: GetKeyCount, GetKeyState
    } else {
        hookReadingTable(vtbl);  // the gamepad reading: GetGamepadState
    }
    reinterpret_cast<GiReleaseFn>(vtbl[2])(reading);
    return true;
}
int giHook(uint32_t kind) { return giHookKind(kind) ? 1 : 0; }
// What the layer hands the game for its pads right now (the reading's own GetGamepadState, never Kerosene's stub):
// GameInputGamepadState, buttons then six floats (LT, RT, left stick X Y, right stick X Y). False: the layer has no
// gamepad reading (it sees no pad, and builds none from the keyboard).
bool giLayerPad(uint32_t state[7]) {
    std::memset(state, 0, 7 * sizeof(uint32_t));
    void** ivt = *static_cast<void***>(g_giInput);
    void* reading = nullptr;
    if (FAILED(reinterpret_cast<GiCurrentFn>(ivt[4])(g_giInput, kKindGamepad, nullptr, &reading)) || !reading) return false;
    void** rvt = *static_cast<void***>(reading);
    void* fn = rvt[kSlotGamepadState];
    if (StubData* d = stubAt(fn)) fn = d->orig;
    const bool ok = reinterpret_cast<GiPadFn>(fn)(reading, state);
    reinterpret_cast<GiReleaseFn>(rvt[2])(reading);
    if (!ok) std::memset(state, 0, 7 * sizeof(uint32_t));
    return ok;
}
bool giLayerButtons(uint32_t* buttons) {
    uint32_t state[7];
    const bool ok = giLayerPad(state);
    *buttons = state[0];
    return ok;
}

#ifdef _MSC_VER
int giCreateGuarded() { __try { return giCreate(); } __except (EXCEPTION_EXECUTE_HANDLER) { return 4; } }
int giHookGuarded(uint32_t kind) { __try { return giHook(kind); } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; } }
int giLayerButtonsGuarded(uint32_t* b) { __try { return giLayerButtons(b) ? 1 : 0; } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; } }
int giLayerPadGuarded(uint32_t* st) { __try { return giLayerPad(st) ? 1 : 0; } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; } }
#else
int giCreateGuarded() { return giCreate(); }
int giHookGuarded(uint32_t kind) { return giHook(kind); }
int giLayerButtonsGuarded(uint32_t* b) { return giLayerButtons(b) ? 1 : 0; }
int giLayerPadGuarded(uint32_t* st) { return giLayerPad(st) ? 1 : 0; }
#endif

void readSettings() {
    if (g_settingsRead) return;
    g_settingsRead = true;
    util::Ini ini;
    ini.load(util::dataDir() + L"settings.ini");
    g_filterEnabled = ini.geti("pad_game_filter", 1) != 0;
    const int emulation = ini.geti("pad_emulation", 1);
    g_emuEnabled = emulation != 0;
    g_emuForce.store(emulation == 2);
    g_keysEnabled = ini.geti("menu_keys_only", 1) != 0;
    g_driveEnabled = ini.geti("keyboard_driving", 1) != 0;
    if (!g_driveEnabled)
        util::log("keyboard: keyboard_driving=0: W and S aren't added as the throttle and brake when the layer leaves them out");
    if (!g_keysEnabled)
        util::log("keyboard: menu_keys_only=0: the whole keyboard is kept from the game while the menu is open (as before 0.10.2)");
    if (!g_filterEnabled)
        util::log("pads: pad_game_filter=0: the game's GameInput isn't filtered (ViceHook still blocks XInput and SDL)");
    if (!g_emuEnabled)
        util::log("pads: pad_emulation=0: a pad the layer doesn't read isn't shown to it as an Xbox pad");
    if (g_emuForce.load())
        util::log("pads: pad_emulation=2: a pad is shown to the layer as an Xbox pad even when the layer's program says it "
                  "reads that kind of pad itself (for a layer whose own reader is switched off in a way Kerosene can't see)");
}

// Script thread, every frame: the layer's input object (once a pad is there, or at once for the keyboard filter), then
// the filters in its readings, every 3 s until the layer has the reading to hand out (a gamepad reading only once it
// sees a pad).
void giInstall() {
    if (g_giUnreachable || (!g_padSeen && !g_keysEnabled && !g_driveEnabled)) return;
    const ULONGLONG now = GetTickCount64();
    if (now < g_giNext) return;
    g_giNext = now + 3000;
    if (!g_giInput) {
        const int r = giCreateGuarded();
        if (r == 3) return;  // the game isn't there yet
        if (r != 0) {
            g_giUnreachable = true;
            util::log("pads: the game's GameInput couldn't be reached (%s; %s): the d-pad of a pad the layer reads from HID "
                      "may also move the game while the menu is open, and a pad the layer doesn't read isn't emulated",
                      r == 1 ? "no gameinput.dll import" : r == 2 ? "GameInputCreate failed" : "a fault",
                      g_giWhy[0] ? g_giWhy : "no detail");
            return;
        }
    }
    if (g_keysEnabled && !g_giKeysDone) {
        const int r = giHookGuarded(kKindKeyboard);
        if (r != 0) {
            g_giKeysDone = true;
            if (r > 0 && g_giKeyTables > 0)
                util::log("keyboard: the game's own keyboard input (GameInput) leaves out the keys Kerosene keeps from it");
            else if (r < 0)
                util::log("keyboard: a fault while filtering the game's GameInput keyboard: left alone");
        }
    }
    // The gamepad reading: the menu's filter (once a pad is seen) and the keyboard's throttle and brake (at once: a
    // layer builds its stand-in pad from the keyboard with no pad there). One stub does both.
    if (!g_giPadDone && ((g_filterEnabled && g_padSeen) || g_driveEnabled)) {
        const int r = giHookGuarded(kKindGamepad);
        if (r != 0) {
            g_giPadDone = true;
            if (!g_stubs.empty())
                util::log("pads: the game's own pad input (GameInput): %zu reading table(s) hooked%s%s", g_stubs.size(),
                          g_filterEnabled ? "; keeps the d-pad, A and B from the game while the menu is open, for every pad "
                                            "and every way the layer reads it" : "",
                          g_driveEnabled ? "; W and S as the throttle and brake in the driver's seat when the layer leaves "
                                           "them out" : "");
            else if (r < 0)
                util::log("pads: a fault while filtering the game's GameInput: left alone");
        }
    }
}

// ---- the layer: an Xbox pad for a pad it doesn't read itself ----------------------------------------------------
// Some layers read pads only through XInput, which only knows Xbox pads: VIctory and Ocean Drive (PlayStation pads
// need DS4Windows there, tested 2026-12-06), and larp (CNF) or GIMZZY's build without SDL3.dll. A PlayStation or
// Switch pad does nothing in the game there unless DS4Windows or Steam Input shows it as one.
// Kerosene already reads those pads (above), so it can answer the layer's XInput calls with that pad itself, in an
// empty slot, inside the game's process: no driver, nothing to install. Like the GameInput filter, through stubs in
// memory of their own (never freed, no pointer into Kerosene.asi) put in the layer's import table:
//   XInputGetState / XInputGetStateEx (ordinal 100)  the original first; only if it says "not connected", for the
//                                     emulated slot, while the pad is fresh: the pad's state (d-pad, A, B left out while
//                                     the menu is open)
//   XInputGetCapabilities            the same, with an Xbox pad's capabilities
//   XInputSetState                   rumble for the emulated slot is accepted (not passed to the pad yet)
// The pad's state is written by Kerosene's reader thread into one block all of them read (EmuState); it stays fresh
// while the reader runs, so the pad goes away by itself within a second if Kerosene goes (and comes back with the next
// copy after a hot reload: the stubs and the block are found again and shared).
// When: only for a kind of pad the layer doesn't read itself (emulable), decided three ways (0.11.0; up to 0.10.2 only
// the third, which a layer holding its input back can fool: LarpCity hands the game an idle pad while it prewarms its
// pipelines or its F10 menu is open, so a DualSense it reads could look unread and be emulated too; LarpCity then took
// Kerosene's copy over its own reading, and its mouse camera went to the right stick until pad_emulation=0, as reported
// on LarpCity v1.3.1-amd-rc.4 with 0.10.2):
//   1. the layer's program (layerLook): with SDL3.dll in the process the layer reads PlayStation and Switch Pro pads
//      through SDL; a program with larp's PlayStation reader (LarpCity, larp-amd, MiniXS, Vodka, larp-dilih, darner,
//      VIctory-NVIDIA's forks: "PlayStation pad connected") or foxhound's ("a Sony pad on raw HID", and Ocean Drive's
//      if it kept foxhound's) reads DualShock 4 and DualSense pads itself, and one with darner's generic reader
//      ("generic pad disconnected") Switch Pro pads, unless the layer's own switch turns that reader off
//      (LARP_DUALSENSE, DARNER_DUALSENSE, VICTORY_DUALSENSE, VICTORY_HID_PADS, DARNER_GENERIC_PADS,
//      VICTORY_GENERIC_PADS = 0; darner's from darner-settings.txt too). Those kinds are never emulated;
//   2. with the menu open (probeNative): ViceHook keeps the d-pad, A and B of XInput and SDL pads from the layer and
//      the emulated pad leaves them out, so a press of them on a HID pad that still reaches the game came from the
//      layer's own HID reading. Twice, and that kind is the layer's for the run: an emulated pad of that kind stops;
//   3. with the menu closed, the game in front and a pad button held, Kerosene asks the layer's GameInput what the game
//      gets: shown, the layer has that kind of pad; none of it over 45 frames, 3 separate presses and 2 seconds, and the
//      pad is emulated.
// Never while an XInput pad (a real Xbox pad, DS4Windows, Steam Input) is connected: it stops at once if one turns up;
// and never beside a pad the layer reads itself (the emulated pad is away while one is connected: larp's forks and
// foxhound would drop their own reading for it). settings.ini: pad_emulation=0 turns it off, pad_emulation=2 skips 1
// and 2 (a reader switched off where Kerosene can't see it, as darner's F1 folder moved elsewhere).
const unsigned char kXiState[] = {
    0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x89, 0xCE, 0x48, 0x89, 0xD7, 0x49, 0xBA, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x41, 0xFF, 0x12, 0x89, 0xC3, 0x81, 0xFB, 0x8F, 0x04, 0x00, 0x00, 0x75, 0x50, 0x48, 0x85, 0xFF, 0x74, 0x4B,
    0x49, 0xBA, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x4D, 0x8B, 0x5A, 0x08, 0x41, 0x3B, 0x33, 0x75, 0x38, 0x41,
    0xFF, 0x52, 0x10, 0x49, 0xBA, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x4D, 0x8B, 0x5A, 0x08, 0x49, 0x3B, 0x43,
    0x08, 0x73, 0x20, 0x49, 0x8B, 0x4B, 0x10, 0x49, 0x8B, 0x53, 0x18, 0x48, 0x89, 0x0F, 0x48, 0x89, 0x57, 0x08, 0x49, 0x3B,
    0x43, 0x20, 0x73, 0x09, 0x66, 0x41, 0x8B, 0x4B, 0x28, 0x66, 0x21, 0x4F, 0x04, 0x31, 0xDB, 0x89, 0xD8, 0x48, 0x83, 0xC4,
    0x20, 0x5B, 0x5F, 0x5E, 0xC3};
const unsigned char kXiCaps[] = {
    0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x89, 0xCE, 0x4C, 0x89, 0xC7, 0x49, 0xBA, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x41, 0xFF, 0x12, 0x89, 0xC3, 0x81, 0xFB, 0x8F, 0x04, 0x00, 0x00, 0x75, 0x48, 0x48, 0x85, 0xFF, 0x74, 0x43,
    0x49, 0xBA, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x4D, 0x8B, 0x5A, 0x08, 0x41, 0x3B, 0x33, 0x75, 0x30, 0x41,
    0xFF, 0x52, 0x10, 0x49, 0xBA, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x4D, 0x8B, 0x5A, 0x08, 0x49, 0x3B, 0x43,
    0x08, 0x73, 0x18, 0x49, 0x8B, 0x4B, 0x30, 0x48, 0x89, 0x0F, 0x49, 0x8B, 0x4B, 0x38, 0x48, 0x89, 0x4F, 0x08, 0x41, 0x8B,
    0x4B, 0x40, 0x89, 0x4F, 0x10, 0x31, 0xDB, 0x89, 0xD8, 0x48, 0x83, 0xC4, 0x20, 0x5B, 0x5F, 0x5E, 0xC3};
const unsigned char kXiHere[] = {
    0x56, 0x53, 0x48, 0x83, 0xEC, 0x28, 0x89, 0xCE, 0x49, 0xBA, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x41, 0xFF,
    0x12, 0x89, 0xC3, 0x81, 0xFB, 0x8F, 0x04, 0x00, 0x00, 0x75, 0x2D, 0x49, 0xBA, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x4D, 0x8B, 0x5A, 0x08, 0x41, 0x3B, 0x33, 0x75, 0x1A, 0x41, 0xFF, 0x52, 0x10, 0x49, 0xBA, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x4D, 0x8B, 0x5A, 0x08, 0x49, 0x3B, 0x43, 0x08, 0x73, 0x02, 0x31, 0xDB, 0x89, 0xD8, 0x48, 0x83,
    0xC4, 0x28, 0x5B, 0x5E, 0xC3};
const size_t kXiImm[3] = {14, 42, 65};      // kXiState and kXiCaps
const size_t kXiHereImm[3] = {10, 33, 56};  // kXiHere
constexpr uint32_t kNoSlot = 0xFFFFFFFFu;
constexpr uint32_t kEmuMagic = 0x55454B52;  // "RKEU"
constexpr uint32_t kXiMagic = 0x58494B52;   // "RKIX"
constexpr WORD kXiNav = 0x0001 | 0x0002 | 0x0004 | 0x0008 | 0x1000 | 0x2000;  // d-pad, A, B
struct EmuState {
    volatile uint32_t slot;       // +0  the XInput slot the pad answers in, kNoSlot: none
    uint32_t magic;               // +4
    volatile ULONGLONG fresh;     // +8  the pad is there while GetTickCount64() is below this
    volatile ULONGLONG state[2];  // +16 its XINPUT_STATE: packet number, then the XINPUT_GAMEPAD
    volatile ULONGLONG block;     // +32 the menu is open: d-pad, A and B left out while below this
    uint16_t keep;                // +40
    uint16_t unused0;
    uint32_t unused1;
    BYTE caps[20];                // +48 its XINPUT_CAPABILITIES
};
static_assert(offsetof(EmuState, fresh) == 8 && offsetof(EmuState, state) == 16 && offsetof(EmuState, block) == 32 &&
                  offsetof(EmuState, keep) == 40 && offsetof(EmuState, caps) == 48, "the stubs read these offsets");
struct XiData {
    void* orig;       // +0  what the import pointed at
    EmuState* emu;    // +8
    void* now;        // +16 GetTickCount64
    uint32_t magic;   // +24
    uint32_t kind;    // +28 0 state, 1 capabilities, 2 set state
};
static_assert(offsetof(XiData, emu) == 8 && offsetof(XiData, now) == 16, "the stubs read these offsets");

enum EmuMode { kEmuUndecided, kEmuOn, kEmuOff };  // a kind the layer reads itself: g_layerOwn, g_layerSeen
EmuState* g_emu = nullptr;          // made once (or found in an earlier copy's stub); never freed
EmuMode g_emuMode = kEmuUndecided;  // script thread
int g_emuHits = 0, g_emuMisses = 0;
int g_emuPresses = 0;               // separate presses among the misses
ULONGLONG g_emuMissFrom = 0;        // the first miss
WORD g_emuPrevButtons = 0;
int g_xiPatched = 0;                // import slots with a stub (this copy's or found)
ULONGLONG g_xiNextScan = 0;
int g_xiScans = 0;
std::atomic<bool> g_xinputPad{false};   // the reader thread saw a pad through XInput (real, DS4Windows, Steam)
std::atomic<void*> g_xinputRaw{nullptr};  // XInputGetState as the xinput DLL exports it (not a stub of ours)
WORD g_hidButtons = 0;                  // script thread: this frame's buttons of the HID pads that may be emulated
Kind g_hidKind = kOther;                // and the pad's kind

XiData* xiStubAt(void* code) {
    void* d = stubDataOf(code, kXiState, sizeof(kXiState), kXiImm, 3);
    if (!d) d = stubDataOf(code, kXiCaps, sizeof(kXiCaps), kXiImm, 3);
    if (!d) d = stubDataOf(code, kXiHere, sizeof(kXiHere), kXiHereImm, 3);
    auto* x = static_cast<XiData*>(d);
    return x && readable(x, sizeof(XiData)) && x->magic == kXiMagic && readable(x->emu, sizeof(EmuState)) &&
                   x->emu->magic == kEmuMagic
               ? x
               : nullptr;
}

EmuState* emuState() {
    if (g_emu) return g_emu;
    auto* e = static_cast<EmuState*>(VirtualAlloc(nullptr, sizeof(EmuState), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!e) return nullptr;
    e->slot = kNoSlot;
    e->magic = kEmuMagic;
    e->keep = WORD(~kXiNav);
    // XINPUT_CAPABILITIES: a wired Xbox gamepad (type 1, subtype 1), every button and axis, no rumble motors reported.
    const BYTE caps[20] = {1, 1, 0, 0, 0xFF, 0xF3, 0xFF, 0xFF, 0xC0, 0xFF, 0xC0, 0xFF, 0xC0, 0xFF, 0xC0, 0xFF, 0, 0, 0, 0};
    std::memcpy(e->caps, caps, sizeof(caps));
    g_emu = e;
    return e;
}

// One import slot of a module: our stub there (or a stub found there, adopted). kind: 0 state, 1 caps, 2 set state.
bool patchImport(void** slot, int kind) {
    void* cur = *slot;
    if (XiData* x = xiStubAt(cur)) {
        if (!g_emu) g_emu = x->emu;  // an earlier copy's: share its pad block
        return true;
    }
    if (!readable(cur, 1) || !emuState()) return false;
    auto* d = static_cast<XiData*>(VirtualAlloc(nullptr, sizeof(XiData), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!d) return false;
    d->orig = cur;
    d->emu = g_emu;
    d->now = tickCount64();
    d->magic = kXiMagic;
    d->kind = uint32_t(kind);
    void* code = kind == 2 ? makeCode(kXiHere, sizeof(kXiHere), kXiHereImm, 3, d)
                           : makeCode(kind == 1 ? kXiCaps : kXiState, kind == 1 ? sizeof(kXiCaps) : sizeof(kXiState), kXiImm,
                                      3, d);
    if (!code || !d->now) return false;  // the data (and any code) stay unused: harmless
    return writeSlot(slot, code);
}

bool startsWithI(const char* s, const char* prefix) {
    for (; *prefix; ++s, ++prefix)
        if (tolower(static_cast<unsigned char>(*s)) != tolower(static_cast<unsigned char>(*prefix))) return false;
    return true;
}

// The XInput and keyboard imports of one module get their stubs: how many of each there are now.
void patchModuleImports(HMODULE mod, int* xi, int* keys) {
    auto* base = reinterpret_cast<BYTE*>(mod);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return;
    const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    const DWORD size = nt->OptionalHeader.SizeOfImage;
    if (!dir.VirtualAddress || dir.VirtualAddress >= size) return;
    int descriptors = 0;
    for (auto* d = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); d->Name && d->Name < size && descriptors < 512;
         ++d, ++descriptors) {
        const bool xinputDll = startsWithI(reinterpret_cast<const char*>(base + d->Name), "xinput");
        if (!d->FirstThunk || d->FirstThunk >= size) continue;
        auto* names = d->OriginalFirstThunk && d->OriginalFirstThunk < size
                          ? reinterpret_cast<IMAGE_THUNK_DATA64*>(base + d->OriginalFirstThunk)
                          : nullptr;
        if (!names) continue;  // bound without names: nothing to go by
        auto* iat = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + d->FirstThunk);
        for (size_t i = 0; iat[i].u1.Function && i < 4096; ++i) {
            void** slot = reinterpret_cast<void**>(&iat[i].u1.Function);
            if (IMAGE_SNAP_BY_ORDINAL64(names[i].u1.Ordinal)) {
                if (!xinputDll || !g_emuEnabled) continue;
                const auto ord = IMAGE_ORDINAL64(names[i].u1.Ordinal);
                const int kind = ord == 2 || ord == 100 ? 0 : ord == 4 ? 1 : ord == 3 ? 2 : -1;  // GetState(Ex), GetCapabilities, SetState
                if (kind >= 0 && patchImport(slot, kind)) ++*xi;
                continue;
            }
            if (names[i].u1.AddressOfData >= size) continue;
            const char* fn = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + names[i].u1.AddressOfData)->Name;
            if (xinputDll) {
                if (!g_emuEnabled) continue;
                int kind = -1;
                if (!std::strcmp(fn, "XInputGetState") || !std::strcmp(fn, "XInputGetStateEx")) kind = 0;
                else if (!std::strcmp(fn, "XInputGetCapabilities")) kind = 1;
                else if (!std::strcmp(fn, "XInputSetState")) kind = 2;
                if (kind >= 0 && patchImport(slot, kind)) ++*xi;
            } else if (g_keysEnabled) {  // user32.dll (or an api-set name for it): matched by the function's name
                int kind = -1;
                if (!std::strcmp(fn, "GetAsyncKeyState") || !std::strcmp(fn, "GetKeyState")) kind = kKeyPoll;
                else if (!std::strcmp(fn, "GetKeyboardState")) kind = kKeyBoard;
                else if (!std::strcmp(fn, "GetRawInputData")) kind = kKeyRaw;
                if (kind >= 0 && putKeyStub(slot, KeyKind(kind))) {
                    ++*keys;
                    if (!g_layerAsyncSlot && mod == GetModuleHandleW(nullptr) && !std::strcmp(fn, "GetAsyncKeyState"))
                        g_layerAsyncSlot = slot;
                }
            }
        }
    }
}

// The layer's own modules: its .exe and the DLLs in its folder, and the game image; not Windows', ViceHook's, SDL's, an
// xinput DLL itself (larp's loader) or Kerosene's. Overlays (Steam, Discord, the GPU's) and other tools stay untouched.
bool patchable(const wchar_t* path, HMODULE mod) {
    if (mod == GetModuleHandleW(nullptr) || mod == static_cast<HMODULE>(getGameBase())) return true;
    static wchar_t exeDir[MAX_PATH] = L"";
    if (!exeDir[0]) {
        GetModuleFileNameW(nullptr, exeDir, MAX_PATH);
        if (wchar_t* slash = wcsrchr(exeDir, L'\\')) slash[1] = 0;
    }
    const size_t el = wcslen(exeDir);
    if (!el || _wcsnicmp(path, exeDir, el) != 0) return false;
    const wchar_t* name = wcsrchr(path, L'\\');
    name = name ? name + 1 : path;
    if (_wcsnicmp(name, L"xinput", 6) == 0 || _wcsicmp(name, L"ViceHook.dll") == 0 || _wcsicmp(name, L"SDL3.dll") == 0)
        return false;
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&patchable), &self);
    return mod != self;
}

bool patchLayer(int* xi, int* keys) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    if (snap == INVALID_HANDLE_VALUE) return false;
    MODULEENTRY32W me{};
    me.dwSize = sizeof(me);
    for (BOOL ok = Module32FirstW(snap, &me); ok; ok = Module32NextW(snap, &me))
        if (patchable(me.szExePath, me.hModule)) patchModuleImports(me.hModule, xi, keys);
    CloseHandle(snap);
    return true;
}
#ifdef _MSC_VER
int patchLayerGuarded(int* xi, int* keys) { __try { return patchLayer(xi, keys) ? 1 : 0; } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; } }
#else
int patchLayerGuarded(int* xi, int* keys) { return patchLayer(xi, keys) ? 1 : 0; }
#endif

// The XInput DLL's own XInputGetState (ViceHook's hook on it included), for the reader's "is an XInput pad there".
void findXInputRaw() {
    if (g_xinputRaw.load()) return;
    for (const wchar_t* dll : {L"xinput1_4.dll", L"xinput1_3.dll", L"xinput9_1_0.dll"})
        if (HMODULE m = GetModuleHandleW(dll))
            if (void* f = reinterpret_cast<void*>(GetProcAddress(m, "XInputGetState"))) {
                g_xinputRaw.store(f);
                return;
            }
}

// GameInput's buttons for the XInput ones (to compare what the layer hands the game with the pad).
uint32_t toGameInput(WORD x) {
    static const struct { WORD xi; uint32_t gi; } kMap[] = {
        {0x1000, 0x4}, {0x2000, 0x8}, {0x4000, 0x10}, {0x8000, 0x20}, {0x0001, 0x40}, {0x0002, 0x80},
        {0x0004, 0x100}, {0x0008, 0x200}, {0x0100, 0x400}, {0x0200, 0x800}, {0x0010, 0x1}, {0x0020, 0x2},
        {0x0040, 0x1000}, {0x0080, 0x2000}};
    uint32_t g = 0;
    for (const auto& m : kMap)
        if (x & m.xi) g |= m.gi;
    return g;
}

// Reader thread: is an XInput pad there (a real Xbox pad, DS4Windows, Steam Input)? Every 2 s, through the XInput
// DLL's own function (an empty slot takes about a millisecond to answer: here, never on the game's frame).
ULONGLONG g_xinputNext = 0;
void xinputLook(ULONGLONG now) {
    if (now < g_xinputNext) return;
    g_xinputNext = now + 2000;
    auto get = reinterpret_cast<DWORD(WINAPI*)(DWORD, void*)>(g_xinputRaw.load());
    if (!get) return;
    bool any = false;
    BYTE state[16];
    for (DWORD i = 0; i < 4 && !any; ++i) any = get(i, state) == ERROR_SUCCESS;
    g_xinputPad.store(any);
}

// Reader thread: the pad the layer is shown (every HID pad merged), with a new packet number when it changed, fresh for
// a second (renewed every pass, so it stays while the pad is open and the reader runs).
WORD g_emuLastButtons = 0xFFFF;
int16_t g_emuLast[4] = {};
BYTE g_emuLastT[2] = {};
uint32_t g_emuPacket = 0;
bool g_emuWasOn = false;
void emuWrite(ULONGLONG now) {
    EmuState* e = g_emu;
    if (!e) return;
    if (!g_emuOn.load()) {
        if (g_emuWasOn) e->fresh = 0;
        g_emuWasOn = false;
        return;
    }
    State m;
    bool any = false, layers = false;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        for (const Latest& l : g_latest) {
            if (!emulable(l.kind)) {  // the layer reads this one itself: never in the emulated pad
                layers = true;
                continue;
            }
            any = true;
            m.buttons |= l.state.buttons;
            m.lt = std::max(m.lt, l.state.lt), m.rt = std::max(m.rt, l.state.rt);
            if (std::abs(int(l.state.lx)) + std::abs(int(l.state.ly)) > std::abs(int(m.lx)) + std::abs(int(m.ly))) m.lx = l.state.lx, m.ly = l.state.ly;
            if (std::abs(int(l.state.rx)) + std::abs(int(l.state.ry)) > std::abs(int(m.rx)) + std::abs(int(m.ry))) m.rx = l.state.rx, m.ry = l.state.ry;
        }
    }
    if (!any) {  // the pad went away: so does the emulated one
        e->fresh = 0;
        return;
    }
    // A pad the layer reads itself is connected too: no Xbox pad beside it, or larp's forks and foxhound would drop their
    // own reading of it for ours (they read PlayStation pads only while no XInput pad is there).
    static bool saidBeside = false;
    if (layers) {
        if (!saidBeside) {
            saidBeside = true;
            logLater("pads: the emulated Xbox pad is away while a pad the layer reads itself is connected (the layer would "
                     "drop its own reading of that pad for it)");
        }
        e->fresh = 0;
        return;
    }
    if (m.buttons != g_emuLastButtons || m.lx != g_emuLast[0] || m.ly != g_emuLast[1] || m.rx != g_emuLast[2] ||
        m.ry != g_emuLast[3] || m.lt != g_emuLastT[0] || m.rt != g_emuLastT[1]) {
        ++g_emuPacket;
        g_emuLastButtons = m.buttons;
        g_emuLast[0] = m.lx, g_emuLast[1] = m.ly, g_emuLast[2] = m.rx, g_emuLast[3] = m.ry;
        g_emuLastT[0] = m.lt, g_emuLastT[1] = m.rt;
        // XINPUT_STATE: dwPacketNumber, wButtons, bLeftTrigger, bRightTrigger, sThumbLX, sThumbLY, sThumbRX, sThumbRY.
        BYTE st[16];
        std::memcpy(st, &g_emuPacket, 4);
        std::memcpy(st + 4, &m.buttons, 2);
        st[6] = m.lt, st[7] = m.rt;
        std::memcpy(st + 8, &m.lx, 2), std::memcpy(st + 10, &m.ly, 2), std::memcpy(st + 12, &m.rx, 2), std::memcpy(st + 14, &m.ry, 2);
        ULONGLONG q[2];
        std::memcpy(q, st, 16);
        e->state[1] = q[1];  // the gamepad's second half first: a reader between the two stores sees the old packet
        e->state[0] = q[0];
    }
    e->fresh = now + 1000;
    g_emuWasOn = true;
}

void emuStart(const char* why) {
    EmuState* e = emuState();
    if (!e) return;
    e->slot = 0;  // slot 0 is empty: nothing is emulated while any XInput pad is there
    g_emuOn.store(true);
    g_emuMode = kEmuOn;
    util::log("pads: %s: shown to the layer as an Xbox pad (XInput slot 1), inside the game, nothing installed", why);
}
void emuResetCounts() {
    g_emuHits = g_emuMisses = g_emuPresses = 0;
    g_emuMissFrom = 0;
}
void emuStop(const char* why) {
    g_emuOn.store(false);
    if (g_emu) g_emu->slot = kNoSlot;
    g_emuMode = kEmuUndecided;
    emuResetCounts();
    util::log("pads: the emulated Xbox pad is off: %s", why);
}

// Script thread, every frame.
// Script thread, every frame: the layer's imports get their stubs (XInput for the emulation, the keyboard for the menu),
// looked at again every 10 s for the first 2 minutes (a layer may load its input DLL late).
bool g_scanFault = false;
void scanTick() {
    if (g_scanFault || g_xiScans >= 12 || (!g_emuEnabled && !g_keysEnabled)) return;
    const ULONGLONG now = GetTickCount64();
    if (now < g_xiNextScan) return;
    g_xiNextScan = now + 10000;
    ++g_xiScans;
    findXInputRaw();
    int xi = 0, keys = 0;
    if (patchLayerGuarded(&xi, &keys) < 0) {
        g_scanFault = true;
        g_emuMode = kEmuOff;
        util::log("pads: a fault while looking at the layer's imports: no Xbox pad emulation, and the menu keeps the whole "
                  "keyboard from the game");
        return;
    }
    wchar_t exe[MAX_PATH] = L"";
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    const wchar_t* exeName = wcsrchr(exe, L'\\');
    if (keys > g_keyImports) {
        g_keyImports = keys;
        util::log("keyboard: with the menu open only its keys (arrows, numpad, Enter, Backspace, %s) are kept from the game, "
                  "WASD and the rest still reach it: %d keyboard import(s) of %s", ui::keyName(ui::hotkey(ui::Hotkey::Menu)).c_str(),
                  keys, util::toUtf8(exeName ? exeName + 1 : exe).c_str());
    }
    if (xi > g_xiPatched) {
        g_xiPatched = xi;
        util::log("pads: the layer's XInput (%d import(s)) passes through, ready to show a pad it doesn't read as an Xbox pad", xi);
    }
    if (g_xiScans == 12 && g_keysEnabled && !g_keyImports && !g_giKeyTables)
        util::log("keyboard: none of the layer's keyboard imports found: the menu keeps the whole keyboard from the game");
    if (g_emuEnabled && g_xiScans == 6 && g_xiPatched == 0 && g_emuMode == kEmuUndecided) {
        g_emuMode = kEmuOff;  // a minute: the layer doesn't read pads through XInput
        util::log("pads: the layer reads no pad through XInput: nothing to emulate (it reads them its own way)");
    }
    // An earlier copy (before a hot reload) was emulating: carry on.
    if (g_emu && g_emu->slot != kNoSlot && g_emuMode == kEmuUndecided && g_emuEnabled) {
        g_emuOn.store(true);
        g_emuMode = kEmuOn;
        util::log("pads: carrying on the emulated Xbox pad of the copy before");
    }
}

// ---- what the layer reads itself: its program -------------------------------------------------------------------
// Is `text` in the layer's program, as Windows mapped it (its data sections)? The Rust layers keep their log lines as
// plain text there, so a reader's own log line says the reader is in. Read only, never written.
bool programHas(const char* text) {
    const auto* base = reinterpret_cast<const BYTE*>(GetModuleHandleW(nullptr));
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (!base || dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
    const size_t n = std::strlen(text);
    const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec) {
        const DWORD c = sec->Characteristics;
        if (!(c & IMAGE_SCN_MEM_READ) || (c & (IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_DISCARDABLE))) continue;
        const BYTE* p = base + sec->VirtualAddress;
        const size_t size = sec->Misc.VirtualSize;
        if (size < n || !readable(p, size)) continue;
        const BYTE* last = p + size - n;
        for (const BYTE* q = p; q <= last;) {
            q = static_cast<const BYTE*>(std::memchr(q, text[0], size_t(last - q) + 1));
            if (!q) break;
            if (!std::memcmp(q, text, n)) return true;
            ++q;
        }
    }
    return false;
}
#ifdef _MSC_VER
int programHasGuarded(const char* text) { __try { return programHas(text) ? 1 : 0; } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; } }
#else
int programHasGuarded(const char* text) { return programHas(text) ? 1 : 0; }
#endif

// darner's settings file (darner-settings.txt in its home: DARNER_HOME, else %LOCALAPPDATA%\darner), where its
// switches live: darner clears its own environment at start and takes them from there. Read once.
std::string g_darnerSettings;
bool g_darnerSettingsRead = false;
const std::string& darnerSettings() {
    if (g_darnerSettingsRead) return g_darnerSettings;
    g_darnerSettingsRead = true;
    wchar_t dir[MAX_PATH] = L"";
    DWORD n = GetEnvironmentVariableW(L"DARNER_HOME", dir, MAX_PATH);
    std::wstring path;
    if (n && n < MAX_PATH) {
        path = dir;
    } else if ((n = GetEnvironmentVariableW(L"LOCALAPPDATA", dir, MAX_PATH)) && n < MAX_PATH) {
        path = std::wstring(dir) + L"\\darner";
    }
    if (path.empty()) return g_darnerSettings;
    HANDLE f = CreateFileW((path + L"\\darner-settings.txt").c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return g_darnerSettings;
    char buf[4096];
    DWORD got = 0;
    while (g_darnerSettings.size() < 65536 && ReadFile(f, buf, sizeof(buf), &got, nullptr) && got) g_darnerSettings.append(buf, got);
    CloseHandle(f);
    return g_darnerSettings;
}

std::string trimLower(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    size_t at = 0;
    while (at < s.size() && std::isspace(static_cast<unsigned char>(s[at]))) ++at;
    s = s.substr(at);
    for (char& ch : s) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

// A layer's switch for one of its readers set to off ("0", "off", "false", "no"): in the process's environment, or for
// darner's switches (DARNER_*) in darner's settings file when the environment doesn't have it.
bool switchOff(const char* name) {
    char v[16] = "";
    const DWORD n = GetEnvironmentVariableA(name, v, sizeof(v));
    std::string value;
    if (n && n < sizeof(v)) {
        value = v;
    } else if (!n && !std::strncmp(name, "DARNER_", 7)) {
        const std::string& text = darnerSettings();
        const size_t len = std::strlen(name);
        for (size_t at = 0; at < text.size();) {  // the last "NAME=value" line counts
            size_t end = text.find('\n', at);
            if (end == std::string::npos) end = text.size();
            std::string line = text.substr(at, end - at);
            at = end + 1;
            const size_t eq = line.find('=');
            if (eq != std::string::npos && trimLower(line.substr(0, eq)) == trimLower(std::string(name, len)))
                value = line.substr(eq + 1);
        }
    }
    const std::string s = trimLower(value);
    return s == "0" || s == "off" || s == "false" || s == "no";
}

// The pad readers of the layers' own, by their log line in the program (read in each layer's source, 2026-12-11), the
// pad kinds each reads, and the switches that turn each off.
struct OwnReader {
    const char* text;
    unsigned kinds;
    const char* off[3];
    const char* who;
};
const OwnReader kOwnReaders[] = {
    // larp's PlayStation reader: LarpCity (v1.3.1-amd-rc.4, checked in its larp.exe), larp-amd, MiniXS, Vodka 0.5,
    // larp-dilih; darner (checked in its darner.exe); VIctory-NVIDIA's forks (kilo-nvidia).
    {"PlayStation pad connected", kSonyBits, {"LARP_DUALSENSE", "DARNER_DUALSENSE", "VICTORY_DUALSENSE"},
     "a PlayStation reader of its own (larp's, as in LarpCity, larp-amd, MiniXS, Vodka, larp-dilih and darner)"},
    // foxhound's (crates/victory-hle/src/modules/gameinput/hid.rs), and Ocean Drive's if it kept it from foxhound.
    {"a Sony pad on raw HID", kSonyBits, {"VICTORY_HID_PADS", nullptr, nullptr},
     "a PlayStation reader of its own (foxhound's)"},
    // darner's and kilo-nvidia's generic HID reader: other pads, Switch Pro included (by its Nintendo layout).
    {"generic pad disconnected", 1u << kSwitchPro, {"DARNER_GENERIC_PADS", "VICTORY_GENERIC_PADS", nullptr},
     "a generic pad reader of its own (darner's), which reads Switch Pro pads"},
};
constexpr int kOwnReaderCount = int(sizeof(kOwnReaders) / sizeof(kOwnReaders[0]));

// Script thread, every 2 s: what the layer reads itself (g_layerOwn). SDL3.dll can load late; the program is read once.
ULONGLONG g_lookNext = 0;
int g_readersFound = -1;  // -1 not looked yet; else bit i: kOwnReaders[i] is in the program
void layerLook(ULONGLONG now) {
    if (now < g_lookNext) return;
    g_lookNext = now + 2000;
    if (g_readersFound < 0) {
        g_readersFound = 0;
        for (int i = 0; i < kOwnReaderCount; ++i) {
            const int r = programHasGuarded(kOwnReaders[i].text);
            if (r < 0) {
                util::log("pads: a fault reading the layer's program: Kerosene decides from what the game gets alone");
                break;
            }
            if (r > 0) g_readersFound |= 1 << i;
        }
    }
    unsigned own = 0;
    std::string why;
    if (GetModuleHandleW(L"SDL3.dll")) {
        own = kPadBits;
        why = "the layer loaded SDL3.dll, which reads DualShock 4, DualSense and Switch Pro pads";
    } else {
        for (int i = 0; i < kOwnReaderCount; ++i) {
            if (!(g_readersFound & (1 << i))) continue;
            const OwnReader& r = kOwnReaders[i];
            const char* offBy = nullptr;
            for (const char* name : r.off)
                if (name && switchOff(name)) offBy = name;
            if (!why.empty()) why += "; ";
            if (offBy) {
                why += util::fmt("its program has %s, but %s turns it off", r.who, offBy);
            } else {
                own |= r.kinds;
                why += util::fmt("its program has %s", r.who);
            }
        }
        if (why.empty()) why = "the layer reads pads through XInput (no SDL3.dll, no pad reader of its own found)";
        else why = "the layer: " + why;
    }
    static bool said = false;
    if (said && own == g_layerOwn.load()) return;
    said = true;
    g_layerOwn.store(own);
    std::string kinds;
    for (Kind k : {kDs4, kDualSense, kSwitchPro})
        if (own & kindBit(k)) kinds += std::string(kinds.empty() ? "" : ", ") + kindName(k);
    if (!kinds.empty())
        util::log("pads: %s. It reads these itself, so Kerosene never shows them to it as an Xbox pad: %s%s", why.c_str(),
                  kinds.c_str(), g_emuForce.load() ? " (pad_emulation=2 shows them anyway)" : "");
    if (own != kPadBits)
        util::log("pads: %s pads the layer doesn't read are shown to it as an Xbox pad", kinds.empty() ? "PlayStation and Switch Pro" : "the other");
}

// ---- what the layer reads itself: seen in play ------------------------------------------------------------------
// The game window is in front (some layers hand the game no input otherwise; the keyboard in the driver's seat too).
bool g_assumeInFront = false;  // tests\pads: the test runs in a console
bool gameInFront() {
    if (g_assumeInFront) return true;
    HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    if (fg) GetWindowThreadProcessId(fg, &pid);
    return fg && pid == GetCurrentProcessId();
}

// With the menu open, ViceHook keeps the d-pad, A and B of XInput and SDL pads from the layer, and the emulated pad
// leaves them out too: a press of them on a HID pad that still reaches the game came from the layer's own HID reading.
// Each press that starts with the menu open is watched for 0.3 s. True once the layer has shown two.
WORD g_probePrev = 0, g_probeBits = 0;
ULONGLONG g_probeUntil = 0;
bool g_probeSeen = false;
int g_probeProofs = 0;
Kind g_probeKind = kOther;
bool probeNative(ULONGLONG now) {
    const WORD nav = g_hidButtons & kXiNav;
    const WORD rising = WORD(nav & ~g_probePrev);
    g_probePrev = nav;
    if (now - g_lastKeep > 100) {  // the menu is closed
        g_probeUntil = 0;
        return false;
    }
    if (rising && now >= g_probeUntil) {
        g_probeUntil = now + 300;
        g_probeBits = rising;
        g_probeSeen = false;
        if (g_probeKind != g_hidKind) g_probeProofs = 0;
        g_probeKind = g_hidKind;
    }
    if (now >= g_probeUntil || g_probeSeen || !(nav & g_probeBits) || !g_giInput) return false;
    uint32_t layer = 0;
    if (giLayerButtonsGuarded(&layer) == 1 && (layer & toGameInput(g_probeBits))) {
        g_probeSeen = true;
        ++g_probeProofs;
    }
    return g_probeProofs >= 2;
}
// The layer was seen reading this kind of pad itself: it's the layer's for the rest of the run.
void layerReadsKind(Kind k, const char* how) {
    g_layerSeen.store(g_layerSeen.load() | kindBit(k));
    g_probeProofs = 0;
    util::log("pads: the layer reads your %s itself (%s): it isn't shown to it as an Xbox pad", kindName(k), how);
}

void emuTick() {
    if (!g_emuEnabled || g_emuMode == kEmuOff) return;
    const ULONGLONG now = GetTickCount64();
    layerLook(now);
    const WORD rising = WORD(g_hidButtons & ~g_emuPrevButtons);
    g_emuPrevButtons = g_hidButtons;
    const bool proof = !g_emuForce.load() && probeNative(now);  // every frame, so it sees each press start
    if (g_emuMode == kEmuOn) {
        if (g_xinputPad.load()) {
            emuStop("an XInput pad (Xbox, DS4Windows or Steam Input) is connected");
        } else if (proof) {
            const Kind k = g_probeKind;
            layerReadsKind(k, "it handed the game a press the emulated pad held back, with the menu open");
            emuStop(util::fmt("the layer reads your %s itself", kindName(k)).c_str());
        }
        return;
    }
    // Undecided: only with a button held on a pad that may be emulated (readHid), and no XInput pad.
    if (!g_xiPatched || !g_hidButtons || !emulable(g_hidKind) || g_xinputPad.load()) return;
    if (proof) {
        layerReadsKind(g_probeKind, "seen with the menu open");
        emuResetCounts();
        return;
    }
    // The rest with the menu closed (it keeps buttons from the game then) and the game in front.
    if (now - g_lastKeep < 600 || !gameInFront()) return;
    if (!g_giInput) {
        if (g_giUnreachable) {
            g_emuMode = kEmuOff;
            util::log("pads: without the game's GameInput Kerosene can't tell whether the layer reads your %s: no Xbox pad "
                      "emulation (DS4Windows or Steam Input for the game)", kindName(g_hidKind));
        }
        return;  // not yet made (giInstall, every 3 s)
    }
    uint32_t layer = 0;
    const int r = giLayerButtonsGuarded(&layer);
    if (r < 0) {
        g_emuMode = kEmuOff;
        util::log("pads: a fault asking the layer for its pad: no Xbox pad emulation");
        return;
    }
    if (r == 1 && (layer & toGameInput(g_hidButtons))) {
        ++g_emuHits;
    } else {
        ++g_emuMisses;
        if (!g_emuMissFrom) g_emuMissFrom = now;
        if (rising) ++g_emuPresses;
    }
    if (g_emuHits >= 3) {
        layerReadsKind(g_hidKind, "the game gets its presses");
        emuResetCounts();
    } else if (g_emuHits == 0 && g_emuMisses >= 45 && g_emuPresses >= 3 && now - g_emuMissFrom >= 2000) {
        emuStart(util::fmt("the layer doesn't read your %s (none of %d presses reached the game)", kindName(g_hidKind),
                           g_emuPresses).c_str());
    }
}

// ---- the keyboard in the driver's seat: W and S as the throttle and brake ------------------------------------------
// larp and its forks build a stand-in pad from the keyboard (mnk.rs): W and S are the left stick on foot, and the
// right and left triggers once the layer finds you in the driver's seat, unless its force on-foot mode is on (larp's
// F5 since 2026-12-06: the menu on F5 flipped it, so W and S did nothing in a car while A and D steered and a mouse
// click drove, #43 / #39 / MiniXS in 0.10.2; fixed at the root by moving the menu off F5, PR #49) or its seat check
// fails. Then W and S stay the stick, which a car ignores; this is the backstop. The game gets that pad through GameInput, where Kerosene's stub already sits (above), so: while you sit
// in the driver's seat of any vehicle and hold W or S, Kerosene asks the layer what it hands the game (its own
// GetGamepadState, about every 100 ms). If its trigger for that key is already pressed, the layer has it right and
// nothing is added. If not, the stub raises the trigger to full: never lowered, never in place of what the pad or the
// layer gives, so a layer that gets it right (or one with no stand-in pad) is unchanged. The same triggers drive cars,
// bikes, boats and aircraft on a pad. Not while typing, setting a hotkey, freecam or noclip (every key is the menu's
// then), not with another program in front, and off 0.25 s after the keys are let go or Kerosene stops.
// settings.ini: keyboard_driving=0 turns it off.
bool g_driver = false;           // in the driver's seat, as last looked at
ULONGLONG g_driveSeatAt = 0;     // when (0: look at once)
ULONGLONG g_driveLayerAt = 0;    // when the layer's pad was last looked at
bool g_driveNeedLT = false, g_driveNeedRT = false;
bool g_injOn = false;
bool g_driveFault = false;
int g_driveSaid = 0;             // 1: said the layer leaves them out; 2: said it has them

void inject(ULONGLONG until, float lt, float rt) {
    for (StubData* d : g_stubs) {
        if (!until) d->injUntil = 0;  // first: the stub stops adding before the values change
        d->injLT = lt, d->injRT = rt;
        if (until) d->injUntil = until;
    }
    g_injOn = until != 0;
}
void driveStop() {
    if (g_injOn) inject(0, 0.0f, 0.0f);
    g_driveSeatAt = g_driveLayerAt = 0;
}

// One frame: w and s held (and the game in front, nothing asking for every key), at `now`.
void driveStep(bool w, bool s, ULONGLONG now) {
    if (!w && !s) return driveStop();
    if (!g_driveSeatAt || now - g_driveSeatAt >= 250) {
        g_driveSeatAt = now;
        g_driver = game::driverSeat();
    }
    if (!g_driver) return driveStop();
    if (!g_driveLayerAt || now - g_driveLayerAt >= 100) {
        g_driveLayerAt = now;
        uint32_t st[7];
        const int r = giLayerPadGuarded(st);
        if (r < 0) {
            g_driveFault = true;
            inject(0, 0.0f, 0.0f);
            util::log("keyboard: a fault asking the layer for its pad: W and S aren't added as the throttle and brake");
            return;
        }
        if (r == 0) return driveStop();  // no pad reading at all: the game takes the keyboard itself
        float lt, rt, ly;
        std::memcpy(&lt, &st[1], 4), std::memcpy(&rt, &st[2], 4), std::memcpy(&ly, &st[4], 4);
        g_driveNeedRT = w && !(rt >= 0.5f);
        g_driveNeedLT = s && !(lt >= 0.5f);
        if ((g_driveNeedRT || g_driveNeedLT) && g_driveSaid != 1) {
            g_driveSaid = 1;
            util::log("keyboard: in the driver's seat the layer doesn't make %s the %s (its pad: LT %.2f, RT %.2f, left stick "
                      "Y %.2f): Kerosene adds it while the key is held (settings.ini keyboard_driving=0 turns this off)",
                      w ? "W" : "S", w ? "throttle" : "brake", lt, rt, ly);
        } else if (!g_driveNeedRT && !g_driveNeedLT && !g_driveSaid) {
            g_driveSaid = 2;
            util::log("keyboard: in the driver's seat the layer makes W and S the throttle and brake itself: nothing added");
        }
    }
    const bool lt = s && g_driveNeedLT, rt = w && g_driveNeedRT;
    if (lt || rt) inject(now + 250, lt ? 1.0f : 0.0f, rt ? 1.0f : 0.0f);
    else if (g_injOn) inject(0, 0.0f, 0.0f);
}

// Script thread, every frame (natives are safe here).
void driveAssist() {
    if (!g_driveEnabled || g_driveFault || g_stubs.empty() || !g_giInput) return;
    const bool keys = !g_allKeysLast && gameInFront();
    const bool w = keys && GetAsyncKeyState('W') < 0, s = keys && GetAsyncKeyState('S') < 0;
    driveStep(w, s, GetTickCount64());
}

// ---- a check of the keyboard with the menu open: a few lines in Kerosene's log per run -----------------------------
// While the menu is open and you hold W, A, S or D (as Kerosene itself sees the key, through ViceHook), what each stage
// on the way to the game makes of it: the layer's own GetAsyncKeyState import (with Kerosene's stub: what the layer
// polls), Windows' GetAsyncKeyState (with ViceHook's hook), the game's GameInput keyboard reading, and the game's pad
// reading (the stand-in pad a layer builds from the keys: larp's W and S are the triggers when driving).
struct KeyCheck {
    int layer = -1, user32 = -1;  // 1 down, 0 up, -1 not looked at
    int keys = -1;                // the keyboard reading's keys, -1 none
    uint8_t vks[8] = {};
    bool pad = false;
    uint32_t buttons = 0;
    float lt = 0, rt = 0, lx = 0, ly = 0;
};
void keyCheckRead(int vk, KeyCheck* o) {
    if (g_layerAsyncSlot) o->layer = reinterpret_cast<SHORT(WINAPI*)(int)>(*g_layerAsyncSlot)(vk) < 0 ? 1 : 0;
    o->user32 = GetAsyncKeyState(vk) < 0 ? 1 : 0;
    if (!g_giInput) return;
    auto current = reinterpret_cast<GiCurrentFn>((*static_cast<void***>(g_giInput))[4]);
    void* r = nullptr;
    if (SUCCEEDED(current(g_giInput, kKindKeyboard, nullptr, &r)) && r) {
        void** vt = *static_cast<void***>(r);
        struct K { uint32_t sc, cp; uint8_t vk, dead, p0, p1; } k[16];
        const uint32_t n = reinterpret_cast<uint32_t(WINAPI*)(void*, uint32_t, K*)>(vt[kSlotKeyState])(r, 16, k);
        o->keys = int(n);
        for (uint32_t i = 0; i < n && i < 8; ++i) o->vks[i] = k[i].vk;
        reinterpret_cast<GiReleaseFn>(vt[2])(r);
    }
    r = nullptr;
    if (SUCCEEDED(current(g_giInput, kKindGamepad, nullptr, &r)) && r) {
        void** vt = *static_cast<void***>(r);
        uint32_t st[7] = {};
        if (reinterpret_cast<GiPadFn>(vt[kSlotGamepadState])(r, st)) {
            o->pad = true;
            o->buttons = st[0];
            std::memcpy(&o->lt, &st[1], 4), std::memcpy(&o->rt, &st[2], 4);
            std::memcpy(&o->lx, &st[3], 4), std::memcpy(&o->ly, &st[4], 4);
        }
        reinterpret_cast<GiReleaseFn>(vt[2])(r);
    }
}
#ifdef _MSC_VER
int keyCheckGuarded(int vk, KeyCheck* o) { __try { keyCheckRead(vk, o); return 1; } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; } }
#else
int keyCheckGuarded(int vk, KeyCheck* o) { keyCheckRead(vk, o); return 1; }
#endif
int g_checkLines = 0;
ULONGLONG g_checkNext = 0;
void keyCheck(bool menuOpen) {
    if (!menuOpen || g_checkLines >= 8) return;
    int vk = 0;
    for (int k : {'W', 'S', 'A', 'D'})
        if (ui::keyDown(k)) {
            vk = k;
            break;
        }
    const ULONGLONG now = GetTickCount64();
    if (!vk || now < g_checkNext) return;
    g_checkNext = now + 1500;
    ++g_checkLines;
    KeyCheck o;
    if (!keyCheckGuarded(vk, &o)) {
        g_checkLines = 99;
        util::log("keyboard check: a fault reading the layer's input; no more checks this run");
        return;
    }
    auto yn = [](int v) { return v < 0 ? "not found" : v ? "down" : "UP"; };
    std::string keys = o.keys < 0 ? std::string("no keyboard reading") : o.keys == 0 ? std::string("no keys") : std::string();
    for (int i = 0; i < o.keys && i < 8; ++i)
        keys += (i ? " " : "") + (o.vks[i] >= 'A' && o.vks[i] <= 'Z' ? std::string(1, char(o.vks[i])) : util::fmt("0x%02X", o.vks[i]));
    const std::string pad = o.pad ? util::fmt("buttons 0x%04X, LT %.2f, RT %.2f, left stick %.2f %.2f", o.buttons, o.lt, o.rt, o.lx, o.ly)
                                  : std::string("no pad reading");
    util::log("keyboard check (menu open, %c held): the layer's GetAsyncKeyState says %s; Windows' (through ViceHook) %s; "
              "the game's keyboard reading: %s; the game's pad: %s", vk, yn(o.layer), yn(o.user32), keys.c_str(), pad.c_str());
}

}  // namespace

// ==============================================================================================================

bool readHid(util::Pad* io, int* family) {
    ensureThread();
    g_hidButtons = 0;
    if (g_open.load() == 0) return false;
    std::lock_guard<std::mutex> lk(g_mutex);
    const ULONGLONG now = GetTickCount64();  // under the lock: every stamp in g_latest is from before it
    bool any = false;
    int fam = -1;
    for (const Latest& l : g_latest) {
        if (now > l.at && now - l.at > 500) continue;  // a pad that's on reports many times a second
        any = true;
        const State& s = l.state;
        io->buttons |= s.buttons;
        io->leftTrigger = std::max(io->leftTrigger, s.lt), io->rightTrigger = std::max(io->rightTrigger, s.rt);
        if (std::abs(int(s.lx)) + std::abs(int(s.ly)) > std::abs(int(io->lx)) + std::abs(int(io->ly))) io->lx = s.lx, io->ly = s.ly;
        if (std::abs(int(s.rx)) + std::abs(int(s.ry)) > std::abs(int(io->rx)) + std::abs(int(io->ry))) io->rx = s.rx, io->ry = s.ry;
        if (s.buttons && fam < 0) fam = familyOf(l.kind);  // the pad being pressed decides the labels
        if (s.buttons && emulable(l.kind)) g_hidButtons |= s.buttons, g_hidKind = l.kind;  // for emuTick
    }
    if (family && fam >= 0) *family = fam;
    return any;
}

int connectedFamily() {
    std::lock_guard<std::mutex> lk(g_mutex);
    const ULONGLONG now = GetTickCount64();
    bool sony = false, nintendo = false;
    for (const Latest& l : g_latest) {
        if (now > l.at && now - l.at > 500) continue;
        sony = sony || familyOf(l.kind) == 1;
        nintendo = nintendo || familyOf(l.kind) == 2;
    }
    return sony ? 1 : nintendo ? 2 : 0;
}

void padSeen() { g_padSeen = true; }

void keepFromGame() {
    const ULONGLONG now = GetTickCount64(), until = now + 400;
    g_lastKeep = now;
    if (g_filterEnabled)
        for (StubData* d : g_stubs) d->until = until;
    if (g_emu) g_emu->block = until;  // the emulated Xbox pad too
}

void tick() {
    static bool said = false;
    if (!said) {
        said = true;
        HMODULE vh = GetModuleHandleW(L"ViceHook.dll");
        const bool padApi = vh && GetProcAddress(vh, "getPadState");
        util::log("pads: Xbox pads (and Steam Input / DS4Windows) through %s%s; PlayStation (DualShock 4, DualSense, Edge) "
                  "and Switch Pro pads read by Kerosene itself (HID, USB and Bluetooth, read only)",
                  padApi ? "ViceHook" : "XInput", GetModuleHandleW(L"SDL3.dll") ? ", and the layer's SDL3 pads through ViceHook" : "");
    }
    std::vector<std::string> lines;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        lines.swap(g_logs);
    }
    for (const std::string& l : lines) util::log("%s", l.c_str());
    readSettings();
    keyCheck(g_menuKeysAsked);  // with the menu open: where a held W, A, S or D gets to (a few log lines per run)
    g_menuKeysAsked = false;
    publishKeys();  // last frame's keyboard requests (pads::block)
    giInstall();
    scanTick();
    emuTick();
    driveAssist();
}

void block(uint32_t what) {
    uint32_t vh = what & VH_BLOCK_PAD_NAV;
    if (what & VH_BLOCK_KEYBOARD) {
        vh |= VH_BLOCK_KEYBOARD;  // ViceHook's too (GetAsyncKeyState for every caller), as before
        g_allKeysReq = true;
        addAllKeys(g_keyReq);
        g_keyReqAny = true;
    } else if (what & kBlockMenuKeys) {
        if (keyFilterOn()) {
            addMenuKeys(g_keyReq);
            g_keyReqAny = true;
            g_menuKeysAsked = true;
        } else {
            vh |= VH_BLOCK_KEYBOARD;  // no keyboard filter in this layer: the whole keyboard, as before 0.10.2
        }
    }
    if (vh) blockGameInput(vh);
    if (what & VH_BLOCK_PAD_NAV) keepFromGame();
}

// Key Bindings' Keep From Game (0.11.0): one key, this frame, through the same per-key filter as the open menu's keys.
bool blockKey(int vk) {
    if (vk <= 0 || vk >= 256 || !keyFilterOn()) return false;
    g_keyReq[vk >> 3] |= BYTE(1 << (vk & 7));
    g_keyReqAny = true;
    return true;
}

void shutdown() {
    g_stop.store(true);  // the reader ends at its next wake-up (it holds its own reference to Kerosene.asi)
    for (StubData* d : g_stubs) d->until = 0, d->injUntil = 0;  // the game's own buttons and triggers again at once; the
                                                                   // stubs stay, passing through
    if (g_emu) g_emu->block = 0;
    if (g_kb) g_kb->until = 0;  // every key back to the game at once; the key stubs stay, passing through
    // The emulated pad isn't stopped here: after a hot reload the next copy carries it on (its slot stays set), and
    // with no copy left it lapses by itself once the reader is gone (fresh for at most a second).
}

}  // namespace pads

#else  // not Windows (tests/sim): no HID, no GameInput

namespace pads {
bool readHid(util::Pad*, int*) { return false; }
int connectedFamily() { return 0; }
void padSeen() {}
void keepFromGame() {}
void tick() {}
void block(uint32_t what) {  // the simulator: ViceHook's flags (no keyboard filter here, so the menu's keys are every key)
    uint32_t vh = what & (VH_BLOCK_KEYBOARD | VH_BLOCK_PAD_NAV);
    if (what & kBlockMenuKeys) vh |= VH_BLOCK_KEYBOARD;
    if (vh) blockGameInput(vh);
}
bool g_simKeyFilter = false;  // a test turns the keyboard filter on (sim.cpp)
std::vector<int> g_simBlocked;  // the keys blockKey kept this frame
bool blockKey(int vk) {
    if (!g_simKeyFilter || vk <= 0 || vk >= 256) return false;
    g_simBlocked.push_back(vk);
    return true;
}
void shutdown() {}
}  // namespace pads

#endif
