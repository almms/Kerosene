// Windows unit tests for Kerosene fork improvements:
//   - util::log / util::recentLogs ring buffer
//   - i18n fast-path & lookup
//   - ui::Menu onFocus / onLeave lifecycle, Home/End, wrapNav, perfStats
//   - thumbs disk cache scan, BMP detection, hover state & preview card draw
#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

// Provide stub ViceHook exports before including kerosene.h
#define VICEHOOK_BUILDING
#include "kerosene.h"

HMODULE g_module = nullptr;

static int g_rects = 0, g_texts = 0, g_images = 0, g_texCreated = 0;
static uint64_t g_nativeBuf[16] = {};

extern "C" {
VH_API void scriptRegister(HMODULE, void (*)()) {}
VH_API void scriptUnregister(HMODULE) {}
VH_API void scriptWait(DWORD) {}
VH_API void nativeInit(uint64_t) {}
VH_API void nativePush64(uint64_t) {}
VH_API uint64_t* nativeCall() { return g_nativeBuf; }
VH_API BOOL nativeExists(uint64_t) { return TRUE; }
VH_API void keyboardHandlerRegister(KeyboardHandler) {}
VH_API void keyboardHandlerUnregister(KeyboardHandler) {}
VH_API void blockGameInput(uint32_t) {}
VH_API BOOL getPadState(VhPad*) { return FALSE; }
VH_API void drawRect(float, float, float, float, uint32_t) { ++g_rects; }
VH_API void drawText(const char*, float, float, float, uint32_t, int) { ++g_texts; }
VH_API int createTexture(const char* p) {
    if (!p || !*p) return -1;
    FILE* f = fopen(p, "rb");
    if (!f) return -1;
    fclose(f);
    return ++g_texCreated;
}
VH_API void drawImage(int, float, float, float, float, float) { ++g_images; }
VH_API void showNotification(const char*) {}
VH_API BOOL spawnObject(uint64_t, Vector3, Object*) { return FALSE; }
VH_API BOOL spawnVehicle(uint64_t, Vector3, float, Vehicle*) { return FALSE; }
VH_API BOOL spawnPed(uint64_t, Vector3, float, Ped*) { return FALSE; }
VH_API uint32_t getGameVersion() { return KEROSENE_GAME_BUILD; }
VH_API uint32_t getHookVersion() { return 0x000303; }
VH_API void logLine(const char*) {}
VH_API void* getGameBase() { return nullptr; }
}

// Minimal stubs for modules referenced by ui.cpp / thumbs.cpp / jobs.cpp
namespace pads {
bool readHid(util::Pad*, int*) { return false; }
int connectedFamily() { return 0; }
void padSeen() {}
void keepFromGame() {}
void block(uint32_t) {}
void tick() {}
void shutdown() {}
}  // namespace pads

namespace addons {
std::vector<std::pair<std::string, std::string>> themeSources() { return {}; }
}  // namespace addons

namespace settingsm {
void save() {}
}  // namespace settingsm

namespace remember {
void changed() {}
void pageBuilt(int) {}
}  // namespace remember

namespace keybinds {
void notePressed(int, int, const std::string&) {}
void capture(int, int, const std::string&) {}
}  // namespace keybinds

namespace models {
std::vector<Model> g_veh;
std::vector<Model> g_ped;
std::vector<Category> g_cats;
void load() {}
std::vector<Model>& list(Kind k) { return k == VEHICLES ? g_veh : g_ped; }
std::vector<Category>& categories(Kind) { return g_cats; }
void validateSome(int) {}
int checked(Kind) { return 0; }
int accepted(Kind) { return 0; }
bool validationDone() { return true; }
const Model* find(Kind, uint64_t) { return nullptr; }
std::string prettyName(const std::string& n) { return n; }
}  // namespace models

namespace game {
Ped me() { return Ped{1, 1}; }
bool exists(const Entity& e) { return e.valid(); }
Vector3 coords(const Entity&) { return {0, 0, 0}; }
float heading(const Entity&) { return 0.f; }
Vector3 offset(const Entity&, float, float, float) { return {0, 5, 0}; }
bool worldToScreen(Vector3, float* x, float* y) { *x = 0.6f; *y = 0.5f; return true; }
bool loadModel(uint64_t, int) { return true; }
void releaseModel(uint64_t) {}
bool modelIsVehicle(uint64_t) { return true; }
bool createVehicle(uint64_t, Vector3, float, Vehicle*) { return false; }
bool deleteEntity(Entity&) { return true; }
}  // namespace game

static int g_pass = 0, g_fail = 0;
#define CHECK(cond, msg)                                                           \
    do {                                                                           \
        if (cond) {                                                                \
            ++g_pass;                                                              \
            printf("PASS %s\n", msg);                                              \
        } else {                                                                   \
            ++g_fail;                                                              \
            printf("FAIL %s (line %d)\n", msg, __LINE__);                          \
        }                                                                          \
    } while (0)

static void pressKey(int vk) {
    ui::onKeyboard(DWORD(vk), 1, 0, FALSE, FALSE, FALSE, FALSE);
    ui::onKeyboard(DWORD(vk), 1, 0, FALSE, FALSE, TRUE, TRUE);
}

int main() {
    g_module = GetModuleHandleW(nullptr);
    ui::settings.animations = false;

    // 1. util::log & recentLogs ring buffer
    for (int i = 0; i < 40; ++i) util::log("test-entry-%02d", i);
    const auto logs = util::recentLogs();
    CHECK(util::logCount() >= 40, "logCount tracks total logs");
    CHECK(logs.size() == 32, "recentLogs caps at 32 entries");
    CHECK(logs.back() == "test-entry-39", "recentLogs keeps newest entry");
    CHECK(logs.front() == "test-entry-08", "recentLogs evicts oldest entries");

    // 2. i18n fast path
    i18n::setLanguage("en-US");
    CHECK(i18n::tr("Hello World") == "Hello World", "i18n English fast-path returns source");
    CHECK(i18n::name("vehicle", "adder", "Adder") == "Adder", "i18n name English fast-path returns fallback");

    // 3. ui::Menu onFocus / onLeave lifecycle, Home/End, wrapNav
    int root = ui::create("Root");
    int child = ui::create("Child");
    int focused = -1, leftCount = 0;
    ui::get(root).link("Go Child", child, "desc");
    ui::get(child).rebuild = [](ui::Menu& m) {
        m.action("Item 0", "", [] {});
        m.action("Item 1", "", [] {});
        m.action("Item 2", "", [] {});
    };
    ui::get(child).onFocus = [&](int sel) { focused = sel; };
    ui::get(child).onLeave = [&]() { ++leftCount; };

    ui::open();
    ui::tick(1.0, 0.016f);
    CHECK(ui::isOpen(), "menu opens");
    ui::push(child);
    ui::tick(1.1, 0.016f);
    CHECK(focused == 0, "onFocus fires on push (sel 0)");

    pressKey(VK_DOWN);
    ui::tick(1.2, 0.016f);
    CHECK(focused == 1, "onFocus fires on VK_DOWN (sel 1)");

    pressKey(VK_END);
    ui::tick(1.3, 0.016f);
    CHECK(focused == 2, "VK_END jumps to last item (sel 2)");

    pressKey(VK_DOWN);
    ui::tick(1.4, 0.016f);
    CHECK(focused == 0, "wrapNav wraps from bottom to top (sel 0)");

    ui::settings.wrapNav = false;
    pressKey(VK_UP);
    ui::tick(1.5, 0.016f);
    CHECK(focused == 0, "wrapNav=false stops at top");

    ui::pop();
    CHECK(leftCount == 1, "onLeave fires on pop");

    ui::push(child);
    ui::tick(1.6, 0.016f);
    ui::close();
    CHECK(leftCount == 2, "onLeave fires on close");
    CHECK(ui::perfStats().fps > 0.f, "perfStats records smoothed FPS");

    // 4. thumbs cache scan & preview card drawing
    const std::wstring cacheV = util::dataDir() + L"cache\\vehicles\\";
    CreateDirectoryW(util::dataDir().c_str(), nullptr);
    CreateDirectoryW((util::dataDir() + L"cache\\").c_str(), nullptr);
    CreateDirectoryW(cacheV.c_str(), nullptr);
    FILE* f = _wfopen((cacheV + L"banshee.bmp").c_str(), L"wb");
    if (f) {
        const uint8_t dummy[58] = {'B', 'M'};
        fwrite(dummy, 1, sizeof(dummy), f);
        fclose(f);
    }
    thumbs::rescan();
    ui::open();
    thumbs::setHoveredVehicle("banshee", "Banshee");
    const int prevImg = g_images;
    thumbs::drawPreviewCard();
    CHECK(g_images > prevImg, "thumbs::drawPreviewCard draws cached vehicle thumbnail");
    thumbs::clearHover();
    ui::close();
    DeleteFileW((cacheV + L"banshee.bmp").c_str());

    printf("\nSummary: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
