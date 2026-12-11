// Kerosene - Vehicle Mods (0.10.2): live custom paint and nitrous for the vehicle you're in, through the game's own
// mod items. From pull request #23 by Marek-Codex (co-author: the paint catalog, the four-cell fit, nitrous), with
// natives and offsets from letilav0/VISE (MIT, static research of 1.0.2.1: docs/re-deep/vehicle-paints-cosmetics and
// vehicle-physics-controls, plugins/vise-menu/src/trainer.cpp).
//
// GTA VI has no GTA V-style colour setter: paint, liveries, tints and parts are mod items from the item database, in
// named slots (research\paint\NOTES.md). The game's scripts read a slot with 0x5F92584040AFFA8B (vehicle, slot) -> item,
// fit with 0xF8D9720AB9633C40 (vehicle, item, false: four cells) and take off with 0xBAF45734DD937C4E (vehicle, item).
//   Paint     the colour you pick is matched to the nearest of the game's ~4,000 paint items for that slot (the
//             catalog, vmods::paints), and fitted like the mod shop does: the item in the slot off, the new one on.
//             Primary in PAINT1 (0xFDB508CB), secondary in PAINT2 (0x96853611, else 0x32A87BF6). Live: every change of
//             a slider or a preset goes on at once. The car's own paint is remembered the first time, so Restore puts
//             it back.
//   Nitrous   NITROUS_BOOST_BASIC (0x587B20F4) in the BOOST slot (0xCF237743), as the shop fits it: fired while you
//             accelerate (L3, or the horn key on a keyboard). Unlimited keeps the bottle full: the powertrain's nitrous
//             natives (VISE): _HAS_NITROUS 0xCAC43A3DF62352DD (capacity > 0), _SET_NITROUS_LEVEL 0xF8608BD96BB7A1E7
//             (vehicle, 0..1), _OVERRIDE_NITROUS_CAPACITY 0x20040CD6E8318D64 (vehicle, capacity). A car without nitrous
//             gets the part while it's on (and loses it again when you turn it off or get out); if the part doesn't
//             take, a capacity of its own instead (put back to 0 the same way).
// A fit that doesn't show in the slot 0.4 s later is said once (the car may have no mod component: then the game
// ignores the calls). Everything on the UI fiber: menu actions and vcustom::tick.
#include "kerosene.h"

#include <iterator>

namespace vcustom {
namespace {
constexpr uint64_t kGetSlot = 0x5F92584040AFFA8Bull;
constexpr uint64_t kFit = 0xF8D9720AB9633C40ull;
constexpr uint64_t kRemove = 0xBAF45734DD937C4Eull;
constexpr uint64_t kHasNitrous = 0xCAC43A3DF62352DDull;
constexpr uint64_t kNitrousActive = 0x6A3A984C13B3B0E7ull;
constexpr uint64_t kSetNitrousLevel = 0xF8608BD96BB7A1E7ull;
constexpr uint64_t kNitrousCapacity = 0x20040CD6E8318D64ull;

constexpr uint32_t kSlotBoost = 0xCF237743u;
constexpr uint32_t kNitrousBasic = 0x587B20F4u;
constexpr uint32_t kSlotPrimary = 0xFDB508CBu;
constexpr uint32_t kSlotSecondary = 0x96853611u;
constexpr uint32_t kSlotSecondaryAlt = 0x32A87BF6u;
constexpr uint32_t kSlotThird = 0x5A3D8325u;
constexpr uint32_t kPaintSlots[] = {kSlotPrimary, kSlotSecondary, kSlotThird, kSlotSecondaryAlt};

struct Preset { const char* name; int r, g, b; };
constexpr Preset kPresets[] = {
    {"Crimson Red", 200, 20, 20},   {"Blaze Orange", 245, 100, 15}, {"Race Yellow", 245, 205, 25},
    {"Lime Green", 110, 225, 40},   {"Racing Green", 15, 95, 40},   {"Electric Cyan", 25, 205, 235},
    {"Ultra Blue", 20, 75, 225},    {"Royal Purple", 125, 35, 200}, {"Hot Pink", 245, 55, 155},
    {"Pure White", 240, 240, 240},  {"Metallic Silver", 165, 170, 178}, {"Graphite", 48, 52, 58},
    {"Midnight Black", 12, 12, 14},
};

int g_rgb[6] = {200, 20, 20, 12, 12, 14};  // primary R G B, secondary R G B
int g_preset = 0;
bool g_live = true;
bool g_unlimited = false;

// The car's own paint, the first time Kerosene changes it (one car at a time: the last one painted).
struct Original { Vehicle v; uint32_t items[4] = {}; bool known[4] = {}; };
Original g_original;

// A fit to check a moment later: it should show in its slot.
struct Check { Vehicle v; uint32_t slot = 0, item = 0; double at = 0; const char* what = ""; };
Check g_check;
bool g_saidNoTake = false;

// Unlimited Nitrous: what Kerosene gave the car it holds full, to take back when it stops.
Vehicle g_nitroCar;
bool g_nitroFitted = false;     // Kerosene fitted the part (the car had none)
bool g_nitroOverridden = false; // Kerosene gave it a capacity of its own
double g_nitroFitAt = 0, g_nextNitro = 0;

bool natives() { return game::nativeOk(kGetSlot) && game::nativeOk(kFit) && game::nativeOk(kRemove); }
bool nitrousNatives() { return game::nativeOk(kHasNitrous) && game::nativeOk(kSetNitrousLevel); }

// The item in a slot: the game's own reader first (vmods), else the native. Its result cell keeps the argument when it
// can't answer (research session 3): that's "unknown", not an item. -1: unknown.
int64_t readSlot(const Vehicle& v, uint32_t slot) {
    vmods::Info in;
    uint32_t item = 0;
    if (vmods::inspect(Entity(v), &in) && vmods::slot(in, slot, &item)) return item;
    if (!game::nativeOk(kGetSlot)) return -1;
    const uint32_t r = vh::invoke<uint32_t>(kGetSlot, v, uint64_t(slot));
    return r == slot ? -1 : int64_t(r);
}
void fit(const Vehicle& v, uint32_t item) { vh::invoke<void>(kFit, v, uint64_t(item), uint64_t(0)); }
void remove(const Vehicle& v, uint32_t item) { vh::invoke<void>(kRemove, v, uint64_t(item)); }

// Puts item in slot the way the mod shop does: what's there off first, then the new one on; then checks it.
void put(const Vehicle& v, uint32_t slot, uint32_t item, const char* what) {
    const int64_t cur = readSlot(v, slot);
    if (cur == int64_t(item)) return;
    if (cur > 0) remove(v, uint32_t(cur));
    fit(v, item);
    g_check = {v, slot, item, util::now() + 0.4, what};
}

Vehicle inVehicle() {
    const Vehicle v = game::vehicle();
    if (!game::exists(v)) {
        util::notify("Get in a vehicle first");
        return Vehicle{};
    }
    if (!natives()) {
        util::notify("This game build doesn't have the mod item natives");
        return Vehicle{};
    }
    return v;
}

void remember(const Vehicle& v) {
    if (g_original.v == v) return;
    g_original = Original{};
    g_original.v = v;
    for (size_t i = 0; i < std::size(kPaintSlots); ++i) {
        const int64_t it = readSlot(v, kPaintSlots[i]);
        g_original.known[i] = it >= 0;
        g_original.items[i] = it > 0 ? uint32_t(it) : 0;
    }
}

// The nearest paint for a slot, the secondary falling back to the other secondary slot.
const vmods::PaintItem* paintFor(uint32_t slot, int r, int g, int b) {
    const vmods::PaintItem* p = vmods::nearestPaint(slot, r, g, b);
    if (!p && slot == kSlotSecondary) p = vmods::nearestPaint(kSlotSecondaryAlt, r, g, b);
    return p;
}

bool paintSlot(const Vehicle& v, bool primary, const char* what) {
    const int* c = g_rgb + (primary ? 0 : 3);
    const vmods::PaintItem* p = paintFor(primary ? kSlotPrimary : kSlotSecondary, c[0], c[1], c[2]);
    if (!p) return false;
    remember(v);
    put(v, p->slot, p->item, what);
    util::log("vehicle mods: %s %d,%d,%d -> item %08X in %08X (%u,%u,%u)", what, c[0], c[1], c[2], p->item, p->slot, p->r, p->g, p->b);
    return true;
}

void paint(bool primary, bool secondary, bool loud) {
    const Vehicle v = inVehicle();
    if (!v.valid()) return;
    if (vmods::paints().empty()) return util::notify("The game's paint catalog can't be read on this build (see the log)");
    const bool a = primary && paintSlot(v, true, "primary");
    const bool b = secondary && paintSlot(v, false, "secondary");
    if (!loud) return;
    if (a && b) util::notify("Paint on");
    else if (a || b) util::notify(primary && secondary ? "Paint on (no matching paint for the other colour)" : "Paint on");
    else util::notify("No paint in the game's catalog for that slot");
}

void live(bool primary) {
    if (g_live && game::exists(game::vehicle())) paint(primary, !primary, false);
}

std::string nitrousState() {
    const Vehicle v = game::vehicle();
    if (!game::exists(v)) return std::string();
    if (!nitrousNatives()) return std::string("?");
    if (game::nativeOk(kNitrousActive) && vh::invoke<bool>(kNitrousActive, v)) return i18n::tr("Firing");
    return i18n::tr(vh::invoke<bool>(kHasNitrous, v) ? "Fitted" : "None");
}

// Takes back what Unlimited Nitrous gave a car.
void releaseNitro() {
    if (g_nitroCar.valid() && game::exists(g_nitroCar)) {
        if (g_nitroOverridden && game::nativeOk(kNitrousCapacity)) vh::invoke<void>(kNitrousCapacity, g_nitroCar, 0.0f);
        if (g_nitroFitted && natives() && readSlot(g_nitroCar, kSlotBoost) == int64_t(kNitrousBasic)) remove(g_nitroCar, kNitrousBasic);
    }
    g_nitroCar = Vehicle{};
    g_nitroFitted = g_nitroOverridden = false;
}

void tickNitro(double now) {
    if (!g_unlimited) {
        if (g_nitroCar.valid()) releaseNitro();
        return;
    }
    if (now < g_nextNitro || !nitrousNatives()) return;
    g_nextNitro = now + 0.25;
    const Vehicle v = game::vehicle();
    if (v != g_nitroCar) {
        releaseNitro();
        if (!game::exists(v)) return;
        g_nitroCar = v;
        g_nitroFitAt = 0;
    }
    if (!vh::invoke<bool>(kHasNitrous, v)) {
        if (!g_nitroFitted && !g_nitroOverridden && natives() && readSlot(v, kSlotBoost) <= 0) {
            fit(v, kNitrousBasic);  // the shop's part: the game's own nitrous, with its sound and its bar
            g_nitroFitted = true;
            g_nitroFitAt = now;
            util::log("vehicle mods: Unlimited Nitrous: fitted nitrous to a car that had none");
            return;
        }
        if (!g_nitroOverridden && game::nativeOk(kNitrousCapacity) && (!g_nitroFitted || now - g_nitroFitAt > 1.0)) {
            vh::invoke<void>(kNitrousCapacity, v, 100.0f);  // the part didn't take: a capacity of its own
            g_nitroOverridden = true;
            util::log("vehicle mods: Unlimited Nitrous: no nitrous part took: gave the car a capacity of its own");
        }
    }
    vh::invoke<void>(kSetNitrousLevel, v, 1.0f);
}
}  // namespace

// Built once, linked from Vehicle.
int buildMenu(const std::function<void(ui::Menu&)>& afterPaint) {
    static int s_id = -1;
    if (s_id >= 0) return s_id;
    // 0.11.0: Vehicle > Vehicle Modifications, everything a mod shop changes: the paint on a page of its own (its rows
    // keep their remembered values under vehicle_mods), the game's presets and the tracker (afterPaint: vehicles.cpp),
    // nitrous and parts.
    const int id = s_id = ui::create("Vehicle Modifications", "vehicle_mods");
    const int paintM = ui::create("Paint", "vehicle_paint");
    ui::get(paintM).rememberAs = "vehicle_mods";
    std::vector<std::string> presets;
    for (const Preset& p : kPresets) presets.emplace_back(p.name);
    ui::get(paintM)
        .list("Paint Colour", &g_preset, presets,
              "Paints the vehicle you're in: the nearest of the game's own paints to this colour, on at once. Sets the "
              "Primary sliders too.", [] {
            const Preset& p = kPresets[size_t(g_preset) % std::size(kPresets)];
            g_rgb[0] = p.r, g_rgb[1] = p.g, g_rgb[2] = p.b;
            paint(true, false, false);
        })
        .quietRestore()  // the colours come back, but nothing is painted by itself at a start (Remember Options)
        .toggle("Live Paint", &g_live, "On: every change of a colour below goes on the car at once. Off: pick the colours, "
                "then Apply Paint.")
        .integer("Primary Red", &g_rgb[0], 0, 255, 5, "%d", "The primary colour's red.", [] { live(true); })
        .quietRestore()
        .integer("Primary Green", &g_rgb[1], 0, 255, 5, "%d", "The primary colour's green.", [] { live(true); })
        .quietRestore()
        .integer("Primary Blue", &g_rgb[2], 0, 255, 5, "%d", "The primary colour's blue.", [] { live(true); })
        .quietRestore()
        .integer("Secondary Red", &g_rgb[3], 0, 255, 5, "%d", "The secondary colour's red.", [] { live(false); })
        .quietRestore()
        .integer("Secondary Green", &g_rgb[4], 0, 255, 5, "%d", "The secondary colour's green.", [] { live(false); })
        .quietRestore()
        .integer("Secondary Blue", &g_rgb[5], 0, 255, 5, "%d", "The secondary colour's blue.", [] { live(false); })
        .quietRestore()
        .action("Apply Paint", "Puts both colours on the vehicle you're in: each the nearest of the game's own paints (about "
                "4,000 in 1.0.2.1), fitted the way the mod shop fits them.", [] { paint(true, true, true); })
        .action("Secondary Same As Primary", "Copies the primary colour to the secondary, and paints it.", [] {
            g_rgb[3] = g_rgb[0], g_rgb[4] = g_rgb[1], g_rgb[5] = g_rgb[2];
            paint(false, true, true);
        })
        .action("Restore Original Paint", "Puts back the paint the vehicle had before Kerosene first painted it (the last "
                "vehicle you painted).", [] {
            const Vehicle v = inVehicle();
            if (!v.valid()) return;
            if (g_original.v != v) return util::notify("Kerosene hasn't painted this vehicle");
            for (size_t i = 0; i < std::size(kPaintSlots); ++i) {
                if (!g_original.known[i]) continue;
                const int64_t cur = readSlot(v, kPaintSlots[i]);
                if (cur == int64_t(g_original.items[i])) continue;
                if (cur > 0) remove(v, uint32_t(cur));
                if (g_original.items[i]) fit(v, g_original.items[i]);
            }
            util::notify("Original paint back on");
        })
        .info("Paint Catalog", "The game's own paints Kerosene can match a colour to (read once from the game, 1.0.2.1 only).",
              [] {
            const size_t n = vmods::paints().size();
            return n ? util::fmt(i18n::tr("%zu paints").c_str(), n) : i18n::tr("not readable");
        });
    ui::get(id).link("Paint", paintM, "Custom paint in any colour, primary and secondary, live as you change it, from the game's "
                     "own paints; 13 presets and Restore Original Paint.");
    if (afterPaint) afterPaint(ui::get(id));
    ui::get(id)
        .action("Nitrous", "Fits nitrous to the vehicle you're in (the mod shop's basic nitrous), or takes it off. Fire it "
                "while you accelerate: L3 on a pad, the horn key on a keyboard. Value: what the vehicle has now.", [] {
            const Vehicle v = inVehicle();
            if (!v.valid()) return;
            const int64_t cur = readSlot(v, kSlotBoost);
            if (cur > 0) {
                remove(v, uint32_t(cur));
                if (g_nitroCar == v) g_nitroFitted = false;  // yours now: Unlimited doesn't take it again
                util::notify("Nitrous off");
            } else {
                put(v, kSlotBoost, kNitrousBasic, "nitrous");
                if (g_nitroCar == v) g_nitroFitted = false;
                util::notify("Nitrous fitted");
            }
        })
        .val(nitrousState)
        .toggle("Unlimited Nitrous", &g_unlimited, "Keeps the nitrous of the vehicle you're in full, in any vehicle you get "
                "into. One without nitrous gets it while this is on (and loses it again when you turn this off or get out).",
                [] {
            if (g_unlimited && !nitrousNatives()) {
                g_unlimited = false;
                util::notify("Unlimited Nitrous needs natives this game build doesn't have");
            }
        })
        .exp()
        .action("Refill Nitrous", "Fills the nitrous of the vehicle you're in once.", [] {
            const Vehicle v = game::vehicle();
            if (!game::exists(v)) return util::notify("Get in a vehicle first");
            if (!nitrousNatives()) return util::notify("Refill needs natives this game build doesn't have");
            if (!vh::invoke<bool>(kHasNitrous, v)) return util::notify("This vehicle has no nitrous: fit it first");
            vh::invoke<void>(kSetNitrousLevel, v, 1.0f);
            util::notify("Nitrous refilled");
        })
        .exp()
        .action("Upgrade Parts (Engine, Brakes, Gearbox)",
                "Not yet: performance parts are mod items of each model's own kit, still to be mapped. Engine Power and "
                "Top Speed Boost in Vehicle > Performance work on any vehicle.", {})
        .na();
    return id;
}

void tick(double now) {
    if (g_check.at && now >= g_check.at) {
        const Check c = g_check;
        g_check = Check{};
        if (game::exists(c.v)) {
            const int64_t got = readSlot(c.v, c.slot);
            if (got >= 0 && got != int64_t(c.item)) {
                util::log("vehicle mods: %s: item %08X didn't show in slot %08X (it holds %08llX): this vehicle may have "
                          "no mod component", c.what, c.item, c.slot, (unsigned long long)got);
                if (!g_saidNoTake) {
                    g_saidNoTake = true;
                    util::notify("The game didn't take the %s on this vehicle (some vehicles can't be modded)", i18n::tr(c.what).c_str());
                }
            }
        }
    }
    tickNitro(now);
}

}  // namespace vcustom
