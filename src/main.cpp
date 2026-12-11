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
void buildMenus() {
    const int home = ui::create("Main Menu", "main_menu");  // id 0: where the menu opens
    const int playerM = player::buildMenu();
    const int spawner = vehicles::buildSpawner();
    const int vopts = vehicles::buildOptions();
    const int weaponsM = weapons::buildMenu();
    const int pedM = peds::buildMenu();
    const int wardrobeM = wardrobe::buildMenu();
    const int animsM = anims::buildMenu();
    const int npcM = npc::buildMenu();
    const int guardsM = bodyguards::buildMenu();
    const int creator = freecam::buildMenu();
    const int locs = locations::buildMenu();
    const int marks = bookmarks::buildMenu();
    const int worldM = world::buildWorld();
    const int visualsM = visuals::buildMenu();
    const int timeM = world::buildTime();
    const int mission = world::buildMission();
    const int addonsM = addons::buildMenu();
    const int settingsM = settingsm::buildMenu();

    ui::get(creator).link("Saved Locations", marks, "Your named X, Y, Z bookmarks.");
    ui::get(pedM).link("Animations", animsM, "Every scenario animation in the game, on you or the peds around you.");
    ui::get(home)
        .link("Player", playerM, "God mode, No Ragdoll, Run Speed up to 5x, noclip, first person, invisibility, wanted level up to 6 stars, cash and bank, Criminal Profile, Relationship, vitals.")
        .link("Weapons", weaponsM, "Every weapon by name, loadouts, infinite ammo, explosive rounds and gun modes.")
        .link("Vehicle Spawner", spawner, "Every vehicle in the game by category, police, coast guard, military and taxi versions, no trackers, spawn inside, despawn previous, placement.")
        .link("Vehicle Options", vopts, "Speedometer, Vehicle Mods (paint, nitrous), repair, fuel, performance, indestructible, trackers, presets.")
        .link("Wardrobe", wardrobeM, "Your clothes, hair, tattoos and accessories from the game's whole catalog (Jason's and Lucia's wardrobe, or the model you became in Peds), and Jason's and Lucia's Body Shape.")
        .link("Animations", animsM, "Every scenario animation in the game (dance, smoke, sit, lean, phone, workout...), on you or nearby peds.")
        .link("Peds", pedM, "Spawn any ped beside you, or become one. Story, police, gangs, animals and the rest.")
        .link("NPC Inspector", npcM, "Director mode: scan, select, marker, command nearby peds, and dress them from the whole wardrobe.")
        .link("Bodyguards", guardsM, "Armed guards that follow you, ride with you and fight anyone who comes for you.")
        .link("Creator & Freecam", creator, "Ghost Observer, detached freecam, saved locations.")
        .link("Locations", locs, "Teleport to 1,400+ named places: search, nearest, by region or category, interiors.")
        .link("Teleport & Bookmarks", marks, "Waypoint, coordinates and your saved spots.")
        .link("World", worldM, "Clear area, freeze traffic and peds, riot mode, density, gravity.")
        .link("Visuals", visualsM, "ESP for peds and vehicles, waypoint marker, crosshair, game minimap blips, overlay radar, info panel, hide from capture.")
        .link("Time & Weather", timeM, "Slow motion, time-of-day scrubber, every weather type of the game, rain, wind and snow.")
        .link("Mission", mission, "Force a mission fail.")
        .link("Addons", addonsM, "Pages added by other plugins that use Kerosene's addon API.")
        .link("Menu Settings", settingsM, "Position, colours, themes, language (English or Simplified Chinese), hotkeys, clean recording mode, diagnostics.");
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
    speedometer::load();
    visuals::load();
    models::load();
    bookmarks::load();
    locations::load();
    buildMenus();

    // One log line for the start (the notification says the same, so it isn't logged a second time).
    const uint32_t ver = getGameVersion();
    const std::string key = ui::keyName(ui::hotkey(ui::Hotkey::Menu));
    util::log("v%s ready (game %u, ViceHook %06X, %s): %s opens the menu", KEROSENE_VERSION_STRING, ver, getHookVersion(),
              ui::layerName(), key.c_str());
    if (ver != KEROSENE_GAME_BUILD)
        util::toast("Kerosene v%s: untested game build %u (made for " KEROSENE_GAME_BUILD_STR ")", KEROSENE_VERSION_STRING, ver);
    else
        util::toast("Kerosene v%s ready: %s opens the menu (pad: RB + d-pad left)", KEROSENE_VERSION_STRING, key.c_str());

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
            if (ui::keyPressed(ui::hotkey(ui::Hotkey::CleanMode)) && !ui::textInputActive() && !ui::capturingKey()) {
                ui::settings.cleanMode = !ui::settings.cleanMode;
                if (!ui::settings.cleanMode) util::notify("Clean recording mode off");
            }
            models::validateSome(40);
            game::learnRotationUnits();
            game::trackAim(now);
            player::tick(now);
            criminal::tick(now);
            relation::tick(now);
            weapons::tick(now);
            vehicles::tick(now);
            wardrobe::tick(now);
            teleport::tick(now);
            speedometer::tick(now);
            visuals::tick(now);
            peds::tick();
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
