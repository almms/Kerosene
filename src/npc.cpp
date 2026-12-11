// Kerosene - NPC Inspector (director mode).
//
// Selection: a scan of nearby peds (game::nearbyPeds: GET_PED_NEARBY_PEDS with its layout validated in
// game, or GET_CLOSEST_PED ring sampling), cycled with Next / Previous, or the ped you aim at
// (GET_ENTITY_PLAYER_IS_FREE_AIMING_AT, tested in game by ViceMenu).
// Marker: GTA VI has no script drawing natives, so the marker is drawn on ViceHook's overlay at the
// ped's head, projected with GET_SCREEN_COORD_FROM_WORLD_COORD (or Kerosene's own projection).
// Tasks: GTA VI added arguments to the task natives; the values used are the neutral ones (0 / -1) and
// are marked EXP until confirmed in game. Animations have no task native in this build (no TASK_PLAY_ANIM).
#include "kerosene.h"

namespace npc {
namespace {
bool g_scan = true, g_marker = true, g_lockTasks = true;
int g_radius = 40;
std::vector<Ped> g_list;
Ped g_sel;
double g_nextScan = 0;
int g_weaponSet = 0;
int g_scenario = 0;
int g_menuId = -1;
std::vector<std::pair<std::string, uint32_t>> g_scenarios;  // Kerosene\scenarios.txt

int selIndex() {
    for (size_t i = 0; i < g_list.size(); ++i)
        if (g_list[i] == g_sel) return int(i);
    return -1;
}

void rescan() {
    g_list = game::nearbyPeds(float(g_radius), 64);
    if (game::exists(g_sel) && selIndex() < 0 && game::dist(game::coords(g_sel), game::coords(game::me())) < g_radius * 1.5f)
        g_list.insert(g_list.begin(), g_sel);  // keep the selection listed while it's near
}

void select(int dir) {
    rescan();
    if (g_list.empty()) { g_sel = Ped{}; return util::notify("No peds within %d m", g_radius); }
    int i = selIndex();
    i = i < 0 ? 0 : (i + dir + int(g_list.size())) % int(g_list.size());
    g_sel = g_list[size_t(i)];
}

}  // namespace
void select(const Ped& p) { g_sel = p; }
Ped selected() { return game::exists(g_sel) ? g_sel : Ped{}; }
namespace {
bool needSel() {
    if (game::exists(g_sel)) return true;
    g_sel = Ped{};
    util::notify("Select a ped first (Next Ped, or aim at one and use Select Aimed Ped)");
    return false;
}

void hold(Ped p) {
    if (!g_lockTasks) return;
    PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(p, TRUE);  // don't let ambient reactions cancel the task
    PED::SET_PED_KEEP_TASK(p, TRUE);
}

std::string selName() {
    if (!game::exists(g_sel)) return "none";
    return models::prettyName(peds::nameOf(game::modelOf(g_sel)));
}

void loadScenarios() {
    g_scenarios.clear();
    std::vector<std::string> lines = util::readLines(util::dataDir() + L"scenarios.txt");
    for (const std::string& l : addons::dataLines(2)) lines.push_back(l);
    for (const std::string& raw : lines) {
        std::string l = util::trim(raw);
        if (l.empty() || l[0] == '#') continue;
        // "Label|0xHASH" or "Label|scenario_name" or just "scenario_name"
        std::vector<std::string> p = util::split(l, '|');
        std::string label = util::trim(p[0]), v = util::trim(p.size() > 1 ? p[1] : p[0]);
        uint32_t h = (v.size() > 2 && v[0] == '0' && (v[1] == 'x' || v[1] == 'X')) ? uint32_t(strtoul(v.c_str(), nullptr, 16))
                                                                                   : util::joaat(v.c_str());
        g_scenarios.emplace_back(label, h);
    }
}

void swapAppearance(int dir) {
    if (!needSel()) return;
    uint64_t key = game::modelOf(g_sel), next = 0;
    std::string name;
    if (!peds::outfitVariant(key, dir, &next, &name))
        return util::notify("No other outfit variant of %s is known", peds::nameOf(key).c_str());
    Ped old = g_sel;
    std::string pretty = models::prettyName(name);
    jobs::post(util::fmt("Re-dressing as %s", pretty.c_str()).c_str(), [old, next, pretty] {
        if (!game::exists(old)) return;
        Vector3 pos = game::coords(old);
        float h = game::heading(old);
        Ped np;
        game::loadModel(next, 4000);
        bool ok = game::createPed(next, pos, h, &np);
        game::releaseModel(next);
        if (!ok) return util::notify("Couldn't create %s (ViceHook.log)", pretty.c_str());
        Ped o = old;
        game::deleteEntity(o);
        g_sel = np;
        util::notify("Now wearing %s", pretty.c_str());
    });
}
}  // namespace

void reset() {
    g_sel = Ped{};
    g_list.clear();
}

// Scenarios of addons came or went: refill the list on the open page.
void reloadScenarios() {
    loadScenarios();
    if (g_menuId < 0) return;
    for (ui::Item& it : ui::get(g_menuId).items) {
        if (it.type != ui::Type::List || it.i != &g_scenario) continue;  // by its value, not its label (labels are translated)
        it.opts.clear();
        for (auto& s : g_scenarios) it.opts.push_back(s.first);
        if (it.opts.empty()) it.opts.push_back("(none: see scenarios.txt)");
        if (g_scenario >= int(it.opts.size())) g_scenario = 0;
    }
}

int buildMenu() {
    loadScenarios();
    // 0.11.0: the inspector's page is picking a ped (scan, next, aimed, marker) and who's picked; what to do with them is
    // on Actions (freeze, clone, delete, bring, weapons, outfits), Tasks (flee, attack, scenarios...) and Clothing. The
    // split pages keep their rows' remembered values under npc_inspector, and show who's picked too.
    int id = ui::create("NPC Inspector", "npc_inspector");
    const int actionsM = ui::create("Actions", "npc_actions");
    const int tasksM = ui::create("Tasks", "npc_tasks");
    ui::get(actionsM).rememberAs = "npc_inspector";
    ui::get(tasksM).rememberAs = "npc_inspector";
    g_menuId = tasksM;  // the Scenario list (reloadScenarios)
    std::vector<std::string> sets(game::kWeaponSetNames, game::kWeaponSetNames + game::kWeaponSetCount);
    std::vector<std::string> scen;
    for (auto& s : g_scenarios) scen.push_back(s.first);
    if (scen.empty()) scen.push_back("(none: see scenarios.txt)");

    ui::get(id)
        .toggle("Scan Nearby Peds", &g_scan, "Keep a list of the peds around you, refreshed every second, to cycle through.")
        .integer("Scan Radius", &g_radius, 5, 150, 5, "%d m", "How far the scan looks.")
        .action("Next Ped", "Select the next ped in the scan (nearest first).", [] { select(+1); })
        .val([] { int i = selIndex(); return g_list.empty() ? std::string("0 found") : util::fmt("%d / %zu", i + 1, g_list.size()); })
        .action("Previous Ped", "Select the previous ped in the scan.", [] { select(-1); })
        .action("Select Aimed Ped", "Select the ped you aimed at: aim at them, open the menu and press this (within 20 s).", [] {
            Entity e = game::recentAimedPed(20.0);
            if (!game::isPed(e) || PED::IS_PED_A_PLAYER(e)) return util::notify("Aim at a ped first");
            g_sel = e;
            util::notify("Selected %s", selName().c_str());
        })
        .toggle("3D Selection Marker", &g_marker, "Floating marker above the selected ped, with its name and distance.")
        .info("Selected", "The ped your commands go to.", [] { return selName(); })
        .link("Actions", actionsM, "Freeze, clone, delete or bring the selected ped, go to it or play as it, give it weapons, "
              "change its outfit.")
        .link("Tasks", tasksM, "Make the selected ped flee, attack, put its hands up, cower, wander, or play a scenario.")
        .link("Clothing", wardrobe::pedClothingMenu(),
              "Put any piece from the wardrobe catalog on the selected ped (tops, pants, shoes, hats, glasses, hair...), take "
              "pieces off again, or take everything off. Each piece is loaded by the game and goes on where the ped stands.",
              [] { if (game::exists(g_sel)) wardrobe::pedClothingFor(g_sel, ""); })
        .exp();
    ui::get(actionsM)
        .info("Selected", "The ped your commands go to.", [] { return selName(); })
        .action("Freeze", "Pin the selected ped in place.", [] { if (needSel()) ENTITY::FREEZE_ENTITY_POSITION(g_sel, TRUE); })
        .action("Unfreeze", "Release a frozen ped.", [] { if (needSel()) ENTITY::FREEZE_ENTITY_POSITION(g_sel, FALSE); })
        .action("Clone", "Create a copy of the selected ped next to it (same model).", [] {
            if (!needSel()) return;
            uint64_t key = game::modelOf(g_sel);
            Vector3 pos = game::offset(g_sel, 1.5f, 0.f, 0.f);
            float h = game::heading(g_sel);
            jobs::post("Cloning ped", [key, pos, h] {
                Ped c;
                game::loadModel(key, 4000);
                bool ok = game::createPed(key, pos, h, &c);
                game::releaseModel(key);
                if (ok) util::notify("Cloned");
                else util::notify("Couldn't clone this ped (ViceHook.log)");
            });
        })
        .action("Delete", "Remove the selected ped from the world.", [] {
            if (!needSel()) return;
            Ped p = g_sel;
            util::notify(game::deleteEntity(p) ? "Deleted" : "The game kept this ped (mission peds can refuse)");
            if (!game::exists(g_sel)) g_sel = Ped{};
        })
        .action("Bring to Me", "Move the selected ped in front of you.", [] {
            if (needSel()) game::teleport(g_sel, game::offset(game::me(), 0.f, 2.0f, 0.f));
        })
        .action("Go to Ped", "Move yourself next to the selected ped.", [] {
            if (!needSel()) return;
            bookmarks::rememberSpot();
            game::teleport(game::mover(), game::offset(g_sel, 0.f, -2.0f, 0.f));
        })
        // ---- weapons ----
        .action("Play As Selected Ped", "Take over the selected ped and play as them (not story characters, a story scene's "
                "cast, your bodyguards, animals or anyone in a vehicle: Model Changer > Copy Nearest NPC copies them). Model Changer > Restore Original Character brings you back; they stay in the world.", [] {
            if (needSel()) peds::playAs(g_sel);
        })
        .list("Weapon Set", &g_weaponSet, sets, "Which of the game's weapon sets to hand over.")
        .action("Give Weapons", "Give the selected ped the weapon set above (replaces what it carries).", [] {
            if (!needSel()) return;
            game::giveWeaponSet(g_sel, g_weaponSet);
            util::notify("Gave the %s set", game::kWeaponSetNames[g_weaponSet]);
        })
        // ---- behaviour ----
        .action("Next Outfit", "Swap the selected ped for the same character in its next outfit variant (_00 -> _01).",
                [] { swapAppearance(+1); })
        .action("Previous Outfit", "Swap the selected ped for its previous outfit variant.", [] { swapAppearance(-1); });
    ui::get(tasksM)
        .info("Selected", "The ped your commands go to.", [] { return selName(); })
        .toggle("Lock Tasks", &g_lockTasks, "Stop ambient reactions from cancelling the commands below.")
        .action("Flee From You", "The selected ped runs away from you.", [] {
            if (!needSel()) return;
            hold(g_sel);
            TASK::TASK_FLEE_PED(g_sel, game::me(), 0, 0);
        })
        .action("Attack You", "The selected ped fights you.", [] {
            if (!needSel()) return;
            hold(g_sel);
            TASK::TASK_COMBAT_PED(g_sel, game::me(), 0, 0, 0, 0);
        })
        .action("Attack Nearest Ped", "The selected ped fights the ped closest to it.", [] {
            if (!needSel()) return;
            Ped target;
            for (const Ped& p : game::nearbyPeds(60.f, 16))
                if (p != g_sel) { target = p; break; }
            if (!target.valid()) return util::notify("No other ped nearby");
            hold(g_sel);
            TASK::TASK_COMBAT_PED(g_sel, target, 0, 0, 0, 0);
        })
        .action("Hands Up", "Hands up, facing you, for 10 seconds.", [] {
            if (!needSel()) return;
            hold(g_sel);
            TASK::TASK_HANDS_UP(g_sel, 10000, game::me(), -1, 0);
        })
        .action("Cower", "Cower from you for 10 seconds.", [] {
            if (!needSel()) return;
            hold(g_sel);
            TASK::TASK_COWER(g_sel, 10000, game::me(), 0);
        }).exp()
        .action("Jump", "Jump on the spot.", [] { if (needSel()) TASK::TASK_JUMP(g_sel, TRUE); }).exp()
        .action("Wander", "Walk around normally.", [] {
            if (!needSel()) return;
            TASK::TASK_WANDER_STANDARD(g_sel, 10.f, 10);
        }).exp()
        .action("Stand Still", "Stop and stand for 15 seconds.", [] { if (needSel()) TASK::TASK_STAND_STILL(g_sel, 15000); }).exp()
        .action("Clear Tasks", "Cancel whatever the ped is doing.", [] {
            if (!needSel()) return;
            PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(g_sel, FALSE);
            TASK::CLEAR_PED_TASKS(g_sel, FALSE, FALSE);
        }).exp()
        .list("Scenario", &g_scenario, scen,
              "Scenarios from Kerosene\\scenarios.txt. Their GTA VI names aren't public yet: capture real ones with the "
              "ViceHook console (trace TASK_START_SCENARIO*) and add them there.")
        .action("Play Scenario", "Start the scenario above on the selected ped.", [] {
            if (!needSel()) return;
            if (g_scenarios.empty()) return util::notify("No scenarios in Kerosene\\scenarios.txt yet");
            hold(g_sel);
            TASK::TASK_START_SCENARIO_IN_PLACE_HASH(g_sel, g_scenarios[size_t(g_scenario)].second, 0, TRUE, 0, -1.0f, FALSE);
        }).exp()
        .action("Play Animation",
                "Not possible yet: GTA VI 1.0.2.1 has no animation task native (no TASK_PLAY_ANIM among the 6,829 known). "
                "Use the behaviour commands and scenarios above.", {}).na();
    return id;
}

void tick(double now) {
    if (g_sel.valid() && !game::exists(g_sel)) g_sel = Ped{};
    if (g_scan && now >= g_nextScan) {
        g_nextScan = now + 1.0;
        rescan();
        if (!g_sel.valid() && !g_list.empty() && ui::isOpen() && ui::currentMenu() >= 0 &&
            ui::get(ui::currentMenu()).title == "NPC Inspector")
            g_sel = g_list.front();  // auto-select the nearest while you're in the inspector
    }
}

void drawHud() {
    if (!g_marker || !game::exists(g_sel) || ui::hidden()) return;
    Vector3 head = game::coords(g_sel);
    head.z += 1.25f + 0.06f * std::sin(float(util::now()) * 4.f);  // gentle bob
    float sx, sy;
    if (!game::worldToScreen(head, &sx, &sy)) return;
    const uint32_t a = ui::accent(), b = ui::accent2();
    // Downward chevron built from pixel rows.
    for (int r = 0; r < 12; ++r) {
        float half = ui::PX(float(12 - r));
        ui::rect(sx - half, sy - ui::PY(14) + ui::PY(float(r)), half * 2.f, ui::PY(1), r < 3 ? b : a);
    }
    float d = game::dist(game::coords(g_sel), game::coords(game::me()));
    std::string label = util::fmt("%s  %.0f m  HP %d", selName().c_str(), d, ENTITY::GET_ENTITY_HEALTH(g_sel));
    float y = sy - ui::PY(26);
    float lw = float(util::utf8Len(label)) * 0.0125f * 0.56f / ui::winAspect();  // estimated text width
    ui::rect(sx - lw * 0.5f - ui::PX(6), y - ui::PY(10), lw + ui::PX(12), ui::PY(20), 0x0A0713C8);
    ui::text(label, sx, y, 0.0125f, 0xFFFFFFFF, 1);
    // Other scanned peds: small dots.
    if (g_scan)
        for (const Ped& p : g_list) {
            if (p == g_sel || !game::exists(p)) continue;
            Vector3 h = game::coords(p);
            h.z += 1.1f;
            float px, py;
            if (game::worldToScreen(h, &px, &py)) ui::rect(px - ui::PX(3), py - ui::PY(3), ui::PX(6), ui::PY(6), (a & 0xFFFFFF00u) | 0x90u);
        }
}

}  // namespace npc
