// Kerosene - utilities: strings, hashing, paths, ini files, logging.
//
// Translations (0.10.0): fmt / notify / toast translate their format text, by xuanwoa (github.com/xuanwoa, pull
// request #15).
#include "kerosene.h"
#include <xinput.h>

#include <algorithm>
#include <cstdlib>
#include <deque>
#include <mutex>

extern HMODULE g_module;  // main.cpp

namespace util {

std::string fmt(const char* f, ...) {
    char buf[1024];
    const std::string translated = i18n::tr(f ? f : "");
    va_list ap;
    va_start(ap, f);
    vsnprintf(buf, sizeof(buf), translated.c_str(), ap);
    va_end(ap);
    return buf;
}

namespace {
constexpr size_t kMaxRecentLogs = 32;
std::mutex g_logMu;
std::deque<std::string> g_recentLogs;
int g_logCount = 0;

void pushRecentLog(const char* msg) {
    std::lock_guard<std::mutex> lk(g_logMu);
    ++g_logCount;
    g_recentLogs.emplace_back(msg ? msg : "");
    if (g_recentLogs.size() > kMaxRecentLogs) g_recentLogs.pop_front();
}
}  // namespace

std::vector<std::string> recentLogs() {
    std::lock_guard<std::mutex> lk(g_logMu);
    return {g_recentLogs.begin(), g_recentLogs.end()};
}

int logCount() {
    std::lock_guard<std::mutex> lk(g_logMu);
    return g_logCount;
}

void log(const char* f, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, f);
    vsnprintf(buf, sizeof(buf), f, ap);
    va_end(ap);
    pushRecentLog(buf);
    logLine((std::string("[Kerosene] ") + buf).c_str());
}

void notify(const char* f, ...) {
    char buf[512];
    const std::string translated = i18n::tr(f ? f : "");
    va_list ap;
    va_start(ap, f);
    vsnprintf(buf, sizeof(buf), translated.c_str(), ap);
    va_end(ap);
    pushRecentLog(buf);
    logLine((std::string("[Kerosene] ") + buf).c_str());
    if (!ui::settings.cleanMode) showNotification(buf);
}

void toast(const char* f, ...) {
    if (ui::settings.cleanMode) return;
    char buf[512];
    const std::string translated = i18n::tr(f ? f : "");
    va_list ap;
    va_start(ap, f);
    vsnprintf(buf, sizeof(buf), translated.c_str(), ap);
    va_end(ap);
    showNotification(buf);
}

std::string upper(std::string s) {
    for (char& c : s)
        if (c >= 'a' && c <= 'z') c = char(c - 32);
    return s;
}

std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c + 32);
    return s;
}

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

size_t utf8Len(const std::string& s) {
    size_t n = 0;
    for (unsigned char c : s)
        if ((c & 0xC0) != 0x80) ++n;
    return n;
}

std::string utf8Prefix(const std::string& s, size_t chars) {
    size_t n = 0, i = 0;
    for (; i < s.size(); ++i) {
        if ((static_cast<unsigned char>(s[i]) & 0xC0) != 0x80) {
            if (n == chars) break;
            ++n;
        }
    }
    return s.substr(0, i);
}

std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> out;
    size_t start = 0;
    for (;;) {
        size_t p = s.find(sep, start);
        out.push_back(s.substr(start, p == std::string::npos ? std::string::npos : p - start));
        if (p == std::string::npos) break;
        start = p + 1;
    }
    return out;
}

uint32_t joaat(const char* s) {
    uint32_t h = 0;
    for (; *s; ++s) {
        char c = *s;
        if (c >= 'A' && c <= 'Z') c = char(c + 32);
        h += static_cast<uint8_t>(c);
        h += h << 10;
        h ^= h >> 6;
    }
    h += h << 3;
    h ^= h >> 11;
    h += h << 15;
    return h;
}

// GTA VI model keys: the low 64 bits of MurmurHash3_x64_128 (seed 0) of the lower-case model name.
// Checked offline against all 327 keys of the game's vehicle model table (ScriptHook VI's list, read
// from game memory) and the player's key 0x6B13B6B43F959856 = "player_story000_00".
static inline uint64_t rotl64(uint64_t x, int r) { return (x << r) | (x >> (64 - r)); }
static inline uint64_t fmix64(uint64_t k) {
    k ^= k >> 33;
    k *= 0xff51afd7ed558ccdULL;
    k ^= k >> 33;
    k *= 0xc4ceb9fe1a85ec53ULL;
    k ^= k >> 33;
    return k;
}
uint64_t modelKey(const std::string& name) {
    const std::string s = lower(name);
    const uint8_t* data = reinterpret_cast<const uint8_t*>(s.data());
    const size_t len = s.size();
    const size_t nblocks = len / 16;
    uint64_t h1 = 0, h2 = 0;
    const uint64_t c1 = 0x87c37b91114253d5ULL, c2 = 0x4cf5ad432745937fULL;
    for (size_t i = 0; i < nblocks; ++i) {
        uint64_t k1, k2;
        memcpy(&k1, data + i * 16, 8);
        memcpy(&k2, data + i * 16 + 8, 8);
        k1 *= c1; k1 = rotl64(k1, 31); k1 *= c2; h1 ^= k1;
        h1 = rotl64(h1, 27); h1 += h2; h1 = h1 * 5 + 0x52dce729;
        k2 *= c2; k2 = rotl64(k2, 33); k2 *= c1; h2 ^= k2;
        h2 = rotl64(h2, 31); h2 += h1; h2 = h2 * 5 + 0x38495ab5;
    }
    const uint8_t* tail = data + nblocks * 16;
    uint64_t k1 = 0, k2 = 0;
    switch (len & 15) {
    case 15: k2 ^= uint64_t(tail[14]) << 48; [[fallthrough]];
    case 14: k2 ^= uint64_t(tail[13]) << 40; [[fallthrough]];
    case 13: k2 ^= uint64_t(tail[12]) << 32; [[fallthrough]];
    case 12: k2 ^= uint64_t(tail[11]) << 24; [[fallthrough]];
    case 11: k2 ^= uint64_t(tail[10]) << 16; [[fallthrough]];
    case 10: k2 ^= uint64_t(tail[9]) << 8; [[fallthrough]];
    case 9:  k2 ^= uint64_t(tail[8]);
             k2 *= c2; k2 = rotl64(k2, 33); k2 *= c1; h2 ^= k2; [[fallthrough]];
    case 8:  k1 ^= uint64_t(tail[7]) << 56; [[fallthrough]];
    case 7:  k1 ^= uint64_t(tail[6]) << 48; [[fallthrough]];
    case 6:  k1 ^= uint64_t(tail[5]) << 40; [[fallthrough]];
    case 5:  k1 ^= uint64_t(tail[4]) << 32; [[fallthrough]];
    case 4:  k1 ^= uint64_t(tail[3]) << 24; [[fallthrough]];
    case 3:  k1 ^= uint64_t(tail[2]) << 16; [[fallthrough]];
    case 2:  k1 ^= uint64_t(tail[1]) << 8; [[fallthrough]];
    case 1:  k1 ^= uint64_t(tail[0]);
             k1 *= c1; k1 = rotl64(k1, 31); k1 *= c2; h1 ^= k1; break;
    default: break;
    }
    h1 ^= len;
    h2 ^= len;
    h1 += h2;
    h2 += h1;
    h1 = fmix64(h1);
    h2 = fmix64(h2);
    h1 += h2;
    return h1;
}

std::string toUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string out(size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &out[0], n, nullptr, nullptr);
    return out;
}

std::wstring toWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring out(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &out[0], n);
    return out;
}

bool fileExists(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring moduleDir() {
    // Under ViceHook's hot reload the plugin runs from a copy in %TEMP%, but GetModuleFileName
    // still reports its path in the mods folder (ViceHook README, "Hot reload").
    wchar_t buf[MAX_PATH] = {};
    DWORD n = GetModuleFileNameW(g_module, buf, MAX_PATH);
    std::wstring p(buf, n);
    size_t slash = p.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L"" : p.substr(0, slash + 1);
}

std::wstring dataDir() {
    static std::wstring dir;
    if (dir.empty()) {
        dir = moduleDir() + L"Kerosene\\";
        // Before the Kerosene rename the folder was ViceVI: move it so settings, bookmarks and outfits carry over.
        const std::wstring old = moduleDir() + L"ViceVI";
        if (GetFileAttributesW(dir.c_str()) == INVALID_FILE_ATTRIBUTES && GetFileAttributesW(old.c_str()) != INVALID_FILE_ATTRIBUTES)
            MoveFileW(old.c_str(), dir.substr(0, dir.size() - 1).c_str());
        CreateDirectoryW(dir.c_str(), nullptr);
    }
    return dir;
}

std::vector<std::string> readLines(const std::wstring& path) {
    std::vector<std::string> lines;
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return lines;
    std::string cur;
    char buf[4096];
    size_t n;
    bool first = true;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        size_t i = 0;
        if (first && n >= 3 && (unsigned char)buf[0] == 0xEF && (unsigned char)buf[1] == 0xBB && (unsigned char)buf[2] == 0xBF)
            i = 3;  // UTF-8 BOM
        first = false;
        for (; i < n; ++i) {
            if (buf[i] == '\n') {
                if (!cur.empty() && cur.back() == '\r') cur.pop_back();
                lines.push_back(cur);
                cur.clear();
            } else {
                cur += buf[i];
            }
        }
    }
    if (!cur.empty()) {
        if (cur.back() == '\r') cur.pop_back();
        lines.push_back(cur);
    }
    fclose(f);
    return lines;
}

bool writeFile(const std::wstring& path, const std::string& text) {
    // Write to a temp file and swap it in, so a crash mid-write never leaves a half file.
    std::wstring tmp = path + L".tmp";
    FILE* f = _wfopen(tmp.c_str(), L"wb");
    if (!f) return false;
    bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
    ok = fclose(f) == 0 && ok;
    if (!ok) { DeleteFileW(tmp.c_str()); return false; }
    return MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

double now() {
    static const double inv = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return 1.0 / double(f.QuadPart);
    }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return double(c.QuadPart) * inv;
}

// The game process's start time and id (woxa99, pull request #20): a hot reload of Kerosene keeps it, a new run of
// the game changes it, so state.ini can tell its own references from an earlier run's.
const std::string& gameSessionId() {
    static const std::string id = [] {
        FILETIME start{}, exit{}, kernel{}, user{};
        if (GetProcessTimes(GetCurrentProcess(), &start, &exit, &kernel, &user))
            return fmt("%08lX%08lX-%lu", start.dwHighDateTime, start.dwLowDateTime, GetCurrentProcessId());
        return std::string();
    }();
    return id;
}

// ---- Ini --------------------------------------------------------------------------------------
bool Ini::load(const std::wstring& path) {
    kv.clear();
    if (!fileExists(path)) return false;
    for (const std::string& raw : readLines(path)) {
        std::string l = trim(raw);
        if (l.empty() || l[0] == '#' || l[0] == ';' || l[0] == '[') continue;
        size_t eq = l.find('=');
        if (eq == std::string::npos) continue;
        std::string key = trim(l.substr(0, eq));
        // Up to 0.10.1 Visuals saved settings.ini with "Kerosene settings" as its header, with no # and no line break, so
        // it stuck to the first key ("Kerosene settingsvis_ped"), once more with every save: the key is read back as it was.
        static const std::string kStuck = "Kerosene settings";
        while (key.size() > kStuck.size() && key.compare(0, kStuck.size(), kStuck) == 0) key.erase(0, kStuck.size());
        set(key, trim(l.substr(eq + 1)));
    }
    return true;
}

bool Ini::save(const std::wstring& path, const char* header) const {
    std::string out;
    if (header) out += header;
    for (const auto& p : kv) out += p.first + "=" + p.second + "\n";
    return writeFile(path, out);
}

std::string Ini::get(const std::string& k, const std::string& def) const {
    for (const auto& p : kv)
        if (p.first == k) return p.second;
    return def;
}

float Ini::getf(const std::string& k, float def) const {
    std::string v = get(k);
    if (v.empty()) return def;
    char* end = nullptr;
    float f = strtof(v.c_str(), &end);
    return (end && end != v.c_str() && std::isfinite(f)) ? f : def;
}

int Ini::geti(const std::string& k, int def) const {
    std::string v = get(k);
    if (v.empty()) return def;
    char* end = nullptr;
    long n = strtol(v.c_str(), &end, 0);
    return (end && end != v.c_str()) ? int(n) : def;
}

void Ini::set(const std::string& k, const std::string& v) {
    for (auto& p : kv)
        if (p.first == k) { p.second = v; return; }
    kv.emplace_back(k, v);
}

void Ini::setf(const std::string& k, float v) { set(k, fmt("%.4f", v)); }
void Ini::seti(const std::string& k, int v) { set(k, fmt("%d", v)); }

}  // namespace util

// ---- pads -------------------------------------------------------------------------------------
// Every pad, merged (buttons OR-ed, so a pad seen two ways is still one press):
//   ViceHook newer than 0.3.2 exports getPadState: XInput (Xbox pads, and whatever Steam Input or DS4Windows shows as
//   one) and, under a layer with SDL3.dll, what the layer reads through it. Older builds don't, so it is looked up,
//   not linked, and XInput is read here instead (all four slots, merged the same way).
//   pads.cpp: PlayStation and Switch Pro pads, read by Kerosene itself from HID, whatever the layer (0.10.2: before,
//   those reached the menu only when the layer read them through SDL3.dll).
namespace {
typedef BOOL(WINAPI* GetPadStateFn)(util::Pad*);
typedef DWORD(WINAPI* XInputGetStateFn)(DWORD, XINPUT_STATE*);
int g_padFamily = 0;  // util::padFamily
void mergeStick(SHORT& x, SHORT& y, SHORT nx, SHORT ny) {
    if (std::abs(int(nx)) + std::abs(int(ny)) > std::abs(int(x)) + std::abs(int(y))) x = nx, y = ny;
}
}  // namespace

bool util::padState(Pad* out) {
    static_assert(sizeof(Pad) == sizeof(XINPUT_GAMEPAD), "Pad has XINPUT_GAMEPAD's layout");
    static GetPadStateFn hook = nullptr;
    static XInputGetStateFn xinput = nullptr;
    static bool tried = false;
    if (!tried) {
        tried = true;
        if (HMODULE vh = GetModuleHandleW(L"ViceHook.dll")) hook = reinterpret_cast<GetPadStateFn>(GetProcAddress(vh, "getPadState"));
        if (!hook) {
            HMODULE m = GetModuleHandleW(L"xinput1_4.dll");
            if (!m) m = LoadLibraryW(L"xinput1_4.dll");
            if (m) xinput = reinterpret_cast<XInputGetStateFn>(GetProcAddress(m, "XInputGetState"));
        }
    }
    *out = Pad{};
    bool any = false;
    if (hook) any = hook(out) != FALSE;
    for (DWORD i = 0; !hook && xinput && i < 4; ++i) {
        XINPUT_STATE s{};
        if (xinput(i, &s) != ERROR_SUCCESS) continue;
        any = true;
        const XINPUT_GAMEPAD& g = s.Gamepad;
        out->buttons |= g.wButtons;
        out->leftTrigger = std::max(out->leftTrigger, g.bLeftTrigger);
        out->rightTrigger = std::max(out->rightTrigger, g.bRightTrigger);
        mergeStick(out->lx, out->ly, g.sThumbLX, g.sThumbLY);
        mergeStick(out->rx, out->ry, g.sThumbRX, g.sThumbRY);
    }
    const WORD fromHook = out->buttons;
    Pad hid{};
    int hidFamily = -1;
    const bool hidAny = pads::readHid(&hid, &hidFamily);
    if (hidAny) {
        any = true;
        out->buttons |= hid.buttons;
        out->leftTrigger = std::max(out->leftTrigger, hid.leftTrigger);
        out->rightTrigger = std::max(out->rightTrigger, hid.rightTrigger);
        mergeStick(out->lx, out->ly, hid.lx, hid.ly);
        mergeStick(out->rx, out->ry, hid.rx, hid.ry);
    }
    // Which labels the menu shows: the style of the pad a button was last pressed on. A press that came through
    // XInput / SDL from a PlayStation or Switch pad (a remapper, or the layer's SDL) shows that pad's style too.
    if (hid.buttons && hidFamily >= 0) g_padFamily = hidFamily;
    else if (fromHook) g_padFamily = pads::connectedFamily();
    // Once per route, the first button seen (Kerosene's log says which way pads reach the menu).
    static bool saidHook = false, saidHid = false;
    if (fromHook && !saidHook) {
        saidHook = true;
        log("pads: menu buttons come through %s", hook ? "ViceHook (XInput, and the layer's SDL3 pads)" : "XInput");
    }
    if (hid.buttons && !saidHid) {
        saidHid = true;
        log("pads: menu buttons come from Kerosene's own HID reader (%s pad)", hidFamily == 2 ? "Switch Pro" : "PlayStation");
    }
    if (any) pads::padSeen();
    return any;
}

int util::padFamily() { return g_padFamily; }
