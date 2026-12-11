// Kerosene - no trackers on spawned vehicles (0.9.2).
//
// Why spawned cars came with trackers: in GTA VI a tracker is a vehicle part like a rim or a lightbar. It sits in a
// factory preset's part list (vehicleinfo.zmt), so a car built from that preset comes out tracked. 584 of the game's
// 3,344 presets fit one (integrated_tracker 344, advanced_tracker 179, military_tracker 61): every police preset,
// most of the expensive cars (Banshee, Carbonizzare, Cavalcade...), the military ones. A spawn gets one of its
// model's presets at random, and Police & Service rows apply a police preset, so many spawns were tracked.
// research/vehicles/tracker_presets.py lists them (tracker_presets.inc).
//
// What Kerosene does with every vehicle it makes (and Vehicle Modifications > Remove Tracker with the one you're in):
//   1. look: the tracker slot through the game's own part reader (vmods), and the car's mod items (vpresets);
//   2. take it off with the game's own remove-part native, as the game's scripts do (Pay 'n' Spray):
//      0xBAF45734DD937C4E (vehicle, item) with each tracker item and the slot name "tracker";
//   3. look again. Still tracked, or no way to tell and its kit has tracked presets: a plain spawn is put on one of
//      its model's tracker-free presets (_APPLY_VEHICLE_PRESET_BY_HASH, checked in game for the police versions),
//      then 2 again. A police / captured version keeps its preset (that's the version you asked for): 2 only;
//   4. look again 1.5 s and 5 s later, in case the game fitted it late; tracked again: back to 2.
// Nothing here waits: one step per frame at most, on the UI fiber (vehicles::tick).
#include "kerosene.h"

#include <algorithm>
#include <iterator>

namespace vtrackers {
namespace {
#include "tracker_presets.inc"

constexpr uint64_t kRemovePart = 0xBAF45734DD937C4Eull;   // (vehicle, item): the game scripts take trackers off with it
constexpr uint32_t kSlot = 0x8C570222u;                    // joaat("tracker"): the slot, and a name the scripts pass too
// basic_tracker, integrated_tracker, advanced_tracker, military_tracker, and the fifth VISE lists (name unknown)
constexpr uint32_t kItems[] = {0x8BC8BE8Du, 0x3A402C7Eu, 0xBCD8A25Fu, 0x6CFDDD3Eu, 0x2147F71Cu};

bool isTrackerItem(uint32_t h) { return std::find(std::begin(kItems), std::end(kItems), h) != std::end(kItems); }
bool inSorted(const uint32_t* b, const uint32_t* e, uint32_t h) { return std::binary_search(b, e, h); }
bool trackerPreset(uint32_t p) { return inSorted(std::begin(kTrackerPresets), std::end(kTrackerPresets), p); }
bool cleanPreset(uint32_t p) { return inSorted(std::begin(kCleanPresets), std::end(kCleanPresets), p); }

struct Job {
    Vehicle v;
    bool fixed = false;     // a police / captured version: never change its preset
    bool loud = false;      // say how it went (Vehicle Modifications > Remove Tracker)
    std::string label;
    int step = 0;           // 0 look, 1 look after taking it off, 2 late look
    double at = 0;          // when the next step runs
    int removes = 0, swaps = 0, late = 0;
    bool sawInItems = false;  // the tracker showed in the car's mod items: gone from them after a removal counts as off
    bool told = false;        // loud: said once
};
std::vector<Job> g_jobs;
bool g_on = true;

std::string nameOf(const Vehicle& v) {  // the model name (joaat'd for kModelClean)
    const models::Model* m = models::find(models::VEHICLES, game::modelOf(v));
    return m ? m->name : util::fmt("0x%016llX", (unsigned long long)game::modelOf(v));
}
std::string prettyOf(const Vehicle& v) {
    const models::Model* m = models::find(models::VEHICLES, game::modelOf(v));
    return m ? models::prettyName(m->name) : std::string("this vehicle");
}

void removeAll(const Vehicle& v, uint32_t seen) {
    if (!game::exists(v) || !game::nativeOk(kRemovePart)) return;
    if (seen && !isTrackerItem(seen) && seen != kSlot) vh::invoke<void>(kRemovePart, v, uint64_t(seen));  // what the slot held
    for (uint32_t item : kItems) vh::invoke<void>(kRemovePart, v, uint64_t(item));
    vh::invoke<void>(kRemovePart, v, uint64_t(kSlot));
}

// A tracker-free preset for this car: one of its own kit's (keeps its look closest), else any of its model's. Never
// one the game draws without a body (vpresets::bodyless) for a plain car.
uint32_t cleanFor(const Vehicle& v, uint32_t salt) {
    std::vector<uint32_t> c;
    for (uint32_t p : vpresets::possible(v)) if (cleanPreset(p) && !vpresets::bodyless(p)) c.push_back(p);
    if (c.empty()) {
        const uint32_t m = util::joaat(nameOf(v).c_str());
        for (const ModelPreset& mp : kModelClean) if (mp.model == m && !vpresets::bodyless(mp.preset)) c.push_back(mp.preset);
    }
    return c.empty() ? 0 : c[salt % c.size()];
}

bool kitMayTrack(const Vehicle& v) {
    for (uint32_t p : vpresets::possible(v)) if (trackerPreset(p)) return true;
    return false;
}

void finish(const Job& j, const char* how) {
    util::log("trackers: %s (%s): %s", j.label.c_str(), nameOf(j.v).c_str(), how);
}
}  // namespace

Look look(const Vehicle& v) {
    Look r;
    if (!game::exists(v)) return r;
    vmods::Info info;
    uint32_t item = 0;
    if (vmods::inspect(v, &info) && vmods::slot(info, kSlot, &item) && item != kSlot) {
        r.known = true;
        r.item = item;
    }
    if (!r.item)
        for (uint32_t i : vpresets::items(v))
            if (isTrackerItem(i)) { r.known = true; r.item = i; r.fromItems = true; break; }
    return r;
}

void watch(const Vehicle& v, bool fixedVersion, const std::string& label, bool loud) {
    if (!game::exists(v) || (!g_on && !loud)) return;
    g_jobs.erase(std::remove_if(g_jobs.begin(), g_jobs.end(), [&](const Job& j) { return j.v == v; }), g_jobs.end());
    Job j;
    j.v = v;
    j.fixed = fixedVersion;
    j.loud = loud;
    j.label = label.empty() ? prettyOf(v) : label;
    j.at = util::now() + (loud ? 0.0 : 0.1);  // a new car's parts are set up in its first frames
    g_jobs.push_back(j);
}

bool& enabled() { return g_on; }

void tick(double now) {
    for (size_t i = 0; i < g_jobs.size();) {
        Job& j = g_jobs[i];
        bool done = !game::exists(j.v);
        if (!done && now >= j.at) {
            Look l = look(j.v);
            if (l.fromItems) j.sawInItems = true;
            // Seen in its mod items before, and not there now after a removal: off (the slot reader may not work here).
            if (!l.known && j.sawInItems && j.step != 0) l.known = true;
            const bool tracked = l.item != 0;
            if (j.step == 0 || j.step == 2) {  // a look before anything was done, or a late look
                if (l.known && !tracked) {
                    if (j.step == 0 && j.loud && !j.told) util::notify("%s has no tracker", j.label.c_str());
                    j.told = true;
                    if (j.late < 2) {
                        j.at = now + (j.late++ ? 3.5 : 1.5);
                        j.step = 2;
                    } else {
                        finish(j, j.removes ? "tracker off, still off 5 s later" : "no tracker");
                        done = true;
                    }
                } else if (!l.known && j.step == 0 && !j.loud && !kitMayTrack(j.v)) {
                    // The slot can't be read, and no preset of its kit has a tracker: nothing to take off.
                    finish(j, "no preset of its kit has a tracker");
                    done = true;
                } else if (j.removes >= 4) {
                    finish(j, util::fmt("the game keeps putting tracker 0x%08X back", l.item).c_str());
                    done = true;
                } else {
                    if (tracked) util::log("trackers: %s: tracker 0x%08X fitted%s", j.label.c_str(), l.item, j.step == 2 ? " again" : "");
                    removeAll(j.v, l.item);
                    ++j.removes;
                    j.step = 1;
                    j.at = now + 0.25;
                }
            } else {  // step 1: after a removal (and maybe a preset change)
                if (l.known && !tracked) {
                    if (j.loud && !j.told) util::notify(j.swaps ? "Tracker removed from %s (now on a tracker-free preset)" : "Tracker removed from %s", j.label.c_str());
                    j.told = true;
                    util::log("trackers: %s: tracker off%s", j.label.c_str(), j.swaps ? " (tracker-free preset)" : "");
                    j.step = 2;   // late looks at +1.5 s and +5 s
                    j.late = 1;
                    j.at = now + 1.5;
                } else if (!j.fixed && j.swaps == 0 && (tracked || kitMayTrack(j.v))) {
                    // Still on, or no way to tell on a kit that has tracked presets: a tracker-free preset of its model.
                    const uint32_t p = cleanFor(j.v, uint32_t(j.v.a ^ (j.v.a >> 32)));
                    ++j.swaps;
                    if (p && vpresets::apply(j.v, p)) {
                        util::log("trackers: %s: %s, tracker-free preset 0x%08X put on", j.label.c_str(),
                                  tracked ? "the remove call left it on" : "the slot can't be read here", p);
                        removeAll(j.v, 0);
                        j.at = now + 0.25;
                    } else {
                        util::log("trackers: %s: every preset of %s has a tracker; only the remove call is left", j.label.c_str(), nameOf(j.v).c_str());
                        j.at = now;  // look again next frame
                    }
                } else if (tracked && j.removes < 3) {
                    removeAll(j.v, l.item);
                    ++j.removes;
                    j.at = now + 0.5;
                } else {
                    if (tracked) {
                        finish(j, util::fmt("tracker 0x%08X stays on after %d tries%s", l.item, j.removes,
                                            isTrackerItem(l.item) ? "" : " (not a known tracker item: the slot reader may be off)").c_str());
                        if (isTrackerItem(l.item) || j.loud) util::notify("Couldn't remove the tracker from %s (the game refused)", j.label.c_str());
                    } else {
                        finish(j, j.swaps ? "on a tracker-free preset (the slot can't be read to confirm)"
                                          : "remove call made (the slot can't be read to confirm)");
                        if (j.loud) util::notify("Remove Tracker done on %s (this game build can't confirm it)", j.label.c_str());
                    }
                    done = true;
                }
            }
        }
        if (done) g_jobs.erase(g_jobs.begin() + long(i));
        else ++i;
    }
}

std::string status(const Vehicle& v) {
    if (!game::exists(v)) return std::string();
    const Look l = look(v);
    if (!l.known) return "?";
    return l.item ? "Fitted" : "None";
}

bool presetHasTracker(uint32_t preset) { return trackerPreset(preset); }

}  // namespace vtrackers
