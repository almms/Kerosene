// Kerosene - entry point. Two script fibers: the UI fiber (input, menu, per-frame features, HUD) never
// waits; the worker fiber (jobs.cpp) runs anything that has to wait for the game. Only one copy of Kerosene runs a
// game (instance.cpp): any other copy's UI fiber waits in instance::waitForTurn and does nothing.
#include "kerosene.h"

HMODULE g_module = nullptr;
bool g_unloaded = false;

// The version, where update.bat and install.bat /list read it from Kerosene.asi without loading it (older builds are
// read by their "v<version>" string). Kept in the file by the linker's /include below.
extern "C" {
extern const char kerosene_version_marker[];
const char kerosene_version_marker[] = "KEROSENE-VERSION:" KEROSENE_VERSION_STRING ":";
}
#ifdef _MSC_VER
#pragma comment(linker, "/include:kerosene_version_marker")
#endif

namespace {
// The menu (0.11.0 reorganized): eleven pages on one screen, in the order they're reached for. Player holds what's about
// you (Wardrobe, Model Changer and Animations too), Vehicle what's about the car you're in, Teleport every way to move
// yourself, Spawner every way to make someone or something appear, World the world (Time & Weather too). Each feature
// is in one place; Addons shows only while there's an addon.
void buildMenus() {
    const int home = ui::create("Main Menu", "main_menu");  // id 0: where the menu opens
    const int wardrobeM = wardrobe::buildMenu();
    const int animsM = anims::buildMenu();
    const int modelChangerM = peds::buildMenu();
    const int playerM = player::buildMenu(wardrobeM, modelChangerM, animsM);
    const int weaponsM = weapons::buildMenu();
    const int vehicleM = vehicles::buildOptions();
    const int locs = locations::buildMenu();
    const int teleportM = bookmarks::buildMenu();
    const int vspawner = vehicles::buildSpawner();
    const int guardsM = bodyguards::buildMenu();
    const int spawnerM = ui::create("Spawner", "spawner");
    const int timeM = world::buildTime();
    const int worldM = world::buildWorld(timeM);
    const int npcM = npc::buildMenu();
    const int visualsM = visuals::buildMenu();
    const int creator = freecam::buildMenu();
    const int mission = world::buildMission();
    const int addonsM = addons::buildMenu();
    const int settingsM = settingsm::buildMenu();
    (void)locs;

    ui::get(spawnerM)
        .link("Vehicle Spawner", vspawner, "Every vehicle in the game by category, police, coast guard, military and taxi versions, "
              "no trackers, spawn inside, despawn previous, placement.")
        .link("Ped Spawner", peds::spawnerMenu(), "Any ped in front of you: story characters, police, gangs, animals, by "
              "category or by name, and dressed as you like.")
        .link("Bodyguards", guardsM, "Armed guards that follow you, ride with you and fight anyone who comes for you.");
    ui::get(creator)
        .toggle("Clean Recording Mode", &ui::settings.cleanMode,
                "For OBS: while the menu is closed, Kerosene draws nothing (no marker, freecam bar or notifications). Hotkey: "
                "Settings > Hotkeys.")
        .noSave();  // always starts off, so a fresh game never hides the menu's notifications
    ui::get(home).rebuild = [=](ui::Menu& m) {
        m.link("Player", playerM, "God mode, health and abilities, the wanted level and heat, movement (noclip, run speed, super "
               "jump), your clothes, becoming anyone, animations, first person, cash, Jason and Lucia.")
            .link("Weapons", weaponsM, "Every weapon by name, loadouts, infinite ammo, explosive rounds and gun modes.")
            .link("Vehicle", vehicleM, "Repair and flip, Auto Drive, Vehicle Modifications (paint, presets, a police siren, nitrous), performance, "
                  "Grip, Vehicle Jump, fuel and keys, the speedometer.")
            .link("Teleport", teleportM, "The waypoint, Undo Last Teleport, 1,400+ named places, your saved locations, coordinates.")
            .link("Spawner", spawnerM, "Vehicles, peds and bodyguards.")
            .link("World", worldM, "Time and weather, clear the area, freeze traffic, riot mode, traffic and peds, gravity, "
                  "reveal the map.")
            .link("NPC Inspector", npcM, "Director mode: scan, select and mark the peds around you, then command them, give them "
                  "weapons or dress them.")
            .link("Visuals", visualsM, "ESP for peds and vehicles, waypoint marker, crosshair, game minimap blips, overlay radar, "
                  "info panel, hide from capture.")
            .link("Creator & Freecam", creator, "Ghost Observer, detached freecam, clean recording mode.")
            .link("Mission", mission, "Force a mission fail.");
        if (addons::known() > 0)
            m.link("Addons", addonsM, "Pages added by other plugins that use Kerosene's addon API.");
        m.link("Settings", settingsM, "Appearance, language, hotkeys (keyboard and controller), "
               "Remember Options, NEW tags, experimental options, turn everything off.");
    };
}

void uiMain() {
    // One UI per copy: a host that starts this script twice gets one menu, not two that both act on every key.
    static bool started = false;
    if (started) {
        util::log("UI script started a second time in this copy: the second one stops");
        return;
    }
    started = true;
    instance::waitForTurn();  // another copy of Kerosene may already run this game: then nothing below runs
    srand(GetTickCount());
    settingsm::load();
    keybinds::load();
    remember::load();
    speedometer::load();
    visuals::load();
    thumbs::load();
    models::load();
    bookmarks::load();
    locations::load();
    buildMenus();
    remember::snapshotDefaults();  // every module has loaded its own settings: what the rows hold now is their default

    // One log line for the start (the notification says the same, so it isn't logged a second time).
    const uint32_t ver = getGameVersion();
    const std::string key = ui::keyName(ui::hotkey(ui::Hotkey::Menu));
    util::log("v%s ready (game %u, ViceHook %06X, %s): %s opens the menu", KEROSENE_VERSION_STRING, ver, getHookVersion(),
              ui::layerName(), key.c_str());
    if (ver != KEROSENE_GAME_BUILD)
        util::toast("Kerosene v%s: untested game build %u (made for " KEROSENE_GAME_BUILD_STR ")", KEROSENE_VERSION_STRING, ver);
    else
        util::toast("Kerosene v%s ready: %s opens the menu (pad: %s)", KEROSENE_VERSION_STRING, key.c_str(),
                    ui::padComboName(ui::padCombo(ui::Hotkey::Menu)).c_str());

    bool recovered = false;
    double last = util::now();
    for (;;) {
        const double now = util::now();
        const float dt = float(std::min(0.1, std::max(0.0, now - last)));
        last = now;
        if (!instance::heartbeat(now)) {  // another copy took this game over: stand by until it's ours again
            instance::waitForTurn();
            last = util::now();
            continue;
        }
        if (!g_unloaded) {
            if (!recovered && game::me().valid()) {
                freecam::recoverAfterReload();
                noclip::recoverAfterReload();
                recovered = true;
            }
            pads::tick();       // the pad reader's log lines; the game's GameInput filter (pads.cpp)
            ui::tick(now, dt);  // input first: features below read this frame's keys
            if (ui::hotkeyPressed(ui::Hotkey::CleanMode)) {
                ui::settings.cleanMode = !ui::settings.cleanMode;
                if (!ui::settings.cleanMode) util::notify("Clean recording mode off");
            }
            // Reload Plugins' pad combo (0.11.0): its key is ViceHook's own, which reloads by itself.
            if (ui::hotkeyPressed(ui::Hotkey::ReloadPlugins)) {
                util::log("hotkeys: Reload Plugins (pad)");
                if (!ui::vhReload())
                    util::notify("This ViceHook.dll can't reload on a pad combo: install Kerosene 0.11.0's ViceHook.dll (update.bat)");
            }
            keybinds::tick(now);  // Key Bindings (0.11.0): after the menu, which had this frame's keys first
            bookmarks::tickHotkeys();
            models::validateSome(40);
            game::learnRotationUnits();
            game::trackAim(now);
            player::tick(now);
            criminal::tick(now);
            relation::tick(now);
            heat::tick(now);
            remember::tick(now);
            updates::tick(now);
            thumbs::tick(now);
            weapons::tick(now);
            vehicles::tick(now);
            wardrobe::tick(now);
            teleport::tick(now);
            speedometer::tick(now);
            visuals::tick(now);
            peds::tick(now);
            wearlook::tick(now);  // Wear Their Look: the look put back when the game dresses Jason or Lucia again (0.11.0)
            game::transformTick(now);
            npc::tick(now);
            bodyguards::tick(now);
            world::tick(now);
            noclip::tick(now, dt);
            animals::tick(now);
            freecam::tick(now, dt);
            firstperson::tick(now);
            selftest::tick(now);
            lab::tick(now);
            bodyshape::tick(now);
            addons::tick(now, dt);
            npc::drawHud();
            freecam::drawHud();
            noclip::drawHud();
            visuals::draw();
            speedometer::draw();
            ui::drawPerfOverlay();
            thumbs::drawPreviewCard();
        }
        WAIT(0);
    }
}
}  // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID reserved) {
    switch (reason) {
    case DLL_PROCESS_ATTACH:
        g_module = module;
        DisableThreadLibraryCalls(module);
        scriptRegister(module, uiMain);
        scriptRegister(module, jobs::workerMain);
        keyboardHandlerRegister(ui::onKeyboard);
        break;
    case DLL_PROCESS_DETACH:
        pads::shutdown();         // the game gets every pad button back; the HID reader ends (no natives)
        bodyshape::shutdown(reserved != nullptr);  // our pose callbacks off, once no game thread is inside them (no natives)
        firstperson::shutdown();  // puts the game's camera call and view request back (no natives)
        keyboardHandlerUnregister(ui::onKeyboard);
        scriptUnregister(module);
        instance::release();      // a copy that waits can take the game over (no natives)
        break;
    }
    return TRUE;
}
