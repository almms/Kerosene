// Kerosene - simulator test for the addon API (addons.cpp). Built with sim.cpp by run_sim.sh.
// By NaVAWU (github.com/NaVAWU), pull request #30; checks for the 0.10.0 merge fixes added on merge.
#include "kerosene.h"

// A fake addon: what an addon author's code looks like from the other side of the C API.
struct FakeAddon {
    const KeroseneApiV1* api = nullptr;
    int ticks = 0, actions = 0, toggle = -1, jobs = 0, inits = 0, shutdowns = 0, lateInits = 0;
    uint32_t reason = 99;
    bool boomTick = false, slowTick = false;
    int opened = 0, closed = 0, spawned = 0, modelChanges = 0, unsubHandle = 0;
    uint32_t spawnKind = 99;
    uint64_t spawnModel = 0, oldModel = 0, newModel = 0;
    KeroItem actionItem = 0, toggleItem = 0;
};
static FakeAddon gA;
static int32_t KEROSENE_CALL fakeInfo(KeroseneAddonInfoV1* o) {
    o->abi_major = 1; o->abi_minor = 1;
    strcpy(o->id, "test.fake"); strcpy(o->name, "Fake Addon"); strcpy(o->version, "1.2");
    return KEROSENE_OK;
}
static int32_t KEROSENE_CALL fakeInfoBadAbi(KeroseneAddonInfoV1* o) { fakeInfo(o); strcpy(o->id, "test.bad"); o->abi_major = 2; return KEROSENE_OK; }
static void KEROSENE_CALL fakeTick(void*, double) {
    ++gA.ticks;
    if (gA.boomTick) throw 1;
    if (gA.slowTick) g_simTime += 0.02;  // the simulated clock: this call takes 20 ms
}
static void KEROSENE_CALL fakeAction(void*) { ++gA.actions; }
static void KEROSENE_CALL fakeToggle(void*, int32_t v) { gA.toggle = v; }
static void KEROSENE_CALL fakeInt(void*, int32_t) {}
static void KEROSENE_CALL fakeText(void*, char* out, uint32_t cap) { snprintf(out, cap, "ok"); }
static void KEROSENE_CALL fakeJob(void*) { ++gA.jobs; }
static int gOff = 0, gReload = 0, gTele = 0, gClean = -1; static float gTeleX = 0;
static void KEROSENE_CALL fakeEvent(void*, const KeroEventV1* e) {
    if (e->type == KEROSENE_EVENT_EFFECTS_OFF) ++gOff;
    else if (e->type == KEROSENE_EVENT_DATA_RELOADED) ++gReload;
    else if (e->type == KEROSENE_EVENT_TELEPORTED) { ++gTele; gTeleX = static_cast<const KeroTeleportedV1*>(e->data)->x; }
    else if (e->type == KEROSENE_EVENT_CLEAN_MODE_CHANGED) gClean = int(static_cast<const KeroCleanModeV1*>(e->data)->on);
    if (e->type == KEROSENE_EVENT_MENU_OPENED) ++gA.opened;
    else if (e->type == KEROSENE_EVENT_MENU_CLOSED) ++gA.closed;
    else if (e->type == KEROSENE_EVENT_ENTITY_SPAWNED) {
        const KeroEntitySpawnedV1* d = static_cast<const KeroEntitySpawnedV1*>(e->data);
        ++gA.spawned; gA.spawnKind = d->kind; gA.spawnModel = d->model;
    } else if (e->type == KEROSENE_EVENT_PLAYER_MODEL_CHANGED) {
        const KeroModelChangedV1* d = static_cast<const KeroModelChangedV1*>(e->data);
        ++gA.modelChanges; gA.oldModel = d->old_model; gA.newModel = d->new_model;
    }
}
static int32_t KEROSENE_CALL fakeInit(const KeroseneApiV1* a) {
    gA.api = a;
    ++gA.inits;
    gA.reason = a->init_reason;
    void* c = a->context;
    a->register_tick(c, fakeTick, nullptr);
    if (KEROSENE_API_HAS(a, subscribe)) {
        gA.unsubHandle = a->subscribe(c, KEROSENE_EVENT_MENU_OPENED, fakeEvent, nullptr);
        a->subscribe(c, KEROSENE_EVENT_MENU_CLOSED, fakeEvent, nullptr);
        a->subscribe(c, KEROSENE_EVENT_ENTITY_SPAWNED, fakeEvent, nullptr);
        a->subscribe(c, KEROSENE_EVENT_PLAYER_MODEL_CHANGED, fakeEvent, nullptr);
        for (int t = KEROSENE_EVENT_EFFECTS_OFF; t <= KEROSENE_EVENT_CLEAN_MODE_CHANGED; ++t) a->subscribe(c, t, fakeEvent, nullptr);
    }
    KeroMenu m = a->menu_create(c, "Fake");
    gA.actionItem = a->add_action(c, m, "Do It", "does it", fakeAction, nullptr);
    gA.toggleItem = a->add_toggle(c, m, "Flag", "a flag", 0, fakeToggle, nullptr);
    a->add_int(c, m, "Level", "", 5, 0, 10, 1, "%s %n", fakeInt, nullptr);
    const char* opts[] = {"One", "Two"};
    a->add_list(c, m, "Mode", "", opts, 2, 0, fakeInt, nullptr);
    a->add_info(c, m, "Status", "", fakeText, nullptr);
    return KEROSENE_OK;
}
static void KEROSENE_CALL fakeShutdown() { ++gA.shutdowns; }
static int32_t KEROSENE_CALL lateInfo(KeroseneAddonInfoV1* o) { fakeInfo(o); strcpy(o->id, "test.late"); strcpy(o->name, "Late Addon"); return KEROSENE_OK; }
static int32_t KEROSENE_CALL lateInit(const KeroseneApiV1*) { ++gA.lateInits; return KEROSENE_OK; }


// A second fake that exercises the corners of the API: bad formats, long text, limits, hidden pages, unregister.
struct Misc {
    const KeroseneApiV1* api = nullptr;
    KeroMenu m1 = 0, m2 = 0, many = 0;
    KeroItem fl = 0;
    int unregisterResult = -1, bigList = -1, okList = -1, menus33 = -1;
};
static Misc gM;
static int32_t KEROSENE_CALL miscInfo(KeroseneAddonInfoV1* o) { fakeInfo(o); strcpy(o->id, "test.misc"); strcpy(o->name, "Misc Addon"); return KEROSENE_OK; }
static int32_t KEROSENE_CALL miscInit(const KeroseneApiV1* a) {
    gM.api = a;
    void* c = a->context;
    gM.m1 = a->menu_create(c, "Misc");
    gM.m2 = a->menu_create(c, "Second");
    std::string longLabel(200, 'L'), longDesc(600, 'D');
    a->add_action(c, gM.m1, longLabel.c_str(), longDesc.c_str(), nullptr, nullptr);
    gM.fl = a->add_float(c, gM.m1, "Float", "", 0.5f, 0.f, 1.f, 0.25f, "%s", nullptr, nullptr);
    a->add_int(c, gM.m1, "Int %n", "", 1, 0, 9, 1, "%n", nullptr, nullptr);
    a->add_int(c, gM.m1, "Int meters", "", 1, 0, 9, 1, "%d m", nullptr, nullptr);
    a->add_int(c, gM.m1, "Int two", "", 1, 0, 9, 1, "%d%d", nullptr, nullptr);
    a->add_int(c, gM.m1, "Int wide", "", 1, 0, 9, 1, "%5d", nullptr, nullptr);
    a->add_int(c, gM.m1, "Int percent", "", 1, 0, 9, 1, "%d%%", nullptr, nullptr);
    a->add_int(c, gM.m1, "Int huge width", "", 1, 0, 9, 1, "%999d", nullptr, nullptr);
    a->add_int(c, gM.m1, "Int star", "", 1, 0, 9, 1, "%*d", nullptr, nullptr);
    a->add_int(c, gM.m1, "Int backwards", "", 1, 9, 0, 1, "%d", nullptr, nullptr);
    std::vector<const char*> opts(129, "x");
    gM.bigList = int(a->add_list(c, gM.m1, "Too many", "", opts.data(), 129, 0, nullptr, nullptr));
    gM.okList = int(a->add_list(c, gM.m1, "Many", "", opts.data(), 128, 500, nullptr, nullptr));
    a->add_link(c, gM.m1, "To second", "", gM.m2);
    gM.many = a->menu_create(c, "Many items");
    gM.menus33 = 0;
    for (int i = 0; i < 40; ++i) gM.menus33 += a->menu_create(c, "extra") != 0;
    return KEROSENE_OK;
}
static int32_t KEROSENE_CALL dotsInfo(KeroseneAddonInfoV1* o) { fakeInfo(o); strcpy(o->id, ".."); return KEROSENE_OK; }
static int32_t KEROSENE_CALL dotsInfo2(KeroseneAddonInfoV1* o) { fakeInfo(o); strcpy(o->id, "a..b"); return KEROSENE_OK; }
static const KeroseneApiV1* gD = nullptr;
static int32_t KEROSENE_CALL dataInfo(KeroseneAddonInfoV1* o) { fakeInfo(o); strcpy(o->id, "test.data"); strcpy(o->name, "Data Addon"); return KEROSENE_OK; }
static int32_t KEROSENE_CALL dataInit(const KeroseneApiV1* a) { gD = a; return KEROSENE_OK; }
struct Saved { const KeroseneApiV1* api = nullptr; KeroItem t = 0, i = 0, f = 0, l = 0, x = 0, act = 0; int gotT = -1, gotI = -1, gotL = -1, calls = 0; float gotF = -1; std::string gotX; };
static Saved gS;
static int32_t KEROSENE_CALL savedInfo(KeroseneAddonInfoV1* o) { fakeInfo(o); strcpy(o->id, "test.saved"); strcpy(o->name, "Saved Addon"); return KEROSENE_OK; }
static void KEROSENE_CALL svT(void*, int32_t v) { gS.gotT = v; ++gS.calls; }
static void KEROSENE_CALL svI(void*, int32_t v) { gS.gotI = v; ++gS.calls; }
static void KEROSENE_CALL svL(void*, int32_t v) { gS.gotL = v; ++gS.calls; }
static void KEROSENE_CALL svF(void*, float v) { gS.gotF = v; ++gS.calls; }
static void KEROSENE_CALL svX(void*, const char* v) { gS.gotX = v; ++gS.calls; }
static int32_t KEROSENE_CALL savedInit(const KeroseneApiV1* a) {
    gS.api = a;
    void* c = a->context;
    const KeroMenu m = a->menu_create(c, "Saved Page");
    gS.t = a->add_toggle(c, m, "Saved Toggle", "", 0, svT, nullptr);
    gS.i = a->add_int(c, m, "Saved Int", "", 5, 0, 10, 1, "%d", svI, nullptr);
    gS.f = a->add_float(c, m, "Saved Float", "", 0.5f, 0.f, 1.f, 0.1f, "%.2f", svF, nullptr);
    const char* o[] = {"A", "B", "C"};
    gS.l = a->add_list(c, m, "Saved List", "", o, 3, 0, svL, nullptr);
    gS.x = a->add_text_input(c, m, "Saved Text", "", "Type:", "default", svX, nullptr);
    gS.act = a->add_action(c, m, "Not Saved", "", nullptr, nullptr);
    const KeroItem all[] = {gS.t, gS.i, gS.f, gS.l, gS.x};
    for (KeroItem h : all) a->item_set_saved(c, h, 1);
    if (a->item_set_saved(c, gS.act, 1) == KEROSENE_OK) return KEROSENE_ERROR;  // an action has no value to keep
    return KEROSENE_OK;
}
static int32_t KEROSENE_CALL failInfo(KeroseneAddonInfoV1* o) { fakeInfo(o); strcpy(o->id, "test.failing"); strcpy(o->name, "Failing Addon"); return KEROSENE_OK; }
static int gFailInits = 0;
static int32_t KEROSENE_CALL failInit(const KeroseneApiV1*) { ++gFailInits; return KEROSENE_ERROR; }

void simTap(int vk);
void simType(const char* s);
static char gTyped[200] = "";
static void KEROSENE_CALL onTyped(void*, const char* v) { snprintf(gTyped, sizeof gTyped, "%s", v); }

void addonsTest(int& pass, int& fail, void (*frames)(int), const std::vector<std::string>& logs, const std::vector<std::string>& notes) {
#define CHECK(cond, ...) do { if (cond) { ++pass; printf("  PASS  "); } else { ++fail; printf("  FAIL  "); } printf(__VA_ARGS__); printf("\n"); } while (0)
    {
        gA.ticks = 0;
        addons::Module fake{fakeInfo, fakeInit, fakeShutdown, 0x7000, "fake.asi"};
        auto homeHas = [](const char* label) { for (auto& it : ui::get(0).items) if (it.label == label) return true; return false; };
        ui::rebuildMenu(0);
        CHECK(!homeHas("Addons") && homeHas("Settings"), "no addon yet: the main menu has no Addons row (0.11.0)");
        CHECK(addons::load(fake), "a well-formed addon loads");
        CHECK(!addons::load(fake), "a second addon with the same id is rejected");
        addons::Module bad{fakeInfoBadAbi, fakeInit, nullptr, 0x7100, "bad.asi"};
        CHECK(!addons::load(bad), "an addon built for another major ABI is rejected");
        frames(3);
        CHECK(gA.ticks >= 3, "the addon's tick runs every frame (%d)", gA.ticks);
        auto rowOf2 = [](int menu, const char* label) -> int {
            auto& it = ui::get(menu).items;
            for (size_t i = 0; i < it.size(); ++i) if (it[i].label == label) return int(i);
            return -1;
        };
        auto find = [](int menu, const char* label) -> int {
            auto& it = ui::get(menu).items;
            for (size_t i = 0; i < it.size(); ++i) if (it[i].label == label) return int(i);
            return -1;
        };
        ui::rebuildMenu(0);  // as opening the menu, or going back to it, does
        const int home = find(0, "Addons");
        CHECK(home >= 0 && find(0, "Settings") == home + 1, "with an addon loaded the main menu links to Addons, just above Settings");
        const int pageId = ui::get(0).items[home].target;
        ui::push(pageId);
        const int row = find(pageId, "Fake Addon");
        CHECK(row >= 0, "the Addons page lists the addon by name");
        const int page = ui::get(pageId).items[row].target;
        ui::push(page);
        CHECK(find(page, "Do It") >= 0 && find(page, "Flag") >= 0 && find(page, "Level") >= 0 && find(page, "Mode") >= 0 && find(page, "Status") >= 0,
              "the addon's items are on its page");
        ui::get(page).items[find(page, "Do It")].fn();
        CHECK(gA.actions == 1, "an action calls the addon once");
        bool* flag = ui::get(page).items[find(page, "Flag")].b;
        *flag = true; ui::get(page).items[find(page, "Flag")].fn();
        CHECK(gA.toggle == 1, "a toggle reports the new value to the addon");
        CHECK(*ui::get(page).items[find(page, "Level")].i == 5, "an int starts at its initial value");
        CHECK(ui::get(page).items[find(page, "Level")].fmt && std::string(ui::get(page).items[find(page, "Level")].fmt) == "%d", "a bad number format falls back to %%d");
        CHECK(ui::get(page).items[find(page, "Status")].value() == "ok", "an info row shows the addon's text");
        gA.api->item_set_label(gA.api->context, gA.actionItem, "Done It");
        frames(2);
        CHECK(find(page, "Done It") >= 0 && find(page, "Do It") < 0, "a changed label shows without leaving the page");
        gA.api->item_remove(gA.api->context, gA.toggleItem);
        frames(2);
        CHECK(find(page, "Flag") < 0, "a removed item disappears");
        CHECK(gA.api->item_set_toggle(gA.api->context, gA.toggleItem, 1) == KEROSENE_BAD_HANDLE, "a removed item's handle is refused");
        KeroseneApiV1 other = *gA.api; other.context = nullptr;
        CHECK(other.add_action(other.context, 1, "x", "", nullptr, nullptr) == 0, "a call with a context that isn't an addon does nothing");
        int queued = 0, full = 0;
        for (int i = 0; i < 12; ++i) { int r = gA.api->post_job(gA.api->context, "job", fakeJob, nullptr); queued += r == KEROSENE_OK; full += r == KEROSENE_QUEUE_FULL; }
        CHECK(queued == 8 && full == 4, "an addon can queue 8 jobs, then gets QUEUE_FULL (%d queued, %d refused)", queued, full);
        frames(30);
        CHECK(gA.jobs == 8, "the queued jobs run on the worker fiber (%d)", gA.jobs);
        ui::pop(); ui::pop();
        // Events.
        CHECK(gA.opened == 0 && gA.closed == 0, "no event before anything happens");
        ui::close(); frames(2);  // the menu was left open by the tests before
        const int closed0 = gA.closed;
        ui::open(); frames(2);
        CHECK(gA.opened == 1 && gA.closed == closed0, "opening the menu is reported once (%d)", gA.opened);
        ui::close(); frames(2);
        CHECK(gA.opened == 1 && gA.closed == closed0 + 1, "closing the menu is reported once (%d)", gA.closed);
        { const auto& veh = models::list(models::VEHICLES);
          jobs::post("event test", [&] { Vehicle v; game::createVehicle(veh[0].key, Vector3{100.f, 200.f, 30.f}, 0.f, &v); });
          frames(40);
          CHECK(gA.spawned == 1 && gA.spawnKind == KEROSENE_ENTITY_VEHICLE && gA.spawnModel == veh[0].key, "a vehicle Kerosene spawns is reported with its model (%d)", gA.spawned); }
        { const auto& peds = models::list(models::PEDS);
          uint64_t key = 0; for (const auto& m : peds) if (m.state == 1) { key = m.key; break; }
          const int before = gA.spawned;
          jobs::post("event test", [&] { Ped p; game::createPed(key, Vector3{101.f, 200.f, 30.f}, 0.f, &p); });
          frames(40);
          CHECK(gA.spawned == before + 1 && gA.spawnKind == KEROSENE_ENTITY_PED, "a ped is reported as a ped");
          const uint64_t was = game::modelOf(game::me());
          const int spawned0 = gA.spawned;
          jobs::post("event test", [&] { game::setPlayerModel(key); });
          frames(200);
          CHECK(gA.modelChanges == 1 && gA.oldModel == was && gA.newModel == key, "a model change is reported once, old and new (%d)", gA.modelChanges);
          CHECK(gA.spawned == spawned0, "the ped made for the player's new body is not reported as spawned (%d)", gA.spawned - spawned0);
          jobs::post("event test", [&] { game::restoreOriginal(); });
          frames(200);
          CHECK(gA.modelChanges == 2 && gA.oldModel == key && gA.newModel == was, "going back is reported too (%d)", gA.modelChanges); }
        CHECK(gA.api->unsubscribe(gA.api->context, gA.unsubHandle) == KEROSENE_OK, "unsubscribe works");
        CHECK(gA.api->unsubscribe(gA.api->context, gA.unsubHandle) == KEROSENE_BAD_HANDLE, "a second unsubscribe is refused");
        ui::open(); frames(2); ui::close(); frames(2);
        CHECK(gA.opened == 1 && gA.closed == closed0 + 2, "after unsubscribing, no more events of that type (%d opened, %d closed)", gA.opened, gA.closed);
        CHECK(gA.api->subscribe(gA.api->context, 99, fakeEvent, nullptr) == 0 && gA.api->subscribe(gA.api->context, KEROSENE_EVENT_MENU_OPENED, nullptr, nullptr) == 0,
              "an unknown event or a missing function is refused");
        // Addon Settings: switches, saved settings, job cap.
        auto rowOf = [&](int menu, const char* label) -> int {
            auto& it = ui::get(menu).items;
            for (size_t i = 0; i < it.size(); ++i) if (it[i].label == label) return int(i);
            return -1;
        };
        ui::push(pageId);
        const int setId = addons::settingsMenu();
        { const int settingsPage = ui::get(0).items[find(0, "Settings")].target;
          const int adv = ui::get(settingsPage).items[rowOf(settingsPage, "Advanced")].target;
          CHECK(rowOf(adv, "Addon Settings") >= 0 && ui::get(adv).items[rowOf(adv, "Addon Settings")].target == setId &&
                rowOf(pageId, "Addon Settings") < 0, "Addon Settings is in Settings > Advanced, not on the Addons page"); }
        ui::push(setId);
        CHECK(rowOf(setId, "Addons Enabled") >= 0 && rowOf(setId, "Rescan Addons") >= 0 && rowOf(setId, "Limits") >= 0 && rowOf(setId, "Fake Addon") >= 0,
              "Addon Settings has the master switch, rescan, a link to Limits and one row per addon");
        auto flip = [&](const char* label, bool v) { auto& it = ui::get(setId).items[rowOf(setId, label)]; *it.b = v; it.fn(); frames(2); };
        const int ticks0 = gA.ticks;
        flip("Fake Addon", false);
        CHECK(gA.shutdowns == 1, "switching an addon off calls its shutdown (%d)", gA.shutdowns);
        const int ticksOff = gA.ticks;
        frames(3);
        CHECK(gA.ticks == ticksOff && ticksOff >= ticks0, "a switched-off addon is not ticked");
        util::Ini ini; addons::writeSettings(ini);
        CHECK(ini.get("addon_disabled") == "test.fake", "the switched-off addon is saved by id (%s)", ini.get("addon_disabled").c_str());
        CHECK(ui::get(setId).items[rowOf(setId, "    Status") ].value() == "Off", "its status reads Off");
        flip("Fake Addon", true);
        CHECK(gA.inits == 2 && gA.reason == KEROSENE_INIT_REENABLED, "switching it on runs init again with the re-enabled reason (%d, %u)", gA.inits, gA.reason);
        const int ticksOn = gA.ticks;
        frames(3);
        CHECK(gA.ticks > ticksOn, "and it is ticked again");
        { int n = 0; for (auto& it : ui::get(setId).items) n += it.label == "Fake Addon"; CHECK(n == 1, "it is listed once, not twice (%d)", n); }
        flip("Addons Enabled", false);
        CHECK(gA.shutdowns == 2, "the master switch off stops every addon");
        const int ticksM = gA.ticks;
        frames(3);
        CHECK(gA.ticks == ticksM, "no addon is ticked while the master switch is off");
        addons::Module late{lateInfo, lateInit, nullptr, 0x7200, "late.asi"};
        CHECK(addons::load(late) && gA.lateInits == 0, "an addon found while the switch is off is listed but not started");
        flip("Addons Enabled", true);
        CHECK(gA.inits == 3 && gA.lateInits == 1, "master switch on starts the addons again (%d, %d)", gA.inits, gA.lateInits);
        util::Ini saved; saved.set("addons_enabled", "1"); saved.set("addon_disabled", "test.later"); addons::readSettings(saved);
        addons::Module later{[](KeroseneAddonInfoV1* o) -> int32_t { fakeInfo(o); strcpy(o->id, "test.later"); return KEROSENE_OK; }, lateInit, nullptr, 0x7300, "later.asi"};
        CHECK(addons::load(later) && gA.lateInits == 1, "an id saved as switched off stays off when it is found");
        saved.set("addon_disabled", ""); saved.set("addon_job_cap", "99"); addons::readSettings(saved);
        addons::writeSettings(ini);
        CHECK(ini.get("addon_job_cap") == "16", "the job cap is clamped to 16 (%s)", ini.get("addon_job_cap").c_str());
        { const int lim = ui::get(setId).items[rowOf(setId, "Limits")].target; ui::push(lim); auto& it = ui::get(lim).items[rowOf(lim, "Max Pending Jobs")]; *it.i = 2; it.fn(); ui::pop(); }
        { int q = 0; for (int i = 0; i < 5; ++i) q += gA.api->post_job(gA.api->context, "job", fakeJob, nullptr) == KEROSENE_OK; CHECK(q == 2, "a job cap of 2 allows 2 jobs (%d)", q); }
        frames(10);
        ui::pop(); ui::pop();
        // Fault guard: a faulting addon is counted, then switched off.
        ui::push(pageId); ui::push(setId);
        auto statusOf = [&](const char* name) { return ui::get(setId).items[rowOf(setId, name) + 1].value(); };
        auto logHas = [&](const char* text) { for (auto& l : logs) if (l.find(text) != std::string::npos) return true; return false; };
        gA.boomTick = true;
        const size_t notes0 = notes.size();
        frames(1);
        CHECK(statusOf("Fake Addon") == "Active" && logHas("addon test.fake faulted in tick"), "one fault is logged and the addon keeps running");
        frames(1);
        CHECK(statusOf("Fake Addon") == "Active", "two faults inside the window are still fine");
        const int shutdowns0 = gA.shutdowns;
        frames(1);
        CHECK(statusOf("Fake Addon") == "Faulted", "the third fault switches it off");
        CHECK(gA.shutdowns == shutdowns0, "a faulted addon is not asked to shut down");
        CHECK(notes.size() > notes0 && notes.back().find("switched off after 3 faults") != std::string::npos, "the user is told once");
        { const int t = gA.ticks; frames(3); CHECK(gA.ticks == t, "a faulted addon is not ticked"); }
        { util::Ini f; addons::writeSettings(f); CHECK(f.get("addon_disabled").find("test.fake") != std::string::npos, "it stays off after a restart (saved by id)"); }
        { const int r = rowOf(setId, "Fake Addon"); CHECK(r >= 0 && ui::get(setId).items[r + 2].label == "    Last error" && ui::get(setId).items[r + 2].value().find("tick") == 0, "its last error is shown (%s)", ui::get(setId).items[r + 2].value().c_str()); }
        { addons::Module twin{fakeInfo, fakeInit, nullptr, 0x7050, "fake-copy.asi"};
          const int inits0 = gA.inits;
          CHECK(!addons::load(twin) && gA.inits == inits0, "a second copy with a faulted addon's id is refused too"); }
        gA.boomTick = false;
        flip("Fake Addon", true);
        CHECK(statusOf("Fake Addon") == "Active", "switching it on again starts it fresh");
        { const int t = gA.ticks; frames(3); CHECK(gA.ticks > t, "and it is ticked again"); }
        gA.slowTick = true;
        frames(2);
        CHECK(logHas("addon test.fake: tick took 20.0 ms (limit 5 ms)"), "a slow callback is logged");
        { int n = 0; for (auto& l : logs) n += l.find("tick took") != std::string::npos; CHECK(n == 1, "and only once in 10 seconds (%d lines)", n); }
        gA.slowTick = false;
        { util::Ini lim; lim.set("addon_fault_limit", "99"); lim.set("addon_fault_window", "1"); lim.set("addon_slow_ms", "-3"); addons::readSettings(lim);
          util::Ini out; addons::writeSettings(out);
          CHECK(out.get("addon_fault_limit") == "10" && out.get("addon_fault_window") == "5" && out.get("addon_slow_ms") == "0", "the fault settings are clamped (%s, %s, %s)", out.get("addon_fault_limit").c_str(), out.get("addon_fault_window").c_str(), out.get("addon_slow_ms").c_str()); }
        { util::Ini d; addons::readSettings(d); }
        ui::pop(); ui::pop();
        // The corners of the API.
        {
            addons::Module misc{miscInfo, miscInit, nullptr, 0x7400, "misc.asi"};
            CHECK(addons::load(misc), "a second addon loads next to the first");
            frames(2);
            ui::push(pageId);
            const int mpage = ui::get(pageId).items[rowOf2(pageId, "Misc Addon")].target;
            ui::push(mpage);
            auto& it = ui::get(mpage).items;
            CHECK(it[0].label.size() == 96 && it[0].desc.size() == 512, "a long label and description are cut to 96 and 512 (%zu, %zu)", it[0].label.size(), it[0].desc.size());
            CHECK(std::string(it[rowOf2(mpage, "Float")].fmt) == "%.2f", "a float format that isn't a float conversion falls back");
            CHECK(std::string(it[rowOf2(mpage, "Int %n")].fmt) == "%d", "a %%n format is refused");
            CHECK(std::string(it[rowOf2(mpage, "Int meters")].fmt) == "%d m", "a format with text around the number is kept");
            CHECK(std::string(it[rowOf2(mpage, "Int two")].fmt) == "%d", "two conversions fall back to one");
            CHECK(std::string(it[rowOf2(mpage, "Int wide")].fmt) == "%5d", "a width is kept");
            CHECK(std::string(it[rowOf2(mpage, "Int percent")].fmt) == "%d%%", "a literal %%%% next to the number is kept");
            CHECK(std::string(it[rowOf2(mpage, "Int huge width")].fmt) == "%d" && std::string(it[rowOf2(mpage, "Int star")].fmt) == "%d", "a width over two digits or a * width falls back");
            CHECK(rowOf2(mpage, "Int backwards") < 0, "an int with min above max is refused");
            CHECK(gM.bigList == 0 && gM.okList != 0, "a list of 129 options is refused, 128 is fine");
            CHECK(*it[rowOf2(mpage, "Many")].i == 127, "a list's initial index is clamped");
            CHECK(gM.menus33 == 29, "an addon can have 32 pages (%d more made)", gM.menus33);
            CHECK(gM.api->item_set_float(gM.api->context, gM.fl, 5.f) == KEROSENE_OK && *ui::get(mpage).items[rowOf2(mpage, "Float")].f == 1.f, "a float set from code is clamped");
            CHECK(gM.api->item_set_toggle(gM.api->context, gM.fl, 1) == KEROSENE_BAD_HANDLE, "setting the wrong kind of value is refused");
            ui::pop(); ui::pop();
            // 128 items shown at once; removing one frees a place (a list that changes often must not run out).
            KeroItem first = 0; int added = 0;
            for (int i = 0; i < 140; ++i) { KeroItem h = gM.api->add_action(gM.api->context, gM.many, "row", "", nullptr, nullptr); if (!first) first = h; added += h != 0; }
            CHECK(added == 128, "128 items fit on a page, then no more (%d)", added);
            CHECK(gM.api->item_remove(gM.api->context, first) == KEROSENE_OK && gM.api->add_action(gM.api->context, gM.many, "again", "", nullptr, nullptr) != 0, "a removed item frees a place");
            int cycles = 0;
            for (int i = 0; i < 5000; ++i) { KeroItem h = gM.api->add_action(gM.api->context, gM.m2, "cycle", "", nullptr, nullptr); if (!h) break; gM.api->item_remove(gM.api->context, h); ++cycles; }
            CHECK(cycles == 4096, "adding and removing an item works 4096 times on a page, then it must be reused (%d)", cycles);
            // Dynamic pages: a full page is emptied with menu_clear, items can be hidden, described again.
            CHECK(gM.api->add_action(gM.api->context, gM.m2, "full", "", nullptr, nullptr) == 0, "a page with every slot used takes no more");
            const KeroItem keep = gM.api->add_action(gM.api->context, gM.many, "x", "", nullptr, nullptr);
            CHECK(gM.api->menu_clear(gM.api->context, gM.m2) == KEROSENE_OK, "menu_clear works");
            const KeroItem a1 = gM.api->add_action(gM.api->context, gM.m2, "Alpha", "first", nullptr, nullptr);
            const KeroItem a2 = gM.api->add_action(gM.api->context, gM.m2, "Beta", "second", nullptr, nullptr);
            CHECK(a1 != 0 && a2 != 0, "and the page takes items again");
            gM.api->menu_clear(gM.api->context, gM.m2);
            CHECK(gM.api->item_remove(gM.api->context, a1) == KEROSENE_BAD_HANDLE && gM.api->item_set_label(gM.api->context, a2, "no") == KEROSENE_BAD_HANDLE, "the handles of cleared items stop working");
            CHECK(gM.api->add_action(gM.api->context, gM.m2, "again", "", nullptr, nullptr) != a1, "and a new item doesn't get an old handle");
            (void)keep;
            ui::push(pageId);
            const int mp = ui::get(pageId).items[rowOf2(pageId, "Misc Addon")].target;
            ui::push(mp);
            const int second = ui::get(mp).items[rowOf2(mp, "To second")].target;
            ui::push(second);
            const KeroItem row1 = gM.api->add_action(gM.api->context, gM.m2, "Row One", "one", nullptr, nullptr);
            const KeroItem row2 = gM.api->add_toggle(gM.api->context, gM.m2, "Row Two", "two", 0, nullptr, nullptr);
            frames(2);
            CHECK(rowOf2(second, "Row One") >= 0 && rowOf2(second, "Row Two") >= 0 && rowOf2(second, "again") >= 0, "new items show on the page that is open");
            gM.api->item_set_visible(gM.api->context, row1, 0);
            frames(2);
            CHECK(rowOf2(second, "Row One") < 0 && rowOf2(second, "Row Two") >= 0, "a hidden item is not shown");
            gM.api->item_set_visible(gM.api->context, row1, 1);
            frames(2);
            CHECK(rowOf2(second, "Row One") >= 0, "and shows again");
            gM.api->item_set_description(gM.api->context, row2, "changed");
            frames(2);
            CHECK(ui::get(second).items[rowOf2(second, "Row Two")].desc == "changed", "a description can change");
            gM.api->menu_clear(gM.api->context, gM.m2);
            frames(2);
            CHECK(ui::get(second).items.empty(), "clearing the open page empties it at once");
            ui::pop(); ui::pop(); ui::pop();
            // Notifications and log lines are rate limited.
            const size_t n0 = notes.size();
            for (int i = 0; i < 10; ++i) gM.api->notify(gM.api->context, "spam");
            CHECK(notes.size() == n0 + 1, "ten notifications in one go show one (%zu)", notes.size() - n0);
            frames(40);
            gM.api->notify(gM.api->context, "later");
            CHECK(notes.size() == n0 + 2, "and the next one a moment later shows");
            for (int i = 0; i < 100; ++i) gM.api->log(gM.api->context, KEROSENE_LOG_INFO, "spam line");
            { int n = 0; for (auto& l : logs) n += l.find("addon test.misc: spam line") != std::string::npos; CHECK(n == 40, "100 log lines in one go write 40 (%d)", n); }
            // A hidden first page leaves the Addons page without a link; unregistering stops everything.
            ui::push(pageId);
            CHECK(ui::get(pageId).items[rowOf2(pageId, "Misc Addon")].type == ui::Type::Link, "the Addons page links to the addon's first page");
            gM.api->menu_set_visible(gM.api->context, gM.m1, 0);
            ui::refresh();
            CHECK(ui::get(pageId).items[rowOf2(pageId, "Misc Addon")].type == ui::Type::Info, "a hidden first page is not linked");
            ui::pop();
            gM.unregisterResult = gM.api->unregister_addon(gM.api->context);
            CHECK(gM.unregisterResult == KEROSENE_OK && gM.api->add_action(gM.api->context, gM.m2, "x", "", nullptr, nullptr) == 0, "after unregister_addon nothing is accepted");
            ui::push(pageId);
            CHECK(ui::get(pageId).items[rowOf2(pageId, "Misc Addon")].value() == "gone", "and the Addons page says it is gone");
            ui::pop();
        }
        // An addon whose init fails stays listed, says why, and can be tried again.
        {
            addons::Module bad{failInfo, failInit, nullptr, 0x7500, "failing.asi"};
            CHECK(!addons::load(bad) && gFailInits == 1, "an addon whose init fails is not loaded");
            ui::push(pageId);
            const int setId2 = addons::settingsMenu();
            ui::push(setId2);
            const int r = rowOf2(setId2, "Failing Addon");
            CHECK(r >= 0 && ui::get(setId2).items[r + 1].value() == "Failed" && ui::get(setId2).items[r + 2].value() == "init returned 1", "it is listed as Failed with the reason");
            { auto& t = ui::get(setId2).items[r]; *t.b = false; t.fn(); frames(2); }
            { auto& t = ui::get(setId2).items[rowOf2(setId2, "Failing Addon")]; *t.b = true; t.fn(); frames(2); }
            CHECK(gFailInits == 2, "switching it on tries again (%d)", gFailInits);
            ui::pop(); ui::pop();
        }
        // The limits are settings: the Limits page changes them at once, and they are saved clamped.
        {
            ui::push(pageId);
            const int setId3 = addons::settingsMenu();
            ui::push(setId3);
            const int limId = ui::get(setId3).items[rowOf2(setId3, "Limits")].target;
            ui::push(limId);
            auto setLimit = [&](const char* label, int v) { auto& t = ui::get(limId).items[rowOf2(limId, label)]; *t.i = v; t.fn(); };
            CHECK(rowOf2(limId, "Max Pending Jobs") >= 0 && rowOf2(limId, "Max Items Per Page") >= 0 && rowOf2(limId, "Max Pages Per Addon") >= 0 &&
                  rowOf2(limId, "Max Event Subscriptions") >= 0 && rowOf2(limId, "Max Queued Events") >= 0 && rowOf2(limId, "Notification Interval") >= 0 && rowOf2(limId, "Log Lines Per 10 s") >= 0,
                  "Addon Settings > Limits has every limit");
            setLimit("Max Items Per Page", 8);
            const KeroMenu lm = gA.api->menu_create(gA.api->context, "Limit test");
            int made = 0;
            for (int i = 0; i < 12; ++i) made += gA.api->add_action(gA.api->context, lm, "row", "", nullptr, nullptr) != 0;
            CHECK(made == 8, "Max Items Per Page 8: eight items fit (%d)", made);
            { int n = 0; for (auto& l : logs) n += l.find("addon test.fake: the limit for items per page is reached") != std::string::npos; CHECK(n == 1, "and the limit is logged once (%d)", n); }
            setLimit("Max Pages Per Addon", 1);
            CHECK(gA.api->menu_create(gA.api->context, "one more") == 0, "Max Pages Per Addon 1: no more pages");
            setLimit("Max Event Subscriptions", 1);
            CHECK(gA.api->subscribe(gA.api->context, KEROSENE_EVENT_MENU_OPENED, fakeEvent, nullptr) == 0, "Max Event Subscriptions 1: no more subscriptions");
            setLimit("Notification Interval", 0);
            const size_t n0 = notes.size();
            for (int i = 0; i < 10; ++i) gA.api->notify(gA.api->context, "free");
            CHECK(notes.size() == n0 + 10, "Notification Interval 0: every notification shows (%zu)", notes.size() - n0);
            setLimit("Log Lines Per 10 s", 5);
            for (int i = 0; i < 50; ++i) gA.api->log(gA.api->context, KEROSENE_LOG_INFO, "limited line");
            { int n = 0; for (auto& l : logs) n += l.find("addon test.fake: limited line") != std::string::npos; CHECK(n == 5, "Log Lines Per 10 s 5: five lines written (%d)", n); }
            { util::Ini x; x.set("addon_max_items", "99999"); x.set("addon_max_pages", "0"); x.set("addon_max_subscriptions", "-4"); x.set("addon_max_events", "1"); x.set("addon_notify_ms", "999999"); x.set("addon_log_lines", "0");
              addons::readSettings(x); util::Ini o; addons::writeSettings(o);
              CHECK(o.get("addon_max_items") == "512" && o.get("addon_max_pages") == "1" && o.get("addon_max_subscriptions") == "1" && o.get("addon_max_events") == "16" && o.get("addon_notify_ms") == "5000" && o.get("addon_log_lines") == "5",
                    "the limits are clamped when read"); }
            { util::Ini d; addons::readSettings(d); }  // back to the defaults
            ui::pop(); ui::pop(); ui::pop();
        }
        // Saved values: kept in values.ini, restored after a restart (switched off and on), and the user can turn it off.
        {
            addons::Module sm{savedInfo, savedInit, nullptr, 0x7900, "saved.asi"};
            CHECK(addons::load(sm), "an addon with saved items loads (an action can't be saved)");
            frames(2);
            CHECK(gS.calls == 0, "nothing saved yet: no callback at start");
            ui::push(pageId);
            const int sp = ui::get(pageId).items[rowOf2(pageId, "Saved Addon")].target;
            ui::push(sp);
            { auto& t = ui::get(sp).items[rowOf2(sp, "Saved Toggle")]; *t.b = true; t.fn(); }
            { auto& t = ui::get(sp).items[rowOf2(sp, "Saved Int")]; *t.i = 8; t.fn(); }
            { auto& t = ui::get(sp).items[rowOf2(sp, "Saved Float")]; *t.f = 0.25f; t.fn(); }
            gS.api->item_set_list(gS.api->context, gS.l, 2);
            gS.api->item_set_text(gS.api->context, gS.x, "kept text");
            frames(200);
            std::string file;
            { char dir[512] = {}; gS.api->get_data_dir(gS.api->context, dir, sizeof dir);
              std::string path = std::string(dir) + "values.ini"; for (char& c : path) if (c == '\\') c = '/';
              if (FILE* f = fopen(path.c_str(), "rb")) { char buf[2000]; size_t n = fread(buf, 1, sizeof buf - 1, f); buf[n] = 0; file = buf; fclose(f); } }
            CHECK(file.find("Saved Page/Saved Toggle=1") != std::string::npos && file.find("Saved Page/Saved Int=8") != std::string::npos &&
                  file.find("Saved Page/Saved List=2") != std::string::npos && file.find("Saved Page/Saved Text=kept text") != std::string::npos &&
                  file.find("Saved Page/Saved Float=0.25") != std::string::npos && file.find("Not Saved") == std::string::npos, "changed values are written to values.ini");
            ui::pop(); ui::pop();
            // "Restart": switch it off and on (a fresh record runs init again).
            ui::push(pageId);
            const int setId5 = addons::settingsMenu();
            ui::push(setId5);
            auto toggle = [&](const char* name, bool on) { auto& t = ui::get(setId5).items[rowOf2(setId5, name)]; *t.b = on; t.fn(); frames(3); };
            toggle("Saved Addon", false);
            gS.calls = 0; gS.gotT = gS.gotI = gS.gotL = -1; gS.gotX.clear();
            toggle("Saved Addon", true);
            frames(2);
            CHECK(gS.gotT == 1 && gS.gotI == 8 && gS.gotL == 2 && gS.gotF == 0.25f && gS.gotX == "kept text" && gS.calls == 5, "saved values are given back to the addon's callbacks (%d calls)", gS.calls);
            ui::pop();
            ui::push(pageId);
            const int sp2 = ui::get(pageId).items[rowOf2(pageId, "Saved Addon")].target;
            ui::push(sp2);
            CHECK(*ui::get(sp2).items[rowOf2(sp2, "Saved Int")].i == 8 && ui::get(sp2).items[rowOf2(sp2, "Saved Text")].value() == "kept text", "and shown on the page");
            ui::pop(); ui::pop();
            // The user's switch: off means the addon's own defaults and nothing written.
            toggle("Save Addon Values", false);
            toggle("Saved Addon", false);
            gS.calls = 0;
            toggle("Saved Addon", true);
            frames(2);
            CHECK(gS.calls == 0, "with Save Addon Values off nothing is restored");
            toggle("Save Addon Values", true);
            ui::pop(); ui::pop();
        }
        // The data folder.
        {
            char dir[512] = {};
            CHECK(gA.api->get_data_dir(gA.api->context, dir, sizeof dir) == KEROSENE_OK, "get_data_dir answers");
            const std::string d = dir;
            CHECK(d.find("addons\\test.fake\\") != std::string::npos && d.back() == '\\', "it is the addon's own folder (%s)", dir);
            char tiny[6] = "zzzzz";
            CHECK(gA.api->get_data_dir(gA.api->context, tiny, sizeof tiny) == KEROSENE_LIMIT && tiny[0] == 0, "a buffer that is too small is refused");
            CHECK(gA.api->get_data_dir(gA.api->context, nullptr, 10) == KEROSENE_BAD_ARG, "no buffer is refused");
            addons::Module dots{dotsInfo, fakeInit, nullptr, 0x7600, "dots.asi"}, dots2{dotsInfo2, fakeInit, nullptr, 0x7700, "dots2.asi"};
            CHECK(!addons::load(dots) && !addons::load(dots2), "an id that could leave the folder (.. or a..b) is refused");
        }
        // More events and the state query.
        {
            addons::event(KEROSENE_EVENT_EFFECTS_OFF); addons::event(KEROSENE_EVENT_DATA_RELOADED);
            addons::teleported(Vector3{12.f, 3.f, 4.f}, false);
            frames(2);
            CHECK(gOff == 1 && gReload == 1 && gTele == 1 && gTeleX == 12.f, "effects off, data reloaded and teleported events arrive (%d %d %d)", gOff, gReload, gTele);
            ui::settings.cleanMode = true; frames(2);
            CHECK(gClean == 1 && (gA.api->get_state(gA.api->context) & KEROSENE_STATE_CLEAN_MODE), "clean mode on: event and state flag");
            ui::settings.cleanMode = false; frames(2);
            CHECK(gClean == 0 && !(gA.api->get_state(gA.api->context) & KEROSENE_STATE_CLEAN_MODE), "clean mode off: event and flag cleared");
            ui::close(); frames(2);
            CHECK(!(gA.api->get_state(gA.api->context) & KEROSENE_STATE_MENU_OPEN), "the state says the menu is closed");
            ui::open(); frames(2);
            CHECK(gA.api->get_state(gA.api->context) & KEROSENE_STATE_MENU_OPEN, "and open");
        }
        // Vehicles, peds and scenarios from addons.
        {
            auto count = [](models::Kind k, const char* cat, const char* name) {
                int n = 0;
                for (auto& m : models::list(k)) n += m.category == cat && m.name == name;
                return n;
            };
            addons::Module dm{dataInfo, dataInit, nullptr, 0x7800, "data.asi"};
            addons::load(dm);
            char dir[512] = {};
            gD->get_data_dir(gD->context, dir, sizeof dir);
            {
                const KeroMenu hm = gD->menu_create(gD->context, "Heading test");
                gD->add_header(gD->context, hm, "Section");
                gD->add_header(gD->context, hm, "");
                gD->add_header(gD->context, hm, nullptr);
                gD->add_action(gD->context, hm, "Item", "", nullptr, nullptr);
                const KeroItem nameItem = gD->add_text_input(gD->context, hm, "Name", "A name.", "Type a name:", "", onTyped, nullptr);
                ui::push(pageId);
                const int pg = ui::get(pageId).items[rowOf2(pageId, "Data Addon")].target;
                ui::push(pg);
                auto& it = ui::get(pg).items;
                CHECK(it.size() == 5 && it[0].label == "---- Section ----" && it[1].label == "--------" && it[2].label == "--------" && it[3].label == "Item", "headings and separators are shown");

                // A text input: selecting it opens the prompt, confirming calls the addon and shows the value.
                const int nr = rowOf2(pg, "Name");
                CHECK(nr >= 0 && ui::get(pg).items[nr].value() == "(empty)", "a text input shows (empty) before anything is typed");
                ui::get(pg).items[nr].fn();
                CHECK(ui::textInputActive(), "selecting it opens the text prompt");
                simType("ab"); simTap(VK_RETURN); frames(2);
                CHECK(std::string(gTyped) == "ab" && ui::get(pg).items[rowOf2(pg, "Name")].value() == "ab", "the typed text reaches the addon and is shown (%s)", gTyped);
                gTyped[0] = 0;
                CHECK(gD->item_set_text(gD->context, nameItem, "set by code") == KEROSENE_OK && gD->item_set_text(gD->context, nameItem, nullptr) == KEROSENE_BAD_HANDLE, "item_set_text changes the text");
                frames(2);
                CHECK(ui::get(pg).items[rowOf2(pg, "Name")].value() == "set by code" && gTyped[0] == 0, "and doesn't call the addon");
                ui::get(pg).items[rowOf2(pg, "Name")].fn();
                simTap(VK_ESCAPE); frames(2);
                CHECK(!ui::textInputActive() && ui::get(pg).items[rowOf2(pg, "Name")].value() == "set by code", "cancelling changes nothing");
                ui::pop(); ui::pop();
            }
            {   // A text input far down a long page (past the first block of the item list) still reaches the addon.
                const KeroMenu lp = gD->menu_create(gD->context, "Long page");
                for (int i = 0; i < 70; ++i) gD->add_action(gD->context, lp, "filler", "", nullptr, nullptr);
                gD->add_text_input(gD->context, lp, "Deep Name", "", nullptr, "", onTyped, nullptr);
                gD->add_link(gD->context, gD->menu_create(gD->context, "unused"), "x", "", lp);
                ui::push(pageId);
                const int pg = ui::get(pageId).items[rowOf2(pageId, "Data Addon")].target;
                int lpUi = -1;
                for (int id = pg; id < pg + 8 && lpUi < 0; ++id) if (ui::get(id).title == "Long page") lpUi = id;
                CHECK(lpUi >= 0, "the long page exists");
                ui::push(lpUi);
                const int r = rowOf2(lpUi, "Deep Name");
                gTyped[0] = 0;
                ui::get(lpUi).items[r].fn();
                simType("deep"); simTap(VK_RETURN); frames(2);
                CHECK(std::string(gTyped) == "deep" && ui::get(lpUi).items[rowOf2(lpUi, "Deep Name")].value() == "deep", "a text input after 70 items works (%s)", gTyped);
                gTyped[0] = 0;
                ui::pop(); ui::pop();
            }
            auto write = [&](const char* file, const char* text) { std::string path = std::string(dir) + file; for (char& c : path) if (c == '\\') c = '/'; FILE* f = fopen(path.c_str(), "wb"); if (f) { fputs(text, f); fclose(f); } };
            // The sim maps backslashes itself; make sure the folder exists on disk the same way.
            write("vehicles.txt", "# mine\nShowroom|filecar|0x1111\nplaincar\nBad|evil|0x2222|preset=1\n");
            write("peds.txt", "Crowd|fileped\n");
            write("scenarios.txt", "File Scenario|0x4242\n");
            write("locations.txt", "P1|100|200|0|Leonida|Vice|Cafes||\"File Cafe\"|Downtown\nbroken|1|2\n");
            CHECK(gD->add_location(gD->context, "Api Spot", 10.f, 20.f, 0.f, "Leonida", nullptr, "Spots") == KEROSENE_OK, "add_location accepts a place");
            CHECK(gD->add_location(gD->context, "bad|name", 1.f, 2.f, 3.f, nullptr, nullptr, nullptr) == KEROSENE_BAD_ARG && gD->add_location(gD->context, "Nan", NAN, 2.f, 3.f, nullptr, nullptr, nullptr) == KEROSENE_BAD_ARG, "a bad name or a NaN position is refused");
            CHECK(gD->add_data(gD->context, KEROSENE_DATA_VEHICLE, "Garage", "apicar", 0) == KEROSENE_OK, "add_data accepts a vehicle");
            CHECK(gD->add_data(gD->context, KEROSENE_DATA_PED, nullptr, "apiped", 0xAB) == KEROSENE_OK, "a ped without a category");
            CHECK(gD->add_data(gD->context, KEROSENE_DATA_SCENARIO, nullptr, "Api Scenario", 0x77) == KEROSENE_OK, "a scenario");
            CHECK(gD->add_data(gD->context, 9, "x", "y", 0) == KEROSENE_BAD_ARG && gD->add_data(gD->context, 0, "a|b", "y", 0) == KEROSENE_BAD_ARG &&
                  gD->add_data(gD->context, 0, "c", "bad|name", 0) == KEROSENE_BAD_ARG && gD->add_data(gD->context, 0, "c", "", 0) == KEROSENE_BAD_ARG &&
                  gD->add_data(gD->context, 0, "c", nullptr, 0) == KEROSENE_BAD_ARG, "a bad kind, a | in a name or no name is refused");
            frames(2);
            CHECK(count(models::VEHICLES, "Data Addon: Garage", "apicar") == 1, "a vehicle shows under \"Addon: Category\"");
            CHECK(count(models::PEDS, "Data Addon: Other", "apiped") == 1, "a ped without a category goes to Other");
            CHECK(count(models::VEHICLES, "Data Addon: Garage", "apicar") == 1 && addons::dataLines(2).size() >= 1, "scenarios are listed too");
            // Files are read when the addon starts, so switch it off and on again.
            ui::push(pageId);
            const int setId4 = addons::settingsMenu();
            ui::push(setId4);
            CHECK(locations::ids("Data Addon: Spots").size() == 1, "a place added with add_location is listed");
            { auto& t = ui::get(setId4).items[rowOf2(setId4, "Data Addon")]; *t.b = false; t.fn(); frames(2); }
            CHECK(count(models::VEHICLES, "Data Addon: Garage", "apicar") == 0 && addons::dataLines(0).empty(), "a switched off addon's vehicles are gone");
            CHECK(locations::ids("Data Addon:").empty(), "and so are its locations");
            { auto& t = ui::get(setId4).items[rowOf2(setId4, "Data Addon")]; *t.b = true; t.fn(); frames(2); }
            CHECK(count(models::VEHICLES, "Data Addon: Showroom", "filecar") == 1 && count(models::VEHICLES, "Data Addon: Other", "plaincar") == 1, "vehicles.txt in the addon's folder is read");
            CHECK(count(models::VEHICLES, "Data Addon: Bad", "evil") == 1, "a vehicle line with a 4th column is kept without it");
            for (auto& m : models::list(models::VEHICLES)) if (m.name == "evil") CHECK(m.setup.empty(), "and its setup is not applied");
            CHECK(count(models::PEDS, "Data Addon: Crowd", "fileped") == 1, "peds.txt is read");
            bool scen = false;
            for (auto& l : addons::dataLines(2)) scen |= l == "File Scenario|0x4242";
            CHECK(scen, "scenarios.txt is read");
            { auto all = locations::ids("Data Addon:");
              CHECK(all.size() == 1 && all[0] == "test.data:P1", "locations.txt is read, a broken line skipped, the id is prefixed with the addon (%zu)", all.size());
              CHECK(locations::ids("Data Addon: Cafes").size() == 1, "its category shows as \"Addon: Category\""); }
            ui::pop(); ui::pop(); ui::pop();
            // A built-in model can't be replaced: only categories with the addon's name are added.
            bool clash = false;
            for (auto& m : models::list(models::VEHICLES)) if (m.category.rfind("Data Addon: ", 0) != 0 && m.name == "filecar") clash = true;
            CHECK(!clash, "the addon's models never land in a built-in category");
        }
        std::vector<uint64_t> present;
        addons::reap(present);
        CHECK(true, "reap with the module gone does not crash");
        const int before = gA.ticks;
        frames(3);
        CHECK(gA.ticks == before, "a gone addon is no longer ticked");
        ui::push(pageId);
        CHECK(find(pageId, "Fake Addon") >= 0 && ui::get(pageId).items[find(pageId, "Fake Addon")].value() == "gone", "the Addons page shows it as gone");
        ui::pop();
    }

#undef CHECK
}
