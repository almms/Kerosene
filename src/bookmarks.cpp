// Kerosene - coordinate bookmarks: named X, Y, Z spots saved to Kerosene\bookmarks.txt.
#include "kerosene.h"

namespace bookmarks {
namespace {
struct Mark { std::string name; Vector3 pos; float heading; };
std::vector<Mark> g_marks;
int g_listMenu = -1, g_markMenu = -1, g_sel = -1;
double g_deleteArmed = 0;

// Undo Last Teleport: the spots you left, newest last.
struct Spot { Vector3 pos; float heading; };
std::vector<Spot> g_undo;
constexpr size_t kUndoDepth = 10;

std::wstring path() { return util::dataDir() + L"bookmarks.txt"; }

void save() {
    std::string out = "# Kerosene bookmarks: name|x|y|z|heading (radians). Edit freely while the game is closed.\n";
    for (const Mark& m : g_marks)
        out += util::fmt("%s|%.3f|%.3f|%.3f|%.4f\n", m.name.c_str(), m.pos.x, m.pos.y, m.pos.z, m.heading);
    if (!util::writeFile(path(), out)) util::notify("Couldn't save bookmarks.txt");
}

std::string clean(std::string s) {
    for (char& c : s) if (c == '|' || c == '\r' || c == '\n') c = ' ';
    s = util::trim(s);
    return s.empty() ? util::fmt("Spot %zu", g_marks.size() + 1) : s;
}

// A bookmark or typed coordinates with a height: that exact spot, held until its collision has loaded.
void teleportTo(Vector3 p, float heading, bool haveHeading, const std::string& label) {
    teleport::Request r;
    r.to = p;
    r.mode = teleport::Mode::Exact;
    r.label = label;
    r.heading = haveHeading;
    r.headingRad = heading;
    teleport::go(r);
}

// Back to the last spot you teleported from. It's a place you were standing, so it's put back exactly,
// held there until the ground around it has streamed in (no fall through unloaded collision).
void undoTeleport() {
    if (g_undo.empty()) return util::notify("No teleport to undo");
    if (teleport::busy()) return util::notify("Still teleporting");
    const Spot s = g_undo.back();
    teleport::Request r;
    r.to = s.pos;
    r.mode = teleport::Mode::Exact;
    r.heading = true;
    r.headingRad = s.heading;
    r.remember = false;
    r.quiet = true;
    g_undo.pop_back();
    if (!teleport::go(r)) { g_undo.push_back(s); return; }
    util::notify(g_undo.empty() ? "Back where you were" : "Back where you were (%zu more to undo)", g_undo.size());
}

// Waypoint: the ground under it (teleport.cpp). The waypoint's own height, when it has one, is tried first.
void waypoint() {
    if (!HUD::IS_WAYPOINT_ACTIVE()) return util::notify("No waypoint set");
    teleport::Request r;
    r.to = MAP::_GET_WAYPOINT_COORDS();
    r.mode = teleport::Mode::Ground;
    r.label = "the waypoint";
    teleport::go(r);
}

// "X Y Z" (or "X Y": find the ground). Returns 3 or 2 numbers read, 0 if neither.
int parseXYZ(const std::string& s, Vector3* out) {
    std::string t = s;
    for (char& c : t) if (c == ',' || c == ';') c = ' ';
    float x, y, z = 0.f;
    const int n = sscanf(t.c_str(), "%f %f %f", &x, &y, &z);
    if (n < 2 || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) return 0;
    *out = game::vec(x, y, n == 3 ? z : 0.f);
    return n;
}
}  // namespace

void rememberSpot() {
    Entity e = game::mover();
    if (!game::exists(e)) return;
    g_undo.push_back({game::coords(e), game::heading(e)});
    if (g_undo.size() > kUndoDepth) g_undo.erase(g_undo.begin());
}

void undo() { undoTeleport(); }

// Teleport to Waypoint and Undo Last Teleport on their hotkeys (0.11.0, akarakalp's #92; no key until you pick one).
void tickHotkeys() {
    if (ui::textInputActive() || ui::capturingKey()) return;
    if (ui::hotkeyPressed(ui::Hotkey::Waypoint)) waypoint();
    else if (ui::hotkeyPressed(ui::Hotkey::UndoTeleport)) undo();
}

std::vector<locations::Place> list() {
    std::vector<locations::Place> out;
    for (const Mark& m : g_marks) out.push_back({m.name, m.pos});
    return out;
}

void forgetLastSpot() {
    if (!g_undo.empty()) g_undo.pop_back();
}

void load() {
    g_marks.clear();
    for (const std::string& raw : util::readLines(path())) {
        std::string l = util::trim(raw);
        if (l.empty() || l[0] == '#') continue;
        std::vector<std::string> p = util::split(l, '|');
        if (p.size() < 4) continue;
        Mark m;
        m.name = util::trim(p[0]);
        m.pos = game::vec(strtof(p[1].c_str(), nullptr), strtof(p[2].c_str(), nullptr), strtof(p[3].c_str(), nullptr));
        m.heading = p.size() > 4 ? strtof(p[4].c_str(), nullptr) : 0.f;
        g_marks.push_back(m);
    }
    util::log("bookmarks: %zu loaded", g_marks.size());
}

// 0.11.0: Teleport, one page for every way to move yourself (was Teleport & Bookmarks plus Locations on the main menu):
// the waypoint and Undo first, the named places, your saved spots on a page of their own, coordinates.
int buildMenu() {
    const int teleportM = ui::create("Teleport", "teleport");
    g_listMenu = ui::create("Saved Locations", "saved_locations");
    g_markMenu = ui::create("Bookmark", "bookmark");

    ui::get(teleportM)
        .action("Teleport to Waypoint", "Puts you on the ground at the waypoint (or on the water) once it has loaded.", [] { waypoint(); })
        .action("Undo Last Teleport", "Go back to where you were before your last teleport (waypoint, bookmark, coordinates, "
                "Go to Ped, Move Player to Camera, teleport gun). Press again to keep going back, up to 10 jumps.",
                [] { undoTeleport(); })
        .val([] {
            if (g_undo.empty()) return std::string("none");
            const float d = game::dist(game::coords(game::mover()), g_undo.back().pos);
            return d < 1000.f ? util::fmt("%.0f m back", d) : util::fmt("%.1f km back", d / 1000.f);
        })
        .link("Locations", locations::menuId(), "1,400+ named places in Leonida: search, nearest, by region or category, interiors.")
        .link("Saved Locations", g_listMenu, "Your own spots, by name (bookmarks.txt): save where you stand or where the freecam "
              "is, then go back, rename or overwrite them.")
        .val([] { return g_marks.empty() ? std::string() : util::fmt("%zu", g_marks.size()); })
        .action("Go to Coordinates...", "Type X Y Z for that exact spot, or just X Y to land on the ground there (spaces or commas).", [] {
            ui::textInput("Coordinates X Y Z (or X Y):", "", [](const std::string& s) {
                Vector3 p;
                const int n = parseXYZ(s, &p);
                if (!n) return util::notify("Type two or three numbers, e.g. 120.5 -340 21");
                const std::string label = n == 3 ? util::fmt("%.0f, %.0f, %.0f", p.x, p.y, p.z) : util::fmt("%.0f, %.0f", p.x, p.y);
                if (n == 3) return teleportTo(p, 0.f, false, label);
                teleport::Request r;
                r.to = p;
                r.mode = teleport::Mode::Ground;
                r.label = label;
                teleport::go(r);
            });
        })
        .info("Current Position", "Where you are now.", [] {
            Vector3 p = game::coords(game::mover());
            return util::fmt("%.1f  %.1f  %.1f", p.x, p.y, p.z);
        });
    ui::get(g_listMenu).rebuild = [](ui::Menu& m) {
        m.action("Save Current Location...", "Name it, and it's saved to bookmarks.txt (vehicle position when driving).", [] {
             ui::textInput("Name this location:", util::fmt("Spot %zu", g_marks.size() + 1), [](const std::string& s) {
                 Entity e = game::mover();
                 g_marks.push_back({clean(s), game::coords(e), game::heading(e)});
                 save();
                 util::notify("Saved \"%s\"", g_marks.back().name.c_str());
                 ui::refresh();
             });
         })
            .action("Save Camera Location...", "Save where the freecam is (freecam must be on).", [] {
                Vector3 p;
                if (!freecam::position(&p)) return util::notify("Turn the freecam on first");
                ui::textInput("Name this camera spot:", util::fmt("Shot %zu", g_marks.size() + 1), [p](const std::string& s) {
                    g_marks.push_back({clean(s), p, 0.f});
                    save();
                    util::notify("Saved \"%s\"", g_marks.back().name.c_str());
                    ui::refresh();
                });
            });
        if (g_marks.empty())
            m.info("No saved locations yet", "Save Current Location above keeps where you stand; Save Camera Location where the "
                   "freecam is.");
        Vector3 here = game::coords(game::mover());
        for (size_t i = 0; i < g_marks.size(); ++i) {
            int idx = int(i);
            const Mark& mk = g_marks[i];
            float d = game::dist(here, mk.pos);
            m.link(mk.name, g_markMenu, util::fmt("%.1f, %.1f, %.1f", mk.pos.x, mk.pos.y, mk.pos.z), [idx] { g_sel = idx; })
                .val([d] { return d < 1000.f ? util::fmt("%.0f m", d) : util::fmt("%.1f km", d / 1000.f); });
        }
    };

    ui::get(g_markMenu).rebuild = [](ui::Menu& m) {
        if (g_sel < 0 || g_sel >= int(g_marks.size())) return;
        m.title = g_marks[size_t(g_sel)].name;
        m.action("Teleport Here", "Go to this bookmark (your vehicle comes with you).", [] {
             const Mark& mk = g_marks[size_t(g_sel)];
             teleportTo(mk.pos, mk.heading, true, mk.name);
         })
            .action("Rename...", "Give it a new name.", [] {
                ui::textInput("New name:", g_marks[size_t(g_sel)].name, [](const std::string& s) {
                    g_marks[size_t(g_sel)].name = clean(s);
                    save();
                    ui::refresh();
                });
            })
            .action("Overwrite With Current Position", "Replace its coordinates with where you are now.", [] {
                Entity e = game::mover();
                g_marks[size_t(g_sel)].pos = game::coords(e);
                g_marks[size_t(g_sel)].heading = game::heading(e);
                save();
                util::notify("Updated \"%s\"", g_marks[size_t(g_sel)].name.c_str());
            })
            .action("Delete", "Press twice to delete this bookmark.", [] {
                double t = util::now();
                if (t > g_deleteArmed) { g_deleteArmed = t + 3.0; return util::notify("Press Delete again to confirm"); }
                g_deleteArmed = 0;
                std::string n = g_marks[size_t(g_sel)].name;
                g_marks.erase(g_marks.begin() + g_sel);
                g_sel = -1;
                save();
                util::notify("Deleted \"%s\"", n.c_str());
                ui::pop();
            })
            .info("Coordinates", "", [] {
                if (g_marks.empty()) return std::string();
                const Mark& mk = g_marks[size_t(std::max(0, std::min(g_sel, int(g_marks.size()) - 1)))];
                return util::fmt("%.2f  %.2f  %.2f", mk.pos.x, mk.pos.y, mk.pos.z);
            });
    };
    return teleportM;
}

}  // namespace bookmarks
