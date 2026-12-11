// Kerosene - Menu settings, diagnostics, about. Settings live in Kerosene\settings.ini.
//
// Translations (0.10.0): Settings > Language, by xuanwoa (github.com/xuanwoa, pull request #15).
#include "kerosene.h"

extern bool g_unloaded;  // main.cpp

namespace settingsm {
namespace {
std::wstring path() { return util::dataDir() + L"settings.ini"; }
int g_waiting = -1;  // the hotkey waiting for a key press (Settings > Hotkeys), or -1
int g_languageChoice = 0;

struct NativeCheck { const char* feature; const char* name; uint64_t id; };
// The natives each feature group stands on, checked with nativeExists in the running game.
const NativeCheck kChecks[] = {
    {"Spawner", "spawnVehicle (ViceHook)", 0},
    {"Spawner", "IS_MODEL_A_VEHICLE", 0xD21824F5CAB09D98ull},
    {"Spawner", "SET_PED_INTO_VEHICLE", 0x61E3F9C208A4F29Dull},
    {"Spawner", "DELETE_VEHICLE", 0x73B58F071DF56F62ull},
    {"Vehicle", "SET_VEHICLE_FIXED", 0x562E51A9867EED7Dull},
    {"Vehicle", "SET_VEHICLE_CHEAT_POWER_INCREASE", 0xAD41E5E73182066Bull},
    {"Vehicle", "MODIFY_VEHICLE_TOP_SPEED", 0x8B353295CA526C73ull},
    {"Vehicle", "GET_ENTITY_SPEED (speedometer)", 0x5ACC207E04945AEFull},
    {"Model", "SET_PLAYER_MODEL", 0x895CEAF912BFC7FFull},
    {"Model", "IS_MODEL_A_PED", 0x292E82253C0F6216ull},
    {"Story", "_CREATE_PERSISTENT_CHARACTER", 0x9A7C26AEB0891C98ull},
    {"NPC", "GET_PED_NEARBY_PEDS", 0x8173B594DC070A03ull},
    {"NPC", "GET_CLOSEST_PED", 0x58807E9B3CC54789ull},
    {"NPC", "GET_SCREEN_COORD_FROM_WORLD_COORD", 0x3374F13934AF2850ull},
    {"NPC", "TASK_COMBAT_PED", 0xF8453B7B0E991B7Bull},
    {"NPC", "TASK_FLEE_PED", 0x9202831602BAE8A5ull},
    {"NPC", "_GIVE_WEAPON_COLLECTION_TO_PED", 0x338DA2FB7665FB50ull},
    {"Weapons", "VI_GIVE_ITEM_TO_PED_ASYNC", 0xF6B90B9A3B4F8493ull},
    {"Weapons", "IS_PED_CARRYING_WEAPON (loadouts)", 0x2BD74AAD0D65E791ull},
    {"Weapons", "_REMOVE_PED_WEAPONS_OF_TYPE (loadouts)", 0xEA2BB98924C11E6Cull},
    {"Freecam", "CREATE_CAMERA", 0x15B993B9A8320786ull},
    {"Freecam", "RENDER_SCRIPT_CAMS", 0x1B6BD1B0CCD7EE98ull},
    {"World", "SET_TIME_SCALE", 0xAF7AB7A9697D509Full},
    {"World", "SET_WEATHER_TYPE", 0x01F6A4A5A6E8B0E5ull},
    {"World", "_SET_WEATHER_TYPE_FROZEN (Keep This Weather)", 0x247EEB5028B53208ull},
    {"World", "_GET_FORCED_WEATHER", 0x0A2C87B322A9F541ull},
    {"World", "CLEAR_AREA", 0x15882A4EC477D569ull},
};
}  // namespace

// settings.ini's name for a hotkey's pad combo: menu_key -> menu_pad.
static std::string padIniKey(ui::Hotkey h) {
    std::string k = ui::hotkeyIniKey(h);
    if (k.size() > 4 && k.compare(k.size() - 4, 4, "_key") == 0) k.resize(k.size() - 4);
    return k + "_pad";
}

// A pad combo picked for h (0.11.0): not one another mod uses, not one another hotkey has (the menu's automatic RB +
// d-pad left included: pick another for the menu first).
static void bindPad(ui::Hotkey h, int combo) {
    std::string who;
    const std::string name = ui::padComboName(combo);
    if (ui::reservedPad(combo, &who)) {
        util::notify("%s is %s: pick another pair", name.c_str(), who.c_str());
        return ui::refresh();
    }
    for (int j = 0; j < int(ui::Hotkey::Count); ++j) {
        if (j == int(h) || ui::padCombo(ui::Hotkey(j)) != combo) continue;
        util::notify("%s is already %s: change that one first", name.c_str(), ui::hotkeyLabel(ui::Hotkey(j)));
        return ui::refresh();
    }
    if (keybinds::padUsed(combo, &who)) {  // a key binding's (0.11.0)
        util::notify("%s: change that key binding first", who.c_str());
        return ui::refresh();
    }
    ui::settings.pads[int(h)] = combo;
    save();
    if (combo & (0x0001 | 0x0002 | 0x0004 | 0x0008 | 0x1000 | 0x2000)) {
        if (h == ui::Hotkey::Menu)
            util::notify("%s: %s on a pad", ui::hotkeyLabel(h), name.c_str());
        else  // a combo with a button the open menu moves with: it runs with the menu closed
            util::notify("%s: %s on a pad (with the menu closed)", ui::hotkeyLabel(h), name.c_str());
    } else {
        util::notify("%s: %s on a pad", ui::hotkeyLabel(h), name.c_str());
    }
    ui::refresh();
}

// Reload Plugins (0.11.0): its key is ViceHook's own (Insert unless changed; ViceHook.ini), changed through ViceHook 0.3.3's
// setHookKey. Asked for on Discord: OptiScaler's overlay is on Insert too, so opening it reloaded every plugin.
static void rebindReload(int vk) {
    const ui::Hotkey h = ui::Hotkey::ReloadPlugins;
    const int now = ui::vhKey(1);
    if (!ui::vhKeysChangeable()) {
        util::notify("This ViceHook.dll keeps Insert for Reload Plugins: install Kerosene 0.11.0's ViceHook.dll (update.bat)");
        return ui::refresh();
    }
    if (vk == ui::kCaptureClear) vk = 0;  // Esc: no key
    if (vk == now) {
        util::notify("%s unchanged", ui::hotkeyLabel(h));
        return ui::refresh();
    }
    std::string who;
    if (vk) {
        if (ui::reservedKey(vk, &who)) {
            util::notify("%s is %s: pick another key", ui::keyName(vk).c_str(), who.c_str());
            return ui::refresh();
        }
        for (int j = 0; j < int(ui::Hotkey::Count); ++j) {
            if (j == int(h) || ui::hotkey(ui::Hotkey(j)) != vk) continue;
            if (ui::settings.keys[j] > 0) {  // picked: change that one first; automatic: it moves to a spare key
                util::notify("%s is already %s: change that one first", ui::keyName(vk).c_str(), ui::hotkeyLabel(ui::Hotkey(j)));
                return ui::refresh();
            }
        }
        if (keybinds::keyUsed(vk, -1, &who)) {
            util::notify("%s: change that key binding first", who.c_str());
            return ui::refresh();
        }
    }
    if (!ui::vhSetKey(1, vk)) {
        util::notify("ViceHook didn't take %s for Reload Plugins", vk ? ui::keyName(vk).c_str() : "no key");
        return ui::refresh();
    }
    util::log("hotkeys: ViceHook's plugin reload: %s -> %s", now ? ui::keyName(now).c_str() : "none",
              vk ? ui::keyName(vk).c_str() : "none");
    if (vk)
        util::notify("%s: %s (kept in ViceHook.ini)", ui::hotkeyLabel(h), ui::keyName(vk).c_str());
    else
        util::notify("%s: no key (the console's reload command and a pad combo still work)", ui::hotkeyLabel(h));
    ui::refresh();
}

// Press a hotkey's row, then the new key, or hold two pad buttons together (0.11.0). Esc: no key (the menu's goes back
// to automatic); Backspace, - or B alone: cancelled. Two hotkeys can't share a key or a combo, nor a hotkey and a key
// binding. Also for the pages of the features a hotkey runs (Vehicle > Auto Drive, Vehicle Jump). From akarakalp's #92
// (0.11.0).
void rebindHotkey(ui::Hotkey h) {
    g_waiting = int(h);
    ui::refresh();
    ui::captureKey([h](int vk) {
        g_waiting = -1;
        if (!vk) {
            util::notify("%s unchanged", ui::hotkeyLabel(h));
            return ui::refresh();
        }
        if (vk & ui::kPadCaptured) return bindPad(h, vk & 0xFFFF);
        if (h == ui::Hotkey::ReloadPlugins) return rebindReload(vk);
        if (vk == ui::kCaptureClear) {  // Esc: no key; the menu can't be without one, so its goes back to automatic
            ui::settings.keys[int(h)] = h == ui::Hotkey::Menu ? 0 : -1;
            save();
            if (h == ui::Hotkey::Menu)
                util::notify("%s: back to %s (the menu always has a key)", ui::hotkeyLabel(h), ui::keyName(ui::hotkey(h)).c_str());
            else
                util::notify("%s: no key", ui::hotkeyLabel(h));
            return ui::refresh();
        }
        std::string who;
        if (ui::reservedKey(vk, &who)) {
            util::notify("%s is %s: pick another key", ui::keyName(vk).c_str(), who.c_str());
            return ui::refresh();
        }
        if (keybinds::keyUsed(vk, -1, &who)) {  // a key binding's, with or without Ctrl / Alt / Shift (0.11.0)
            util::notify("%s: change that key binding first", who.c_str());
            return ui::refresh();
        }
        // A key you picked for another hotkey: change that one first. One an automatic hotkey has: that one moves to a
        // spare key.
        int moved = -1;
        for (int j = 0; j < int(ui::Hotkey::Count); ++j) {
            if (j == int(h) || ui::hotkey(ui::Hotkey(j)) != vk) continue;
            if (ui::settings.keys[j] > 0) {
                util::notify("%s is already %s: change that one first", ui::keyName(vk).c_str(), ui::hotkeyLabel(ui::Hotkey(j)));
                return ui::refresh();
            }
            moved = j;
        }
        ui::settings.keys[int(h)] = vk;
        save();
        if (moved >= 0)
            util::notify("%s: %s (%s moves to %s)", ui::hotkeyLabel(h), ui::keyName(vk).c_str(),
                         ui::hotkeyLabel(ui::Hotkey(moved)), ui::keyName(ui::hotkey(ui::Hotkey(moved))).c_str());
        else
            util::notify("%s: %s", ui::hotkeyLabel(h), ui::keyName(vk).c_str());
        ui::refresh();
    });
}

// Its key and its pad combo, short enough for the row: "F11", "F4 (auto) / RB+Left", "- / LB+Down", "-".
std::string hotkeyValue(ui::Hotkey h) {
    if (g_waiting == int(h) && ui::capturingKey())
        return i18n::tr(ui::captureLonePad() ? "Hold one, press another" : "Key or 2 pad buttons...");
    const std::string name = ui::keyName(ui::hotkey(h));
    const bool own = ui::settings.keys[int(h)] > 0 || h == ui::Hotkey::ReloadPlugins;  // ViceHook's key isn't "auto"
    std::string out = name.empty() ? std::string("-") : own ? name : util::fmt("%s (auto)", name.c_str());
    const int combo = ui::padCombo(h);
    if (combo) {
        std::string pad = ui::padComboName(combo);
        for (size_t at; (at = pad.find(" + ")) != std::string::npos;) pad.replace(at, 3, "+");
        out += " / " + pad;
    }
    return out;
}

// Right on a hotkey's row: its key back to automatic (none for the hotkeys without one), and no pad combo (the menu's
// back to RB + d-pad left).
void clearHotkey(ui::Hotkey h) {
    if (h == ui::Hotkey::ReloadPlugins && ui::vhKeysChangeable() && ui::vhKey(1) != VK_INSERT) {
        // ViceHook's key back to Insert, unless a hotkey or a key binding has Insert now.
        std::string who;
        bool taken = keybinds::keyUsed(VK_INSERT, -1, &who);
        for (int j = 0; j < int(ui::Hotkey::Count) && !taken; ++j)
            if (j != int(h) && ui::hotkey(ui::Hotkey(j)) == VK_INSERT)
                taken = true, who = util::fmt("Insert is the %s hotkey", ui::hotkeyLabel(ui::Hotkey(j)));
        if (taken)
            util::notify("%s: Reload Plugins keeps its key", who.c_str());
        else
            ui::vhSetKey(1, VK_INSERT);
    }
    ui::settings.keys[int(h)] = 0;
    ui::settings.pads[int(h)] = 0;
    save();
    const std::string v = hotkeyValue(h);
    util::notify("%s cleared: %s", ui::hotkeyLabel(h), v == "-" ? i18n::tr("no key").c_str() : v.c_str());
    ui::refresh();
}

// A key or a pad combo a hotkey has (ViceHook's reload key too, as Reload Plugins): who names it. For Key Bindings
// (0.11.0). ViceHook's console key and the emulator's keys are ui::reservedKey's.
bool hotkeyUses(int vk, std::string* who) {
    if (vk <= 0) return false;
    for (int j = 0; j < int(ui::Hotkey::Count); ++j)
        if (ui::hotkey(ui::Hotkey(j)) == vk) {
            if (who) *who = util::fmt("%s is the %s hotkey", ui::keyName(vk).c_str(), ui::hotkeyLabel(ui::Hotkey(j)));
            return true;
        }
    return false;
}
bool hotkeyUsesPad(int combo, std::string* who) {
    std::string w;
    if (ui::reservedPad(combo, &w)) {
        if (who) *who = util::fmt("%s is %s", ui::padComboName(combo).c_str(), w.c_str());
        return true;
    }
    for (int j = 0; j < int(ui::Hotkey::Count); ++j)
        if (ui::padCombo(ui::Hotkey(j)) == combo) {
            if (who) *who = util::fmt("%s is the %s hotkey", ui::padComboName(combo).c_str(), ui::hotkeyLabel(ui::Hotkey(j)));
            return true;
        }
    return false;
}

void load() {
    util::Ini ini;
    ini.load(path());
    i18n::setLanguage(ini.get("language", "en-US"));
    ui::Settings& s = ui::settings;
    s.language = i18n::language();
    s.x = std::max(0.f, std::min(0.75f, ini.getf("menu_x", s.x)));
    s.y = std::max(0.f, std::min(0.40f, ini.getf("menu_y", s.y)));
    s.width = std::max(0.20f, std::min(0.34f, ini.getf("menu_width", s.width)));
    ui::reloadThemes();
    s.accent = std::max(0, std::min(ui::themeCount() - 1, ini.geti("accent", s.accent)));
    if (int t = ui::themeByFile(ini.get("theme_file")); t >= 0) s.accent = t;  // custom themes are kept by file name
    // The 2026 holiday edition starts in the Christmas theme once; a theme picked after that is kept.
    if (!ini.geti("holiday_2026", 0)) s.accent = ui::kChristmasAccent;
    s.showLogo = ini.geti("show_logo", s.showLogo) != 0;
    s.snow = ini.geti("snow", s.snow) != 0;
    s.showHints = ini.geti("show_hints", s.showHints) != 0;
    s.pricedown = ini.geti("pricedown_headings", s.pricedown) != 0;
    s.animations = ini.geti("animations", s.animations) != 0;
    s.wrapNav = ini.geti("wrap_nav", s.wrapNav) != 0;
    s.navSpeed = std::max(0, std::min(2, ini.geti("nav_speed", s.navSpeed)));
    s.perfOverlay = ini.geti("perf_overlay", s.perfOverlay) != 0;
    wardrobe::hoverPreviewEnabled() = ini.geti("wardrobe_hover_preview", wardrobe::hoverPreviewEnabled() ? 1 : 0) != 0;
    s.textNudge = std::max(-0.3f, std::min(0.3f, ini.getf("text_nudge", s.textNudge)));
    s.experimental = ini.geti("experimental", s.experimental) != 0;
    s.newTags = ini.geti("new_tags", s.newTags) != 0;
    updates::enabled() = ini.geti("update_check", 1) != 0;
    ui::setSeenNewList(ini.get("new_seen"));
    for (int i = 0; i < int(ui::Hotkey::Count); ++i) {
        const ui::Hotkey h = ui::Hotkey(i);
        if (h == ui::Hotkey::ReloadPlugins) continue;  // ViceHook's key, kept in ViceHook.ini
        const std::string v = util::lower(util::trim(ini.get(ui::hotkeyIniKey(h), "auto")));
        if (v == "none" && h != ui::Hotkey::Menu) {  // 0.11.0: no key (Esc on its row); the menu always has one
            s.keys[i] = -1;
            continue;
        }
        s.keys[i] = (v.empty() || v == "auto") ? 0 : ui::keyFromName(v);
        if (!s.keys[i] && !v.empty() && v != "auto")
            util::log("settings: %s = %s is not a key Kerosene can use; using %s", ui::hotkeyIniKey(h), v.c_str(),
                      ui::keyName(ui::autoHotkey(h)).c_str());
    }
    for (int i = 0; i < int(ui::Hotkey::Count); ++i) {  // pad combos (0.11.0): two buttons, RB+Left; none / auto: 0
        const ui::Hotkey h = ui::Hotkey(i);
        const std::string v = util::lower(util::trim(ini.get(padIniKey(h).c_str(), "none")));
        s.pads[i] = (v.empty() || v == "none" || v == "auto") ? 0 : ui::padComboFromName(v);
        if (s.pads[i] && ui::reservedPad(s.pads[i], nullptr)) s.pads[i] = 0;
        if (!s.pads[i] && !v.empty() && v != "none" && v != "auto")
            util::log("settings: %s = %s is not two pad buttons Kerosene knows; none", padIniKey(h).c_str(), v.c_str());
    }
    for (int i = 0; i < int(ui::Hotkey::Count); ++i)  // two hotkeys on one combo (an edited file): the later one gives way
        for (int j = 0; j < i; ++j)
            if (s.pads[i] && ui::padCombo(ui::Hotkey(j)) == s.pads[i]) {
                util::log("settings: %s = %s is %s's too; none", padIniKey(ui::Hotkey(i)).c_str(),
                          ui::padComboName(s.pads[i], true).c_str(), ui::hotkeyLabel(ui::Hotkey(j)));
                s.pads[i] = 0;
            }
    // A key the emulator uses would do both (F7 is larp's first-person view since larp 4.3: issue #5): back to
    // automatic, said once. After every key is read, so the key named is the one in effect.
    for (int i = 0; i < int(ui::Hotkey::Count); ++i) {
        const ui::Hotkey h = ui::Hotkey(i);
        std::string who;
        if (s.keys[i] <= 0 || !ui::reservedKey(s.keys[i], &who)) continue;
        const std::string was = ui::keyName(s.keys[i]);
        s.keys[i] = 0;
        util::log("settings: %s = %s is %s; using %s instead", ui::hotkeyIniKey(h), was.c_str(), who.c_str(),
                  ui::keyName(ui::hotkey(h)).c_str());
        util::toast("%s: %s is %s, so it's %s now", ui::hotkeyLabel(h), was.c_str(), who.c_str(), ui::keyName(ui::hotkey(h)).c_str());
    }
    addons::readSettings(ini);
    // Clean recording mode always starts off, so a fresh game never hides the menu's notifications.
}

void save() {
    util::Ini ini;
    ini.load(path());  // keep keys other modules store here (freecam_cam_hash)
    const ui::Settings& s = ui::settings;
    ini.setf("menu_x", s.x);
    ini.setf("menu_y", s.y);
    ini.setf("menu_width", s.width);
    ini.seti("accent", s.accent);
    ini.set("theme_file", ui::themeFile(s.accent));
    ini.seti("holiday_2026", 1);
    ini.seti("show_logo", s.showLogo);
    ini.seti("snow", s.snow);
    ini.seti("show_hints", s.showHints);
    ini.seti("pricedown_headings", s.pricedown);
    ini.seti("animations", s.animations);
    ini.seti("wrap_nav", s.wrapNav);
    ini.seti("nav_speed", s.navSpeed);
    ini.seti("perf_overlay", s.perfOverlay);
    ini.seti("wardrobe_hover_preview", wardrobe::hoverPreviewEnabled() ? 1 : 0);
    ini.set("language", s.language.empty() ? "en-US" : s.language);
    ini.setf("text_nudge", s.textNudge);
    ini.seti("experimental", s.experimental);
    ini.seti("new_tags", s.newTags);
    ini.seti("update_check", updates::enabled());
    ini.set("new_seen", ui::seenNewList());
    for (int i = 0; i < int(ui::Hotkey::Count); ++i) {
        if (i != int(ui::Hotkey::ReloadPlugins))  // ViceHook keeps that key (ViceHook.ini [keys] reload_key)
            ini.set(ui::hotkeyIniKey(ui::Hotkey(i)), s.keys[i] > 0 ? ui::keyName(s.keys[i]) : std::string(s.keys[i] < 0 ? "none" : "auto"));
        ini.set(padIniKey(ui::Hotkey(i)).c_str(), s.pads[i] ? ui::padComboName(s.pads[i], true) : std::string(i ? "none" : "auto"));
    }
    addons::writeSettings(ini);
    ini.save(path(), "# Kerosene settings (written by the menu; safe to edit while the game is closed)\n"
                     "# Hotkeys (menu_key, clean_key, ghost_key, noclip_key, first_person_key, waypoint_key, undo_teleport_key,\n"
                     "# auto_drive_key, vehicle_jump_key, restore_character_key): F1-F12, B-Z (not W/A/S/D), 0-9, Home, End,\n"
                     "# Page Up, Page Down, Delete, Insert (once ViceHook's plugin reload has another key), Num 9, Num *, Num /,\n"
                     "# Num -, Num +, Num ., Scroll Lock, Pause, ; ' , . / [ ] =, none (no key; not for menu_key),\n"
                     "# or auto (F7/F8/F9/F11/F5; F6/F10/F9/F11/F5 under darner;\n"
                     "# F4/F3/F1/F11/F12 under larp; F5/F8/Home/F11/F12 under Nerr; F4/F2/Home/F11/End under MiniXS;\n"
                     "# F4/F3/F2/F11/F12 under Vodka). Not the emulator's own keys: darner F1-F3/F7/F8, larp F2/F5-F10,\n"
                     "# Nerr F1-F4/F6/F7/F9/F10, MiniXS F1/F3/F5-F8/F10/F12, Vodka F5-F10.\n"
                     "# Pad combos (menu_pad, clean_pad, ...: two buttons held together): two of A B X Y LB RB LT RT LS RS\n"
                     "# View Menu Up Down Left Right, as RB+Left; none (menu_pad: auto, RB+Left). Not RB+Right (ViceMenu's).\n"
                     "# Reload Plugins: its key is ViceHook's own (ViceHook.ini beside ViceHook.dll: [keys] reload_key=Insert, or\n"
                     "# none); reload_plugins_pad is Kerosene's.\n"
                     "# Key Bindings: keybind.N=<[Ctrl+][Alt+][Shift+]key, or none>|<pad combo, or none>|<when: 0 always, 1 on\n"
                     "# foot, 2 in a vehicle>|<keep from game: 0/1>|<page>|<row> (the page and row by their English names).\n");
}

int buildMenu() {
    // 0.11.0: Settings (was Menu Settings): what's changed often on its page, the menu's look on Appearance, and what's
    // rarely needed on Advanced (addon settings, diagnostics, reloading, unloading). Clean Recording Mode moved to
    // Creator & Freecam.
    int id = ui::create("Settings", "menu_settings");
    ui::get(id).remember = false;  // saved by settingsm::save itself
    const int appearanceM = ui::create("Appearance", "menu_appearance");
    const int advancedM = ui::create("Advanced", "menu_advanced");
    ui::get(appearanceM).remember = false;
    ui::get(advancedM).remember = false;
    int diag = ui::create("Diagnostics", "diagnostics");
    int dev = ui::create("Developer & Debug", "developer");
    int thumbsM = thumbs::buildMenu();
    int about = ui::create("About", "about");
    int keysM = ui::create("Hotkeys", "hotkeys");
    const int bindM = keybinds::buildMenu();  // Key Bindings (0.11.0, Gamen0ut's #109)
    std::vector<std::string> accents = ui::themeNames();
    ui::Settings& s = ui::settings;
    g_languageChoice = i18n::languageIndex(s.language);
    auto persist = [] { save(); };

    ui::get(appearanceM)
        .real("Position X", &s.x, 0.0f, 0.75f, 0.005f, "%.3f", "Horizontal position (0 = left edge). Saved automatically.", persist)
        .real("Position Y", &s.y, 0.0f, 0.40f, 0.005f, "%.3f", "Vertical position (0 = top edge).", persist)
        .real("Menu Width", &s.width, 0.20f, 0.34f, 0.005f, "%.3f", "Width as a fraction of the screen.", persist)
        .list("Accent Color", &s.accent, accents, "Neon accent for the selection bar, sliders and gradients. "
              "Christmas (Limited) adds a holiday banner (falling snow, string lights, holly and icicles) and a "
              "candy-cane title bar. Custom themes: drop a .ini file in Kerosene\\themes and it's "
              "listed here (see themes\\README.txt). A theme file you're editing is re-read as soon as you save it.", persist)
        .action("Reload Themes", "Re-scan Kerosene\\themes for theme files (also done every time the menu opens).", [] {
            int n = ui::reloadThemes();
            util::notify("%d custom theme%s found", n, i18n::plural(n));
        })
        .toggle("Show Logo Banner", &s.showLogo, "The Kerosene banner (Kerosene\\banner.png) in the header, or the drawn wordmark.", persist)
        .toggle("Snow", &s.snow, "The banner's snow, twinkling lights and stars on the Christmas "
                                 "theme (falling snow on custom themes with snow=1). Off: nothing moves (the lights "
                                 "stay lit), so the menu is completely still while you aren't moving through it.", persist)
        .toggle("Footer Key Hints", &s.showHints, "Show the controls under the menu.", persist)
        .toggle("Pricedown Headings", &s.pricedown, "Page titles in the GTA Pricedown font. Off: the overlay's Segoe UI.", persist)
        .toggle("Menu Animations", &s.animations, "Fade and highlight slide animations. Off: instant menu response.", persist)
        .toggle("Wrap Navigation", &s.wrapNav, "Wrap from the bottom of a list back to the top (and vice versa).", persist)
        .list("Navigation Speed", &s.navSpeed, {"Normal", "Fast", "Instant"}, "How quickly held Up/Down/Left/Right keys repeat.", persist)
        .toggle("Performance Overlay", &s.perfOverlay, "Show a compact FPS, frame-time and worker status box in the top-right corner.", persist)
        .real("Text Vertical Nudge", &s.textNudge, -0.30f, 0.30f, 0.02f, "%+.2f", "Raise or lower text inside its rows if it sits off-centre on your setup.", persist)
        .action("Reset UI", "Default position, size and colours.", [] {
            ui::Settings keep = ui::settings;
            ui::settings = ui::Settings{};
            ui::settings.experimental = keep.experimental;
            for (int i = 0; i < int(ui::Hotkey::Count); ++i) {  // Hotkeys has its own reset: keys and pad combos stay
                ui::settings.keys[i] = keep.keys[i];
                ui::settings.pads[i] = keep.pads[i];
            }
            ui::settings.newTags = keep.newTags;
            save();
            util::notify("Menu UI reset");
        });
    ui::get(advancedM)
        .toggle("Check for Updates", &updates::enabled(), "A few seconds after the game starts, Kerosene asks git.kerosene.gg "
                "(or GitHub) for the latest release: up to date, the version in the banner turns green; an update is out, it "
                "turns red and a notification says which. Only the release's version number is read; nothing is downloaded "
                "or sent.", [] {
            save();
            if (updates::enabled()) updates::checkNow();
        })
        .markNew("0.11.0")
        .action("Latest Release", "The latest release, as git.kerosene.gg or GitHub said at this start. Press to check "
                "again.", [] {
            if (!updates::enabled()) return util::notify("Check for Updates is off");
            updates::checkNow();
            util::notify("Checking for updates...");
        })
        .val([] { return updates::status(); })
        .link("Addon Settings", addons::settingsMenu(), "Switch addons on and off, rescan for new ones, their limits.")
        .link("Diagnostics", diag, "What this game build supports, checked live.")
        .link("Developer & Debug", dev, "Live performance metrics, runtime state, player/interior info and recent diagnostic logs.")
        .link("Thumbnail Cache", thumbsM, "Automatic vehicle & clothing thumbnail generation, disk cache status, and preview cards.")
        .action("Reload Data Files", "Re-read vehicles.txt, peds.txt, bookmarks.txt and locations.txt from the Kerosene folder.", [] {
            models::load();
            bookmarks::load();
            locations::load();
            util::notify("Data files reloaded");
            addons::event(KEROSENE_EVENT_DATA_RELOADED);
        })
        .action("Unload Kerosene", "Turns everything off and ignores the menu key until the game restarts (or ViceHook's Insert reload).", [] {
            freecam::ghost(false);
            freecam::setActive(false);
            noclip::off();
            firstperson::off();
            player::reset();
            world::reset();
            visuals::reset();
            npc::reset();
            vautodrive::reset();
            bodyshape::off();
            addons::shutdown();
            ui::close();
            g_unloaded = true;
            util::notify("Kerosene unloaded");
        });
    ui::get(id)
        .link("Appearance", appearanceM, "Position, size, colours and themes, the banner, snow, key hints, the heading font.")
        .list("Language", &g_languageChoice, i18n::languages(), "Saved to settings.ini; reload the plugin for the new language to take effect.", [] {
            ui::settings.language = i18n::languageCode(g_languageChoice);
            save();
            util::notify("Language saved: %s. Reload Kerosene to apply it.", ui::settings.language.c_str());
        })
        .link("Hotkeys", keysM, "The keys and pad combos for the menu, clean recording, Ghost Observer, Noclip, First Person, "
              "the teleports, Auto Drive, Vehicle Jump and ViceHook's Reload Plugins. Press one, then the new key or two pad "
              "buttons.")
        .link("Key Bindings", bindM, "Any key, a combination such as Alt+E, or two pad buttons run any row of the menu with "
              "the menu closed: Speed Boost, God Mode, a list's next option, a page to open. Add Binding, go to the row, "
              "press Enter, then the key.")
        .markNew("0.11.0")
        .toggle("Remember Options", &remember::enabled(),
                "On by default: every switch, number and list you set comes back at the next game start, a few "
                "seconds after you're in control (kept in settings.ini). Noclip, the freecam, the freezes, Riot "
                "Mode, Keep Area Clear, the clock and game speed always start as usual, and your game's own progress "
                "is never set back. Off: nothing comes back.",
                [] {
                    remember::setEnabled(remember::enabled());
                    util::notify(remember::enabled() ? "Remember Options on: what you have set comes back next time"
                                                     : "Remember Options off: your options start as usual next time");
                })
        .markNew("0.11.0")
        .action("Forget Remembered Options", "Clears every remembered option from settings.ini. What's on now stays on "
                "until you close the game; with Remember Options on, only what you change from here is remembered.", [] {
            remember::forget();
            util::notify("Remembered options forgotten");
        })
        .val([] { return util::fmt("%d", remember::count()); })
        .toggle("NEW Tags", &s.newTags, "A small NEW tag after what's new in this version, until you've seen it (rest on it for a "
                "moment, or use it); a dot on the pages that lead to something new. Each version's tags go by themselves at the "
                "next update.", persist)
        .markNew("0.11.0")
        .action("Mark All as Seen", "Takes every NEW tag of this version away at once.", [] {
            ui::markAllNewSeen();
            save();
            util::notify("Every NEW tag marked as seen");
        })
        .val([] { const int n = ui::unseenNewCount(); return n ? util::fmt("%d", n) : std::string(); })
        .toggle("Experimental Options", &s.experimental,
                "EXP options are built on natives whose GTA VI arguments aren't confirmed in game yet. Off: they're locked.", persist)
        .action("Turn Everything Off", "Switch off every Kerosene effect: player, world, visuals, NPC, freecam, noclip.", [] {
            freecam::ghost(false);
            freecam::setActive(false);
            noclip::off();
            firstperson::off();
            player::reset();
            world::reset();
            visuals::reset();
            npc::reset();
            vautodrive::reset();
            util::notify("All Kerosene effects off");
            addons::event(KEROSENE_EVENT_EFFECTS_OFF);
        })
        .link("Advanced", advancedM, "Addon settings, diagnostics, reloading the data files, unloading Kerosene.")
        .link("About", about, "Version, credits and licences.");

    // Hotkeys: press a row, then the new key (Esc: no key; Backspace cancels). Two hotkeys can't share a key.
    ui::get(keysM).newInside = "0.11.0";  // six new hotkeys: the dot on its link before it's first built
    ui::get(keysM).rebuild = [](ui::Menu& m) {
        for (int i = 0; i < int(ui::Hotkey::Count); ++i) {
            const ui::Hotkey h = ui::Hotkey(i);
            if (h == ui::Hotkey::ReloadPlugins) {  // ViceHook's own key (0.11.0)
                m.action(ui::hotkeyLabel(h),
                         "ViceHook's key that unloads every plugin and loads them again (Insert until you change it; kept "
                         "in ViceHook.ini beside ViceHook.dll). Press this, then the new key; Esc: no key at all (for "
                         "OptiScaler, whose overlay is on Insert too). On a pad: hold one button and press another. Right: "
                         "back to Insert, no pad combo. Needs Kerosene 0.11.0's ViceHook.dll.",
                         [h] { rebindHotkey(h); })
                    .val([h] { return hotkeyValue(h); })
                    .right([h] { clearHotkey(h); }, "Back to Insert")
                    .markNew("0.11.0");
                continue;
            }
            m.action(ui::hotkeyLabel(h),
                     "Press this, then the key you want: F1-F12, a letter (not W, A, S or D) or a digit (it reaches "
                     "the game too), Home, End, Page Up/Down, Delete, numpad 9 * / - + ., Scroll Lock, Pause or ; ' "
                     ", . / [ ] =, or Insert once ViceHook's reload has another key. Esc: no key (the menu's goes back "
                     "to automatic); Backspace cancels. On a pad: hold one button and press another (B alone cancels). "
                     "Right: back to automatic, no pad combo.",
                     [h] { rebindHotkey(h); })
                .val([h] { return hotkeyValue(h); })
                .right([h] { clearHotkey(h); }, "Clear Hotkey");
            if (h == ui::Hotkey::Waypoint || h == ui::Hotkey::UndoTeleport || h == ui::Hotkey::AutoDrive ||
                h == ui::Hotkey::VehicleJump || h == ui::Hotkey::RestoreCharacter)
                m.markNew("0.11.0");
        }
        m.action("Reset Hotkeys", "Back to the automatic keys for the menu, clean recording, Ghost Observer, Noclip "
                 "and First Person: VIctory F7 F8 F9 F11 F5, darner F6 F10 F9 F11 F5, larp F4 F3 F1 F11 F12, Nerr F5 "
                 "F8 Home F11 F12, MiniXS F4 F2 Home F11 End, Vodka F4 F3 F2 F11 F12. The other hotkeys have none, and "
                 "every pad combo but the menu's goes. Reload Plugins keeps its key (ViceHook's).", [] {
                for (int& k : ui::settings.keys) k = 0;
                for (int& k : ui::settings.pads) k = 0;
                save();
                util::notify("Hotkeys reset: %s / %s / %s / %s / %s", ui::keyName(ui::hotkey(ui::Hotkey::Menu)).c_str(),
                             ui::keyName(ui::hotkey(ui::Hotkey::CleanMode)).c_str(), ui::keyName(ui::hotkey(ui::Hotkey::Ghost)).c_str(),
                             ui::keyName(ui::hotkey(ui::Hotkey::Noclip)).c_str(), ui::keyName(ui::hotkey(ui::Hotkey::FirstPerson)).c_str());
                ui::refresh();
            })
            .info("Pad", "Every hotkey can have a pad combo: on its row, hold one pad button and press another (Xbox, PlayStation "
                  "and Switch pads, under every emulator). The menu's is RB + d-pad left until you pick another; Reset "
                  "Hotkeys puts it back.",
                  [] { return ui::padComboName(ui::padCombo(ui::Hotkey::Menu)); })
            .markNew("0.11.0")
            .info("Emulator", "The automatic keys depend on it, and the keys an emulator uses itself can't be "
                  "hotkeys: darner F1-F3, F7 and F8; larp F5-F10 (GIMZZY's build F2 too); Nerr F1-F4, F6, F7, F9 and "
                  "F10; MiniXS F1, F3, F5-F8, F10 and F12; Vodka F5-F10.",
                  [] { return std::string(ui::layerName()); });
    };

    ui::get(diag).rebuild = [](ui::Menu& m) {
        m.info("Kerosene", "Plugin version.", [] { return std::string("v" KEROSENE_VERSION_STRING); })
            .info("Game Build", "Kerosene was built and checked against " KEROSENE_GAME_BUILD_STR ".", [] {
                uint32_t v = getGameVersion();
                return v == KEROSENE_GAME_BUILD ? std::string(KEROSENE_GAME_BUILD_STR " (OK)") : util::fmt("%u (untested)", v);
            })
            .info("ViceHook", "Hook version.", [] {
                uint32_t v = getHookVersion();
                return util::fmt("%u.%u.%u", (v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF);
            })
            .info("One Copy Check", "Only one copy of Kerosene runs a game: any other copy in the mods folder waits (or, if it's older "
                  "than 0.9.1, is stopped and named in a notification), so nothing happens twice.", [] { return instance::status(); })
            .info("Vehicle Models", "Accepted by the game / checked / listed.", [] {
                return util::fmt("%d / %d / %zu", models::accepted(models::VEHICLES), models::checked(models::VEHICLES), models::list(models::VEHICLES).size());
            })
            .info("Ped Models", "Accepted by the game / checked / listed.", [] {
                return util::fmt("%d / %d / %zu", models::accepted(models::PEDS), models::checked(models::PEDS), models::list(models::PEDS).size());
            })
            .info("Camera Rotation Units", "Learned in game from the gameplay camera.", [] { return i18n::tr(game::rotIsDegrees() ? "degrees" : "radians"); })
            .info("Background Job", "", [] { return jobs::busy() ? i18n::tr(jobs::current()) : i18n::tr("idle"); })
            .info("Weapon Carry Classes", "Loadouts sort weapons into long guns, handguns and melee by the class the game itself reads "
                  "(game build 1.0.2.1). Without it they go by weapon group.", [] {
                std::string why;
                return carry::supported(&why) ? i18n::tr("read from the game") : util::fmt("by weapon group (%s)", i18n::tr(why).c_str());
            });
        for (const NativeCheck& c : kChecks) {
            bool ok = c.id == 0 || game::nativeOk(c.id);
            m.info(util::fmt("%s: %s", c.feature, c.name), ok ? "Bound in this game build." : "NOT found in this game build: the feature can't work.",
                   [ok] { return i18n::tr(ok ? "bound" : "MISSING"); });
            if (!ok) m.na();
        }
    };

    ui::get(dev).rebuild = [persist](ui::Menu& m) {
        m.toggle("Performance Overlay", &ui::settings.perfOverlay, "Show compact FPS and frame-time overlay in the top-right corner.", persist)
            .info("FPS / Frame Time", "Smoothed frame rate and frame delta.", [] {
                const ui::PerfStats& p = ui::perfStats();
                return util::fmt("%.0f FPS (%.2f ms)", p.fps, p.frameMs);
            })
            .info("UI Tick / Draw", "Time spent in Kerosene UI update and menu rendering.", [] {
                const ui::PerfStats& p = ui::perfStats();
                return util::fmt("%.2f / %.2f ms", p.uiMs, p.drawMs);
            })
            .info("Worker Fiber", "Background job queue state.", [] {
                return jobs::busy() ? util::fmt("%s (%zu queued)", jobs::current(), jobs::queued()) : std::string("idle");
            })
            .info("Emulator / Session", "Detected host layer and current game session ID.", [] {
                return util::fmt("%s (%s)", ui::layerName(), util::gameSessionId().c_str());
            })
            .info("Player Ped", "Current player ped handle and model key.", [] {
                const Ped me = game::me();
                if (!game::exists(me)) return std::string("none");
                return util::fmt("0x%016llX (%s)", (unsigned long long)game::modelOf(me), peds::nameOf(game::modelOf(me)).c_str());
            })
            .info("Position / Interior", "Current world coordinates and interior handle (0 = outdoors).", [] {
                const Ped me = game::me();
                if (!game::exists(me)) return std::string("-");
                const Vector3 c = game::coords(me);
                const int intr = INTERIOR::GET_INTERIOR_FROM_ENTITY(me);
                return util::fmt("%.1f, %.1f, %.1f (int %d)", c.x, c.y, c.z, intr);
            })
            .action("Dump Diagnostics to Log", "Write current performance, runtime and recent log summary to ViceHook.log.", [] {
                const ui::PerfStats& p = ui::perfStats();
                const Ped me = game::me();
                const Vector3 c = game::exists(me) ? game::coords(me) : Vector3{};
                const int intr = game::exists(me) ? INTERIOR::GET_INTERIOR_FROM_ENTITY(me) : 0;
                util::log("dev: fps=%.1f frame=%.2fms ui=%.2fms draw=%.2fms layer=%s me=0x%016llX pos=(%.1f,%.1f,%.1f) interior=%d logs=%d",
                          p.fps, p.frameMs, p.uiMs, p.drawMs, ui::layerName(),
                          game::exists(me) ? (unsigned long long)game::modelOf(me) : 0ull, c.x, c.y, c.z, intr, util::logCount());
                util::notify("Diagnostics written to ViceHook.log");
            })
            .action("Refresh View", "Reload recent log lines.", [] { ui::refresh(); });
        const std::vector<std::string> logs = util::recentLogs();
        m.info("Recent Logs", util::fmt("%d total log entries this session.", util::logCount()),
               [n = logs.size()] { return util::fmt("last %zu", n); });
        for (size_t i = logs.size(); i > 0; --i) {
            const std::string& line = logs[i - 1];
            m.info(line, line, [] { return std::string(); });
        }
    };

    ui::get(about)
        .info("Kerosene", "A story-mode menu for GTA VI, built on the ViceHook SDK.", [] { return std::string("v" KEROSENE_VERSION_STRING); })
        .info("Target", "", [] { return std::string(KEROSENE_GAME_BUILD_STR); })
        .info("ViceHook", "Script hook, overlay and spawn calls: github.com/0x000NULL/vicehook (MIT).")
        .info("GTA VI NativeDB", "Native names and signatures: ScriptHook VI's NativeDB (CC BY 4.0), github.com/modpapi/scripthook-vi.")
        .info("Model Names", "Public GTA VI name list (ViceViewerVI, MIT; OpenVI-CE file list). Keys are MurmurHash3 of the names.")
        .info("Translation", "Simplified Chinese and the translation system: xuanwoa (github.com/xuanwoa), pull request #15. French: urattems, "
              "pull request #80. Brazilian Portuguese: Guilherme, pull request #73. Turkish: akarakalp, pull request #51. Clothing, "
              "vehicle and weapon names in each language: the game's own text.")
        .info("Wardrobe for Any Ped", "The CMetaPed load-and-equip path behind it: nvianin (github.com/nvianin), issue #1.")
        .info("Character Looks", "A ped in one of its model's own looks: dschmidt10 (github.com/dschmidt10), pull request #26, after the Protagonist Swap Mod (github.com/Sweet-Victory).")
        .info("No Ragdoll", "Holding against explosions, and the high-fall recovery: lemonteaau (github.com/lemonteaau), pull request #16.")
        .info("Take Off Everything", "The game's MetaPed removal routine behind it: arcalone (github.com/arcalone), issue #13.")
        .info("Addons", "The addon API, other plugins' pages under Addons: NaVAWU (github.com/NaVAWU), pull request #30.")
        .info("Vodka and NPCs", "The Vodka port, Play as Nearest NPC, Saved Character Looks, Select Nearest Ped, Unlimited Focus and the "
              "idea of Saved NPCs: woxa99 (github.com/woxa99), pull request #20.")
        .info("Focus", "Refill Focus and the special-ability natives behind Unlimited Focus, checked in game: Gamen0ut (github.com/Gamen0ut), "
              "pull request #56.")
        .info("Fuel and No Key", "No Key Needed, Unlock (No Key), Refuel and Infinite Fuel: Gamen0ut, pull request #54, after "
              "oakboat/gta6master and VISE (both MIT).")
        .info("Criminal Profile", "The temperament score and its setter: lixiangwuxian (github.com/lixiangwuxian), pull request #35. "
              "Irredeemable and the lock: Gamen0ut, pull request #55.")
        .info("Relationship", "Set past the story's range, with a lock: Gamen0ut, pull request #57, after oakboat/gta6master (MIT).")
        .info("Wanted and Money Locks", "The Wanted Level page, 6 stars, Lock Wanted Level, Lock Cash and Lock BuckMe: Gamen0ut, "
              "pull request #58.")
        .info("Reveal Map", "The game's one fog map, found in the running game: Kyuhl (github.com/Kyuhl), pull request #48.")
        .info("Add Cash from $0", "Paying the character you control through the game's own transaction: the method from worldsmith by "
              "worldsmithh and the worldsmith contributors (GPL-3.0-or-later), the 1.0.2.1 addresses found by woxa99. Kerosene's code is its own.")
        .info("Body Shape", "Body sliders, size, face, fit and bounce: the Modmee Character Editor by Modmee (github.com/Modmee), built on the research of KLVS and Z-ROX; body control names from SixNG by holdmysocks.")
        .info("Hotkeys under larp", "The menu off larp's F5 and F8, and keys of their own for Nerr and MiniXS: Marek-Codex (github.com/Marek-Codex), pull request #49.")
        .info("Vehicle Mods", "Live custom paint from the game's own paint catalog, and nitrous: Marek-Codex, pull request #23, after VISE by letilav0 (MIT).")
        .info("Remember Options", "Your menu options kept between sessions: Gamen0ut, pull request #59; asked for by gtxyy "
              "(github.com/gtxyy), issue #77.")
        .info("Heat", "Clear Heat and the profiling icons, from the police records in memory: Gamen0ut, pull request #62, with the "
              "heat tiers worldsmith by worldsmithh lists.")
        .info("Auto Drive and Hotkeys", "Auto Drive, the Teleport to Waypoint and Undo Last Teleport hotkeys, and letters and digits as "
              "hotkeys: akarakalp (github.com/akarakalp), pull requests #94 and #92; the waypoint key asked for by gtxyy, issue #78.")
        .info("Super Jump", "Up to 50 m, keeping your run, landing on your feet: Gamen0ut, pull request #67, tuned from the game's "
              "own per-frame readings.")
        .info("Regeneration and Armour", "Fast Health Regeneration and Armour Vest: SixEyedVixen (github.com/SixEyedVixen), pull "
              "request #68; the armour profile as worldsmith by worldsmithh sets it.")
        .info("Grip", "A downforce for the vehicle you drive, 1x to 5x: Gamen0ut, pull request #71, tuned in game.")
        .info("Vehicle Jump", "The vehicle you drive hops on a key, the same height on a bike or a truck: Gamen0ut, pull request #72.")
        .info("Police Siren", "A police siren on any car or motorbike, run with the horn, and the research behind it: Gamen0ut, "
              "pull request #70, found in game.")
        .info("Wardrobe Reports", "The 0.11.0 wardrobe and Model Changer fixes: BrianFinch-1 (#75, with the cause), Shametal (#25), "
              "IAmZT90 (#76), xiaomingwa (#89), kleokaye-del (#40), 0x4D6174 and joe85 (#41), on github.com/ACDevkit/Kerosene.")
        .info("Fighting and Looks", "Research behind Fight Like Your Character, Wear Their Look and Match Body: VISE by letilav0 (MIT), "
              "the Protagonist Swap Mod by Sweet-Victory, VIper's Ped Shared Assets and DurtyFree's GTA VI data dumps. No code taken.")
        .info("LarpCity Controller", "The report behind the controller fix, with the setting that showed it: TreehunterAPP "
              "(Discord).")
        .info("Key Bindings", "Any key or combination such as Alt+E running a menu row with the menu closed: Gamen0ut, pull request "
              "#109.")
        .info("Reload Plugins Key", "ViceHook's plugin reload on a key of your choice, or none (OptiScaler's overlay is on Insert "
              "too): asked for by a user in the Fluxer community.")
        .info("SDL 3", "In the larp zip, for larp builds without one: the official SDL3.dll (zlib licence), libsdl.org.")
        .info("Offline Only", "Story mode only. Kerosene never touches online play.");
    return id;
}

}  // namespace settingsm
