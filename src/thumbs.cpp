// Kerosene - Automatic thumbnail generation, disk caching, and progressive loader
// for vehicles and clothing items.
//
// Cache layout under Kerosene\cache\:
//   vehicles\<model_name>.bmp   (also picks up .png / .jpg / .jpeg if dropped in)
//   wardrobe\<08X_id>.bmp       (also picks up .png / .jpg / .jpeg if dropped in)
//   index.ini                   (failed items list so broken models aren't retried endlessly)
#include "kerosene.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <cwctype>
#include <deque>
#include <unordered_map>
#include <unordered_set>

namespace thumbs {
namespace {

constexpr int kVehW = 256, kVehH = 144;
constexpr int kClothW = 160, kClothH = 160;
constexpr size_t kMaxLoadedTex = 128;

bool g_showCards = true;
bool g_autoCapture = true;
bool g_inited = false;

std::unordered_map<std::string, std::wstring> g_vehFiles;   // lower(modelName) -> full path
std::unordered_map<uint32_t, std::wstring> g_clothFiles;    // itemId -> full path
std::unordered_set<std::string> g_vehFailed;                // lower(modelName)
std::unordered_set<uint32_t> g_clothFailed;

// Texture cache: key ("v:<name>" or "c:<08X>") -> ViceHook texture id (-1 = failed/missing)
std::unordered_map<std::string, int> g_texCache;
std::deque<std::string> g_texOrder;

// Hover state (UI fiber)
enum class HoverKind { None, Vehicle, Clothing };
HoverKind g_hoverKind = HoverKind::None;
std::string g_hoverKey;     // "v:<lower_name>" or "c:<08X>"
std::string g_hoverTitle;
std::string g_hoverSub;
uint32_t g_hoverClothId = 0;
std::string g_hoverVehModel;

// Opportunistic capture queue (UI fiber -> worker / capture)
struct PendingCap {
    bool isVehicle = false;
    Entity ent;
    std::string key;
    uint32_t itemId = 0;
    double readyAt = 0;
};
std::deque<PendingCap> g_capQueue;

// Batch studio generator state
bool g_batchRunning = false;
bool g_batchStop = false;
int g_batchTotal = 0;
int g_batchDone = 0;
int g_batchFail = 0;
std::string g_batchCurrent;

std::wstring cacheDir() { return util::dataDir() + L"cache\\"; }
std::wstring vehDir() { return cacheDir() + L"vehicles\\"; }
std::wstring clothDir() { return cacheDir() + L"wardrobe\\"; }
std::wstring indexPath() { return cacheDir() + L"index.ini"; }

void ensureDirs() {
#ifdef _WIN32
    CreateDirectoryW(util::dataDir().c_str(), nullptr);
    CreateDirectoryW(cacheDir().c_str(), nullptr);
    CreateDirectoryW(vehDir().c_str(), nullptr);
    CreateDirectoryW(clothDir().c_str(), nullptr);
#endif
}

std::string clothKeyStr(uint32_t id) { return util::fmt("%08X", id); }

bool hasImageExt(const std::wstring& name, std::wstring* stemOut) {
    const size_t dot = name.rfind(L'.');
    if (dot == std::wstring::npos || dot == 0) return false;
    std::wstring ext = name.substr(dot);
    for (wchar_t& c : ext) c = wchar_t(std::towlower(c));
    if (ext != L".bmp" && ext != L".png" && ext != L".jpg" && ext != L".jpeg") return false;
    if (stemOut) *stemOut = name.substr(0, dot);
    return true;
}

void saveIndex() {
    ensureDirs();
    util::Ini ini;
    std::string vf;
    for (const std::string& s : g_vehFailed) {
        if (!vf.empty()) vf += ',';
        vf += s;
    }
    std::string cf;
    for (uint32_t id : g_clothFailed) {
        if (!cf.empty()) cf += ',';
        cf += clothKeyStr(id);
    }
    ini.set("failed_vehicles", vf);
    ini.set("failed_wardrobe", cf);
    ini.save(indexPath(), "# Kerosene thumbnail cache index\n");
}

void loadIndex() {
    g_vehFailed.clear();
    g_clothFailed.clear();
    util::Ini ini;
    if (!ini.load(indexPath())) return;
    for (const std::string& s : util::split(ini.get("failed_vehicles"), ',')) {
        const std::string t = util::lower(util::trim(s));
        if (!t.empty()) g_vehFailed.insert(t);
    }
    for (const std::string& s : util::split(ini.get("failed_wardrobe"), ',')) {
        const std::string t = util::trim(s);
        if (!t.empty()) g_clothFailed.insert(uint32_t(strtoul(t.c_str(), nullptr, 16)));
    }
}

void scanDisk() {
    g_vehFiles.clear();
    g_clothFiles.clear();
#ifdef _WIN32
    auto scan = [](const std::wstring& dir, auto&& onFile) {
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW((dir + L"*").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) return;
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            std::wstring stem;
            if (hasImageExt(fd.cFileName, &stem)) onFile(stem, dir + fd.cFileName);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    };
    scan(vehDir(), [](const std::wstring& stem, const std::wstring& full) {
        g_vehFiles[util::lower(util::toUtf8(stem))] = full;
    });
    scan(clothDir(), [](const std::wstring& stem, const std::wstring& full) {
        const std::string s = util::toUtf8(stem);
        if (s.size() == 8) g_clothFiles[uint32_t(strtoul(s.c_str(), nullptr, 16))] = full;
    });
#endif
}

void initOnce() {
    if (g_inited) return;
    g_inited = true;
    ensureDirs();
    loadIndex();
    scanDisk();
    util::log("thumbs: cache ready (%zu vehicles, %zu wardrobe items)", g_vehFiles.size(), g_clothFiles.size());
}

int getOrLoadTex(const std::string& cacheKey, const std::wstring& path) {
    auto it = g_texCache.find(cacheKey);
    if (it != g_texCache.end()) return it->second;
    if (g_texOrder.size() >= kMaxLoadedTex) {
        const std::string& oldest = g_texOrder.front();
        if (oldest != g_hoverKey) {
            g_texCache.erase(oldest);
            g_texOrder.pop_front();
        }
    }
    const int tex = createTexture(util::toUtf8(path).c_str());
    g_texCache[cacheKey] = tex;
    g_texOrder.push_back(cacheKey);
    return tex;
}

#ifdef _WIN32
bool writeBmp24(const std::wstring& path, int w, int h, const uint8_t* bgrTopDown) {
    const int rowStride = ((w * 3 + 3) / 4) * 4;
    const uint32_t imgSize = uint32_t(rowStride * h);
    uint8_t hdr[54] = {};
    hdr[0] = 'B'; hdr[1] = 'M';
    const uint32_t fileSize = 54 + imgSize;
    std::memcpy(hdr + 2, &fileSize, 4);
    const uint32_t offBits = 54;
    std::memcpy(hdr + 10, &offBits, 4);
    const uint32_t infoSize = 40;
    std::memcpy(hdr + 14, &infoSize, 4);
    std::memcpy(hdr + 18, &w, 4);
    const int32_t topDownH = -h;
    std::memcpy(hdr + 22, &topDownH, 4);
    const uint16_t planes = 1, bpp = 24;
    std::memcpy(hdr + 26, &planes, 2);
    std::memcpy(hdr + 28, &bpp, 2);
    std::memcpy(hdr + 34, &imgSize, 4);

    FILE* f = _wfopen(path.c_str(), L"wb");
    if (!f) return false;
    fwrite(hdr, 1, sizeof(hdr), f);
    fwrite(bgrTopDown, 1, imgSize, f);
    fclose(f);
    return true;
}

// Captures a cropped region around (sx, sy) from the foreground game window into a 24-bit BMP file.
bool captureRegionBmp(float sx, float sy, float cropFracW, float cropFracH, int outW, int outH, const std::wstring& outPath) {
    HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    if (fg) GetWindowThreadProcessId(fg, &pid);
    if (!fg || pid != GetCurrentProcessId()) return false;
    RECT rc{};
    if (!GetClientRect(fg, &rc)) return false;
    const int winW = rc.right - rc.left, winH = rc.bottom - rc.top;
    if (winW < 320 || winH < 240) return false;

    const int cw = std::max(64, std::min(winW, int(float(winW) * cropFracW)));
    const int ch = std::max(64, std::min(winH, int(float(winH) * cropFracH)));
    int cx = int(sx * float(winW)) - cw / 2;
    int cy = int(sy * float(winH)) - ch / 2;
    cx = std::max(0, std::min(winW - cw, cx));
    cy = std::max(0, std::min(winH - ch, cy));

    HDC srcDc = GetDC(fg);
    if (!srcDc) return false;
    HDC dstDc = CreateCompatibleDC(srcDc);
    if (!dstDc) { ReleaseDC(fg, srcDc); return false; }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = outW;
    bmi.bmiHeader.biHeight = -outH;  // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 24;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(dstDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        if (dib) DeleteObject(dib);
        DeleteDC(dstDc);
        ReleaseDC(fg, srcDc);
        return false;
    }

    HGDIOBJ oldBmp = SelectObject(dstDc, dib);
    SetStretchBltMode(dstDc, HALFTONE);
    SetBrushOrgEx(dstDc, 0, 0, nullptr);
    const BOOL ok = StretchBlt(dstDc, 0, 0, outW, outH, srcDc, cx, cy, cw, ch, SRCCOPY);
    GdiFlush();
    bool saved = false;
    if (ok) saved = writeBmp24(outPath, outW, outH, static_cast<const uint8_t*>(bits));

    SelectObject(dstDc, oldBmp);
    DeleteObject(dib);
    DeleteDC(dstDc);
    ReleaseDC(fg, srcDc);
    return saved;
}
#else
bool captureRegionBmp(float, float, float, float, int, int, const std::wstring&) { return false; }
#endif

bool menuCoversPoint(float sx, float sy) {
    if (!ui::isOpen()) return false;
    const float mx = ui::settings.x, mw = ui::settings.width, my = ui::settings.y;
    return sx >= mx - 0.04f && sx <= mx + mw + 0.04f && sy >= my - 0.04f && sy <= my + 0.65f;
}

void tryCaptureOne(const PendingCap& c) {
    if (!game::exists(c.ent)) return;
    const Vector3 pos = game::coords(c.ent);
    float sx = 0.5f, sy = 0.5f;
    if (!game::worldToScreen(pos, &sx, &sy)) return;
    if (sx < 0.12f || sx > 0.88f || sy < 0.12f || sy > 0.88f) return;
    if (menuCoversPoint(sx, sy)) return;

    ensureDirs();
    if (c.isVehicle) {
        const std::string lowerName = util::lower(c.key);
        if (g_vehFiles.count(lowerName)) return;
        const std::wstring outPath = vehDir() + util::toWide(lowerName) + L".bmp";
        if (captureRegionBmp(sx, sy, 0.36f, 0.36f, kVehW, kVehH, outPath)) {
            g_vehFiles[lowerName] = outPath;
            g_texCache.erase("v:" + lowerName);
            util::log("thumbs: captured vehicle %s", lowerName.c_str());
        }
    } else {
        if (g_clothFiles.count(c.itemId)) return;
        const std::wstring outPath = clothDir() + util::toWide(clothKeyStr(c.itemId)) + L".bmp";
        if (captureRegionBmp(sx, sy - 0.03f, 0.20f, 0.36f, kClothW, kClothH, outPath)) {
            g_clothFiles[c.itemId] = outPath;
            g_texCache.erase("c:" + clothKeyStr(c.itemId));
            util::log("thumbs: captured wardrobe %08X", c.itemId);
        }
    }
}

void startVehicleBatch() {
    if (g_batchRunning) return;
    initOnce();
    std::vector<models::Model> todo;
    for (const models::Model& m : models::list(models::VEHICLES)) {
        if (m.state < 0) continue;
        const std::string ln = util::lower(m.name);
        if (g_vehFiles.count(ln) || g_vehFailed.count(ln)) continue;
        todo.push_back(m);
    }
    if (todo.empty()) {
        util::notify("All available vehicles already have cached thumbnails");
        return;
    }
    g_batchRunning = true;
    g_batchStop = false;
    g_batchTotal = int(todo.size());
    g_batchDone = 0;
    g_batchFail = 0;
    g_batchCurrent.clear();

    const bool posted = jobs::post("Generating vehicle thumbnails", [todo = std::move(todo)]() mutable {
        int unsaved = 0;
        for (const models::Model& m : todo) {
            if (g_batchStop) break;
            const std::string ln = util::lower(m.name);
            g_batchCurrent = m.name;
            if (!game::modelIsVehicle(m.key)) {
                g_vehFailed.insert(ln);
                ++g_batchFail;
                ++unsaved;
                continue;
            }
            const Ped me = game::me();
            if (!game::exists(me)) { g_batchStop = true; break; }
            const Vector3 spot = game::offset(me, 0.f, 7.0f, 0.f);
            const float hdg = game::heading(me) + 2.356f;  // 3/4 front angle
            Vehicle v;
            if (!game::loadModel(m.key, 3500) || !game::createVehicle(m.key, spot, hdg, &v)) {
                game::releaseModel(m.key);
                g_vehFailed.insert(ln);
                ++g_batchFail;
                ++unsaved;
                continue;
            }
            game::releaseModel(m.key);
            ENTITY::SET_ENTITY_VISIBLE(v, TRUE);
            VEHICLE::SET_VEHICLE_ON_GROUND_PROPERLY(v, TRUE, 0, FALSE);
            WAIT(250);
            float sx = 0.5f, sy = 0.5f;
            bool ok = false;
            if (game::exists(v) && game::worldToScreen(game::coords(v), &sx, &sy) && !menuCoversPoint(sx, sy)) {
                const std::wstring outPath = vehDir() + util::toWide(ln) + L".bmp";
                ok = captureRegionBmp(sx, sy, 0.36f, 0.36f, kVehW, kVehH, outPath);
                if (ok) {
                    g_vehFiles[ln] = outPath;
                    g_texCache.erase("v:" + ln);
                    ++g_batchDone;
                }
            }
            if (!ok) {
                g_vehFailed.insert(ln);
                ++g_batchFail;
            }
            game::deleteEntity(v);
            if (++unsaved >= 10) {
                saveIndex();
                unsaved = 0;
            }
            WAIT(60);
        }
        saveIndex();
        g_batchRunning = false;
        g_batchCurrent.clear();
        util::notify(g_batchStop ? "Thumbnail generator stopped (%d captured, %d failed)"
                                 : "Thumbnail generator finished (%d captured, %d failed)",
                     g_batchDone, g_batchFail);
    });
    if (!posted) {
        g_batchRunning = false;
        g_batchCurrent.clear();
    }
}

}  // namespace

bool& showCards() { return g_showCards; }
bool& autoCapture() { return g_autoCapture; }

void load() {
    initOnce();
    util::Ini ini;
    ini.load(util::dataDir() + L"settings.ini");
    g_showCards = ini.geti("thumbs_show_cards", 1) != 0;
    g_autoCapture = ini.geti("thumbs_auto_capture", 1) != 0;
}

void save() {
    util::Ini ini;
    ini.load(util::dataDir() + L"settings.ini");
    ini.seti("thumbs_show_cards", g_showCards ? 1 : 0);
    ini.seti("thumbs_auto_capture", g_autoCapture ? 1 : 0);
    ini.save(util::dataDir() + L"settings.ini", nullptr);
}

void rescan() {
    initOnce();
    g_texCache.clear();
    g_texOrder.clear();
    scanDisk();
}

void setHoveredVehicle(const std::string& modelName, const std::string& displayName) {
    initOnce();
    const std::string ln = util::lower(modelName);
    g_hoverKind = HoverKind::Vehicle;
    g_hoverVehModel = ln;
    g_hoverClothId = 0;
    g_hoverKey = "v:" + ln;
    g_hoverTitle = displayName;
    g_hoverSub = modelName;
}

void setHoveredClothing(uint32_t itemId, const std::string& displayName, const std::string& catName) {
    initOnce();
    g_hoverKind = HoverKind::Clothing;
    g_hoverClothId = itemId;
    g_hoverVehModel.clear();
    g_hoverKey = "c:" + clothKeyStr(itemId);
    g_hoverTitle = displayName;
    g_hoverSub = catName;
}

void clearHover() {
    g_hoverKind = HoverKind::None;
    g_hoverKey.clear();
    g_hoverTitle.clear();
    g_hoverSub.clear();
    g_hoverClothId = 0;
    g_hoverVehModel.clear();
}

void onVehicleSpawned(const Vehicle& v, const std::string& modelName) {
    if (!g_autoCapture || !game::exists(v) || modelName.empty()) return;
    initOnce();
    const std::string ln = util::lower(modelName);
    if (g_vehFiles.count(ln) || g_vehFailed.count(ln)) return;
    if (g_capQueue.size() < 8)
        g_capQueue.push_back({true, v, ln, 0, util::now() + 1.0});
}

void onClothingApplied(const Ped& p, uint32_t itemId) {
    if (!g_autoCapture || !game::exists(p) || !itemId) return;
    initOnce();
    if (g_clothFiles.count(itemId) || g_clothFailed.count(itemId)) return;
    if (g_capQueue.size() < 8)
        g_capQueue.push_back({false, p, clothKeyStr(itemId), itemId, util::now() + 0.45});
}

void tick(double now) {
    initOnce();
    // Process at most one ready opportunistic capture per frame so gameplay never hitches.
    while (!g_capQueue.empty() && now >= g_capQueue.front().readyAt) {
        PendingCap c = g_capQueue.front();
        g_capQueue.pop_front();
        tryCaptureOne(c);
        break;
    }
    // Progressive background texture preload (at most 1 texture per frame when menu is open and idle).
    static auto vehIt = g_vehFiles.begin();
    if (ui::isOpen() && !jobs::busy() && g_texCache.size() < kMaxLoadedTex && !g_vehFiles.empty()) {
        if (vehIt == g_vehFiles.end()) vehIt = g_vehFiles.begin();
        for (int tries = 0; tries < 4 && vehIt != g_vehFiles.end(); ++tries, ++vehIt) {
            const std::string k = "v:" + vehIt->first;
            if (!g_texCache.count(k)) {
                getOrLoadTex(k, vehIt->second);
                ++vehIt;
                break;
            }
        }
    }
}

void drawPreviewCard() {
    if (!g_showCards || g_hoverKind == HoverKind::None || !ui::isOpen() || ui::hidden()) return;
    initOnce();

    int tex = -1;
    bool cached = false;
    bool failed = false;
    if (g_hoverKind == HoverKind::Vehicle) {
        auto it = g_vehFiles.find(g_hoverVehModel);
        if (it != g_vehFiles.end()) {
            cached = true;
            tex = getOrLoadTex(g_hoverKey, it->second);
        } else {
            failed = g_vehFailed.count(g_hoverVehModel) > 0;
        }
    } else if (g_hoverKind == HoverKind::Clothing) {
        auto it = g_clothFiles.find(g_hoverClothId);
        if (it != g_clothFiles.end()) {
            cached = true;
            tex = getOrLoadTex(g_hoverKey, it->second);
        } else {
            failed = g_clothFailed.count(g_hoverClothId) > 0;
        }
    }

    const float px = ui::settings.x + ui::settings.width + ui::PX(10);
    const float py = ui::settings.y;
    const bool isCloth = g_hoverKind == HoverKind::Clothing;
    const float imgW = ui::PX(isCloth ? 160.f : 224.f);
    const float imgH = ui::PY(isCloth ? 160.f : 126.f);
    const float pad = ui::PX(8);
    const float cardW = imgW + pad * 2.f;
    const float hdrH = ui::PY(24);
    const float ftrH = ui::PY(22);
    const float cardH = hdrH + imgH + ftrH + ui::PY(10);
    if (px + cardW > 0.99f) return;  // off-screen on far-right menu placement

    const uint32_t acc = ui::accent();
    ui::rect(px, py, cardW, cardH, 0x0B0814EA);
    ui::rect(px, py, cardW, ui::PY(2), acc);
    ui::text(g_hoverTitle, px + pad, py + hdrH * 0.5f, 0.014f, 0xFFFFFFFF, 0);

    const float ix = px + pad, iy = py + hdrH + ui::PY(2);
    ui::rect(ix, iy, imgW, imgH, 0x161224FF);
    if (tex >= 0) {
        drawImage(tex, ix, iy, imgW, imgH, 1.0f);
    } else {
        const char* msg = failed ? "Unavailable" : cached ? "Loading..." : "No cached image";
        ui::text(i18n::tr(msg), ix + imgW * 0.5f, iy + imgH * 0.5f - ui::PY(8), 0.013f, 0xB8B0D0FF, 1);
        if (!failed && !cached)
            ui::text(i18n::tr(isCloth ? "Wear/preview to capture" : "Spawn to capture"),
                     ix + imgW * 0.5f, iy + imgH * 0.5f + ui::PY(10), 0.011f, 0x807898FF, 1);
    }

    const float fy = iy + imgH + ftrH * 0.5f + ui::PY(4);
    const std::string status = g_batchRunning
        ? util::fmt("Gen %d/%d", g_batchDone + g_batchFail, g_batchTotal)
        : (tex >= 0 ? i18n::tr("Cached") : g_hoverSub);
    ui::text(status, px + pad, fy, 0.011f, 0xA8A0C0FF, 0);
}

int buildMenu() {
    int id = ui::create("Thumbnail Cache", "thumbs");
    ui::get(id).remember = false;
    ui::get(id).rebuild = [](ui::Menu& m) {
        initOnce();
        m.toggle("Show Preview Cards", &g_showCards, "Show cached vehicle and clothing thumbnail cards beside the menu.", [] { save(); })
            .toggle("Auto-Capture on Spawn/Wear", &g_autoCapture,
                    "Automatically capture a thumbnail when you spawn a vehicle or preview/wear clothing.", [] { save(); })
            .info("Vehicle Cache", "Cached vehicle thumbnails on disk.", [] {
                const size_t total = models::list(models::VEHICLES).size();
                return util::fmt("%zu / %zu (%zu failed)", g_vehFiles.size(), total, g_vehFailed.size());
            })
            .info("Wardrobe Cache", "Cached clothing thumbnails on disk.", [] {
                return util::fmt("%zu (%zu failed)", g_clothFiles.size(), g_clothFailed.size());
            })
            .info("Generator Status", "Background thumbnail generation progress.", [] {
                if (!g_batchRunning) return i18n::tr("Idle");
                return util::fmt("%s (%d/%d)", g_batchCurrent.c_str(), g_batchDone + g_batchFail, g_batchTotal);
            })
            .action(g_batchRunning ? "Stop Thumbnail Generator" : "Generate Missing Vehicle Thumbnails",
                    "Asynchronously spawn, frame, capture, and cache thumbnails for uncached vehicles.", [] {
                if (g_batchRunning) { g_batchStop = true; util::notify("Stopping thumbnail generator..."); }
                else startVehicleBatch();
                ui::refresh();
            })
            .action("Rescan Cache Folder", "Pick up any .bmp, .png, or .jpg files added to Kerosene\\cache\\.", [] {
                rescan();
                util::notify("Thumbnail cache rescanned: %zu vehicles, %zu wardrobe", g_vehFiles.size(), g_clothFiles.size());
                ui::refresh();
            })
            .action("Retry Failed Items", "Clear the failed-item list so skipped models can be tried again.", [] {
                g_vehFailed.clear();
                g_clothFailed.clear();
                saveIndex();
                util::notify("Cleared failed thumbnail list");
                ui::refresh();
            })
            .action("Clear Thumbnail Cache", "Delete cached .bmp thumbnails and reset the index.", [] {
                if (g_batchRunning) { util::notify("Stop the generator first"); return; }
#ifdef _WIN32
                for (const auto& [k, p] : g_vehFiles) DeleteFileW(p.c_str());
                for (const auto& [k, p] : g_clothFiles) DeleteFileW(p.c_str());
                DeleteFileW(indexPath().c_str());
#endif
                g_vehFailed.clear();
                g_clothFailed.clear();
                rescan();
                util::notify("Thumbnail cache cleared");
                ui::refresh();
            });
    };
    return id;
}

}  // namespace thumbs
