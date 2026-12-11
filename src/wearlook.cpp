// Kerosene - Wear Their Look (0.11.0): look like any character while staying Jason or Lucia.
//
// Becoming another ped (game::setPlayerModel) moves control into a ped of that model, and the story only knows Jason and
// Lucia: missions, the phone, shops, the character swap, the accessory quick menu (a bandana up and down), the cash and
// BuckMe on screen all belong to their persistent records (#41). So the way to "be" a character and keep all of that is
// the other way round: stay Jason or Lucia, and wear the character's look. This is what the Protagonist Swap Mod
// (github.com/Sweet-Victory/protagonist-swap-mod, GPL-3.0; "a lead stays who they are and is dressed in another
// character's look") does. This file is Kerosene's own code, without its hooks:
//  * the look: one of the character model's own looks (outfit:<model>#look=N, the Character Looks data), built for that
//    model and put on Jason or Lucia whole (head, hair, body and clothes) by the game's own whole-look dressing
//    (looks::wearFrom, the routines Character Looks already uses, signature-checked and under SEH);
//  * keeping it: the game dresses Jason or Lucia again on its own (a cutscene, a safe house, a respawn, a load, a
//    wardrobe change). A watcher looks at the character twice a second, and when the parts that make them who they are
//    (head, body, hair: metaped::bodyPart / hair) aren't the look's any more, puts the look back. No game code is
//    patched, so nothing here can break the game's own dressing; the price is that the game's look can show for a moment.
//    If the game keeps undoing it (more than 5 times in a minute, a scripted outfit), the watcher pauses and says so.
//  * the right body (Match Body): a look is made for its model's skeleton, and on the other lead's body it stretches (a
//    man's look on Lucia). Each model's body comes from the game's own ped data (ped_bodies.inc), and a woman's look is
//    worn by Lucia, a man's by Jason, switching you to them first through the game's character swap (game::switchLead).
//  * per character: Jason and Lucia each keep their own (wear_look.ini), and it comes back after a load.
// Who you are doesn't change, so the voice, fighting, health, stamina, phone, missions and money are Jason's or Lucia's.
//  * the way back (0.11.0): taking a look off isn't one dressing, and it must leave nothing of the look and add nothing.
//    The game keeps its own outfit for a lead, and one it put together while they wore someone's look holds that look
//    (the Protagonist Swap Mod's notes: "a save made as another character keeps that character's clothes as the
//    protagonist's outfit"), so it dresses them in it again a moment later. And the lead's "own look 0" isn't them
//    either: it's a default with its own hair and clothes. So Restore never puts a default look on. It works by item:
//      - the look's pieces, exactly: read once off a hidden ped of the look's model wearing that look (as Saved NPCs
//        learns looks), kept in wear_look.ini;
//      - the lead's base: the body pieces a hidden ped of their own model has (shared ones are never taken off);
//      - their wardrobe: what it says they wear.
//    Restore clears the outfit the game holds for them (kept for Restore Story Outfit), has the game build them afresh
//    from their story record, dresses them from their wardrobe, then takes off every piece still on them that is the
//    look's and not their base or their wardrobe's, checks it again, watches them 6 s (the game can put pieces back),
//    and rebuilds once more if a piece of the look's head or body stays. What they wear at the end is kept as them
//    (<lead>_self) and logged. A guard then looks at a lead who has worn a look twice a second while they wear none:
//    a piece of the look back on them (a load of a save made in it, a safe house) comes off again. Every step and every
//    piece is in ViceHook.log ("way back: ...").
#include "kerosene.h"

#include <algorithm>

namespace wearlook {
namespace {
constexpr uint32_t kJason = 0x072B3FF4u, kLucia = 0xD058819Fu;
constexpr double kEvery = 0.5;            // seconds between looks at the character
constexpr double kAgainAfter = 3.0;       // at least this long between two put-backs
constexpr int kMostPerMinute = 5;         // more put-backs than this in a minute: the game is fighting it (pause)
constexpr double kAfterControl = 4.0;     // seconds in control before a saved look goes on (after a load)

struct State { uint64_t model = 0; int look = 0; bool on = false; };
State g_st[2];                      // 0 Lucia, 1 Jason
std::vector<uint64_t> g_expect[2];  // the look's head / body / hair pieces, as they were once it went on
bool g_watching[2];                 // the look went on this session (g_expect is its pieces; empty: nothing of its own to watch)
bool g_paused[2] = {false, false};
bool g_keep = true;                 // Keep It On (the watcher)
bool g_match = true;                // Match Body: a woman's look on Lucia, a man's on Jason (switching first)
int g_mode = 0;                     // Model Changer > Mode: 0 Wear Their Look, 1 Become Them
bool g_loaded = false;
double g_next = 0, g_lastApply = 0, g_winStart = 0, g_controlSince = 0;
int g_winCount = 0;
Ped g_lastMe;
bool g_applying = false;

// The way back, per lead (0 Lucia, 1 Jason): see the file's notes.
struct Back {
    bool guard = false;               // they've worn a look: watched while they wear none
    std::vector<uint32_t> donor;      // every piece of the look last worn (read off a hidden ped of its model)
    uint64_t donorModel = 0;          // the look those pieces are of: its model and look number
    int donorLook = -1;
    std::vector<uint32_t> base;       // body pieces every ped of the lead's own model has: never taken off
    std::vector<metaped::Worn> self;  // what they wore when last seen with nothing of the look on them (the guard puts this back)
    double selfSaved = -1e9;
    std::vector<metaped::Worn> before;  // every piece on them just before their first look went on: what Restore puts back exactly,
                                        // and pieces that are always theirs (a piece the look shares with them is never taken off)
    bool restored = false;              // Restore has put them back in `before` once: from then on it's them as last seen clean
    std::vector<uint32_t> wardrobe;   // what their wardrobe says they wear (read again every few seconds)
    double wardrobeAt = -1e9;
    int bad = 0;                      // samples in a row with a piece of the look on them
    int fixes = 0;                    // put-backs in the current minute
    double winStart = 0;
    bool paused = false;
    bool learning = false;              // the look's pieces are being read (once a session)
    std::vector<uint32_t> chosen;     // clothes, accessories and hair you put on since (an outfit): never the look's to take off
};
Back g_back[2];
double g_backNext = 0;

const char* whoName(int w) { return w == 1 ? "Jason" : "Lucia"; }
std::wstring path() { return util::dataDir() + L"wear_look.ini"; }
void load() {
    if (g_loaded) return;
    g_loaded = true;
    util::Ini ini;
    ini.load(path());
    for (int w = 0; w < 2; ++w) {
        const std::string k = w ? "jason" : "lucia";
        g_st[w].model = strtoull(ini.get(k + "_model").c_str(), nullptr, 16);
        g_st[w].look = ini.geti(k + "_look", 0);
        g_st[w].on = g_st[w].model && ini.geti(k + "_on", 0) != 0;
    }
    g_keep = ini.geti("keep", 1) != 0;
    g_match = ini.geti("match", 1) != 0;
    g_mode = ini.geti("mode", 0) == 1 ? 1 : 0;
    auto pieces = [&ini](const std::string& k) {  // item:category[:key lo:key hi:gender],...
        std::vector<metaped::Worn> v;
        for (const std::string& x : util::split(ini.get(k), ',')) {
            const std::vector<std::string> f = util::split(util::trim(x), ':');
            if (f.size() < 2) continue;
            metaped::Worn piece;
            piece.item = uint32_t(strtoul(f[0].c_str(), nullptr, 16));
            piece.cat = uint32_t(strtoul(f[1].c_str(), nullptr, 16));
            if (f.size() >= 5) {
                piece.key.lo = strtoull(f[2].c_str(), nullptr, 16);
                piece.key.hi = uint32_t(strtoul(f[3].c_str(), nullptr, 16));
                piece.key.gender = atoi(f[4].c_str());
                piece.keyAt = piece.key.lo ? 0 : -1;
            }
            if (piece.item) v.push_back(piece);
        }
        return v;
    };
    auto items = [&ini](const std::string& k) {
        std::vector<uint32_t> v;
        for (const std::string& x : util::split(ini.get(k), ','))
            if (const uint32_t i = uint32_t(strtoul(util::trim(x).c_str(), nullptr, 16))) v.push_back(i);
        return v;
    };
    for (int w = 0; w < 2; ++w) {
        const std::string k = w ? "jason" : "lucia";
        // A lead with a look saved (on or off) has worn one: files from before the guard count.
        g_back[w].guard = ini.geti(k + "_guard", g_st[w].model ? 1 : 0) != 0;
        // Only an exact list counts (with the look it's of). An earlier build's guess (no _donor_look) is dropped.
        g_back[w].donorModel = strtoull(ini.get(k + "_donor_model").c_str(), nullptr, 16);
        g_back[w].donorLook = ini.geti(k + "_donor_look", -1);
        g_back[w].donor = g_back[w].donorModel && g_back[w].donorLook >= 0 ? items(k + "_donor") : std::vector<uint32_t>{};
        if (g_back[w].donor.empty()) g_back[w].donorModel = 0, g_back[w].donorLook = -1;
        g_back[w].base = items(k + "_base");
        g_back[w].before = pieces(k + "_before");
        g_back[w].restored = ini.geti(k + "_restored", 0) != 0;
        g_back[w].self = pieces(k + "_self");
        g_back[w].chosen = items(k + "_chosen");
    }
}
std::string snapList(const std::vector<metaped::Worn>& v) {
    std::string snap;
    for (const metaped::Worn& x : v)
        snap += (snap.empty() ? "" : ",") + util::fmt("%08X:%08X", x.item, x.cat) +
                (x.keyAt >= 0 ? util::fmt(":%016llX:%08X:%d", (unsigned long long)x.key.lo, x.key.hi, x.key.gender) : std::string());
    return snap;
}
void save() {
    util::Ini ini;
    for (int w = 0; w < 2; ++w) {
        const std::string k = w ? "jason" : "lucia";
        ini.set(k + "_model", g_st[w].model ? util::fmt("%016llX", (unsigned long long)g_st[w].model) : "");
        ini.seti(k + "_look", g_st[w].look);
        ini.seti(k + "_on", g_st[w].on ? 1 : 0);
    }
    ini.seti("keep", g_keep ? 1 : 0);
    ini.seti("match", g_match ? 1 : 0);
    ini.seti("mode", g_mode);
    auto list = [](const std::vector<uint32_t>& v) {
        std::string out;
        for (uint32_t i : v) out += (out.empty() ? "" : ",") + util::fmt("%08X", i);
        return out;
    };
    for (int w = 0; w < 2; ++w) {
        const std::string k = w ? "jason" : "lucia";
        ini.seti(k + "_guard", g_back[w].guard ? 1 : 0);
        ini.set(k + "_donor", list(g_back[w].donor));
        ini.set(k + "_donor_model", g_back[w].donorModel ? util::fmt("%016llX", (unsigned long long)g_back[w].donorModel) : "");
        ini.seti(k + "_donor_look", g_back[w].donorLook);
        ini.set(k + "_base", list(g_back[w].base));
        ini.set(k + "_before", snapList(g_back[w].before));
        ini.seti(k + "_restored", g_back[w].restored ? 1 : 0);
        ini.set(k + "_self", snapList(g_back[w].self));
        ini.set(k + "_chosen", list(g_back[w].chosen));
    }
    ini.save(path(), "# Kerosene: Wear Their Look (Model Changer). Jason and Lucia each wear a character's look and stay themselves.\n");
}
// 1 Jason, 0 Lucia, -1 neither (a model you became, an NPC you play as).
int who(const Ped& p) {
    if (!game::exists(p)) return -1;
    for (uint32_t h : {kLucia, kJason})
        if (PERSCHAR::_GET_PERSCHAR_PED_INDEX(PERSCHAR::VI_GET_PERSISTENT_CHARACTER(h)) == p) return h == kJason ? 1 : 0;
    return -1;
}
std::string modelLabel(uint64_t model) { return models::prettyName(peds::nameOf(model)); }

// The body each human model is built on, from the game's ped data (tools/re/gen_ped_bodies.py).
struct BodyRow { uint32_t hash; char body; int scale; };
const BodyRow kBodies[] = {
#include "ped_bodies.inc"
};
}  // namespace
char bodyOf(uint64_t model) {
    const models::Model* m = models::find(models::PEDS, model);
    if (!m) return 0;
    const uint32_t h = util::joaat(m->name.c_str());
    const BodyRow* end = kBodies + sizeof(kBodies) / sizeof(kBodies[0]);
    const BodyRow* r = std::lower_bound(kBodies, end, h, [](const BodyRow& a, uint32_t v) { return a.hash < v; });
    if (r != end && r->hash == h) return r->body;
    // Not in the game's data of this build: the name's sex part (a_f_y_..., ig_..._m_00), when it has one.
    const std::string n = util::lower(m->name);
    if (n.find("_f_") != std::string::npos) return 'f';
    if (n.find("_m_") != std::string::npos) return 'm';
    return 0;
}
namespace {
// Which lead a body's look fits: 0 Lucia, 1 Jason, -1 either / not known (a child, a model not in the data).
int leadFor(char body) { return body == 'f' || body == 'F' ? 0 : body == 'm' || body == 'M' || body == 'b' ? 1 : -1; }

// Worker fiber: remember the parts that say whose look it is: the head, body and hair pieces the dressing brought that
// weren't on before (clothes aren't among them, so taking clothes off isn't "the game put its look back"). Collected over
// the moments the look takes to land and settle, so a look that lands in steps, or that the game undoes at once, is
// still known by its own pieces.
void remember(int w, const Ped& p, const std::vector<metaped::Component>& before) {
    auto had = [&before](uint64_t d) { return std::any_of(before.begin(), before.end(), [d](const metaped::Component& c) { return c.def == d; }); };
    std::vector<uint64_t> got;
    auto collect = [&](const std::vector<metaped::Component>& look) {
        for (const metaped::Component& c : look)
            if ((metaped::bodyPart(c.cat) || metaped::hair(c.cat)) && !had(c.def) && std::find(got.begin(), got.end(), c.def) == got.end())
                got.push_back(c.def);
    };
    std::vector<metaped::Component> last, now;
    metaped::look(p, &last, nullptr);
    collect(last);
    for (int i = 0, still = 0; i < 20 && still < 3; ++i) {
        WAIT(200);
        if (!game::exists(p) || !metaped::look(p, &now, nullptr)) break;
        collect(now);
        still = metaped::differs(last, now) ? 0 : still + 1;
        last = now;
    }
    g_expect[w] = got;  // empty: the look matches what they had (nothing to watch; the watcher leaves it be)
}
// Is the look still on? More than half of its head / body / hair pieces are (a piece the two looks share doesn't keep a
// replaced head "on").
bool showing(int w, const Ped& p) {
    if (!g_watching[w]) return false;  // not put on this session yet (a load): put it on
    if (g_expect[w].empty()) return true;  // the look brought no head / body / hair of its own: nothing to tell it by
    std::vector<metaped::Component> now;
    if (!metaped::look(p, &now, nullptr)) return true;  // can't tell now (loading): don't act
    size_t present = 0;
    for (uint64_t d : g_expect[w])
        if (std::any_of(now.begin(), now.end(), [d](const metaped::Component& c) { return c.def == d; })) ++present;
    return present * 2 > g_expect[w].size();
}
bool has(const std::vector<uint32_t>& v, uint32_t x) { return std::find(v.begin(), v.end(), x) != v.end(); }
// Every piece on p, by item (and its category). False when it can't be read now (loading, a rebuild).
bool piecesOn(const Ped& p, std::vector<metaped::Worn>* out) {
    out->clear();
    if (!game::exists(p) || !metaped::worn(p, out, nullptr)) return false;
    out->erase(std::remove_if(out->begin(), out->end(), [](const metaped::Worn& x) { return !x.item; }), out->end());
    return !out->empty();
}
std::vector<uint32_t> itemsOf(const std::vector<metaped::Worn>& v, bool bodyOnly = false) {
    std::vector<uint32_t> out;
    for (const metaped::Worn& x : v)
        if ((!bodyOnly || metaped::bodyPart(x.cat)) && !has(out, x.item)) out.push_back(x.item);
    return out;
}
std::string named(const std::vector<metaped::Worn>& v) {
    std::string out;
    for (const metaped::Worn& x : v) out += (out.empty() ? "" : " ") + metaped::name(x.cat) + util::fmt(":%08X", x.item);
    return out.empty() ? "none" : out;
}
// Worker fiber: every piece a hidden ped of `model` wears in look `look` (-1: as the game makes it): made 25 m under you,
// invisible, frozen, without collision, deleted again. The way Saved NPCs learns a model's looks (wardrobe.cpp).
bool hiddenPieces(uint64_t model, int look, std::vector<metaped::Worn>* out) {
    out->clear();
    const Ped me = game::me();
    Vector3 pos = game::coords(me);
    pos.z -= 25.f;
    game::loadModel(model, 6000);
    Ped h;
    const bool made = game::createHelperPed(model, pos, game::heading(me), &h);
    game::releaseModel(model);
    if (!made || !game::exists(h)) { util::log("way back: no hidden ped of 0x%016llX could be made", (unsigned long long)model); return false; }
    ENTITY::SET_ENTITY_AS_MISSION_ENTITY(h, TRUE, TRUE);
    ENTITY::SET_ENTITY_VISIBLE(h, FALSE);
    ENTITY::SET_ENTITY_COLLISION(h, FALSE, FALSE, FALSE);
    ENTITY::SET_ENTITY_INVINCIBLE(h, TRUE);
    game::teleport(h, pos);
    ENTITY::FREEZE_ENTITY_POSITION(h, TRUE);
    std::vector<metaped::Worn> now;
    for (int i = 0; i < 40 && !piecesOn(h, &now); ++i) WAIT(50);  // built a moment after it's made
    bool ok = !now.empty();
    if (ok && look >= 0) {
        const std::vector<uint32_t> before = itemsOf(now);
        std::string why;
        ok = looks::wear(h, look, &why) == looks::Result::Done;
        ENTITY::SET_ENTITY_VISIBLE(h, FALSE);
        // the look lands a frame or two later: wait for the pieces to change (it may be the look it was made in), then hold
        for (const double until = util::now() + 0.75; ok && itemsOf(now) == before && util::now() < until;) { WAIT(0); piecesOn(h, &now); }
        WAIT(100);
        piecesOn(h, &now);
        if (!ok) util::log("way back: look %d of 0x%016llX didn't go on the hidden ped: %s", look, (unsigned long long)model, why.c_str());
    }
    if (ok) *out = now;
    // Deleted only once its build has landed (IS_PED_READY_TO_RENDER, up to 2 s): a ped deleted while the game still builds
    // its look can take the game down with it.
    for (int i = 0; i < 40 && game::exists(h) && !vh::invoke<BOOL>(0x273014C35F437051ull, h); ++i) WAIT(50);
    WAIT(100);
    Ped gone = h;
    game::deleteEntity(gone);
    util::log("way back: the hidden ped of 0x%016llX (look %d) read and deleted", (unsigned long long)model, look);
    return ok && !out->empty();
}
// Worker fiber: what's known for lead w, filled in where it isn't: the worn look's pieces (exact) and their base.
void know(int w, const Ped& p) {
    Back& b = g_back[w];
    const State& st = g_st[w];
    if (st.model && (b.donor.empty() || b.donorModel != st.model || b.donorLook != st.look)) {
        std::vector<metaped::Worn> v;
        if (hiddenPieces(st.model, st.look, &v)) {
            b.donor = itemsOf(v);
            b.donorModel = st.model;
            b.donorLook = st.look;
            util::log("way back: %s's look %d is %zu pieces: %s", modelLabel(st.model).c_str(), st.look, v.size(), named(v).c_str());
            save();
        }
    }
    if (b.base.empty() && game::exists(p)) {
        std::vector<metaped::Worn> v;
        if (hiddenPieces(game::modelOf(p), -1, &v)) {
            b.base = itemsOf(v, true);
            util::log("way back: %s's model has %zu body pieces of its own", whoName(w), b.base.size());
            save();
        }
    }
}
const std::vector<uint32_t>& wardrobeOf(int w, bool fresh) {
    Back& b = g_back[w];
    if (fresh || util::now() - b.wardrobeAt > 5.0) {
        b.wardrobe = wardrobe::wornItems();
        b.wardrobeAt = util::now();
    }
    return b.wardrobe;
}
// What's on p (lead w) that is the look's and not theirs: a piece of the look's that isn't their base, their wardrobe's or
// one they wore before the look went on. -1: nothing known to check by (the look's pieces not read yet), or the
// ped unreadable now; else how many, listed in *left.
int leftOver(int w, const Ped& p, std::vector<metaped::Worn>* left, bool freshWardrobe = false) {
    left->clear();
    const Back& b = g_back[w];
    if (b.donor.empty()) return -1;  // (an exact list from a hidden ped, or one Restore worked out for itself just now)
    std::vector<metaped::Worn> on;
    if (!piecesOn(p, &on)) return -1;
    const std::vector<uint32_t>& mine = wardrobeOf(w, freshWardrobe);
    for (const metaped::Worn& x : on)
        if (has(b.donor, x.item) && !has(b.base, x.item) && !has(mine, x.item) && !has(b.chosen, x.item) &&
            !std::any_of(b.before.begin(), b.before.end(), [&x](const metaped::Worn& y) { return y.item == x.item; }))
            left->push_back(x);
    return int(left->size());
}
// Worker fiber: the look's pieces off lead w (on p): clothes, accessories and hair one by one, by item. False when a piece
// of the look's head or body is among them (it can't just come off: they need building again).
bool takeOffPieces(int w, const Ped& p, const std::vector<metaped::Worn>& left) {
    bool body = false;
    for (const metaped::Worn& x : left) {
        if (metaped::bodyPart(x.cat)) { body = true; continue; }
        std::string why;
        if (!metaped::removeItem(p, x.item, &why))
            util::log("way back: %s: %s:%08X wouldn't come off: %s", whoName(w), metaped::name(x.cat).c_str(), x.item, why.c_str());
    }
    return !body;
}
// How lead w (on p) differs from what they wore before their first look (g_back[w].before): pieces to take off (not worn
// then: clothes, accessories, hair), pieces to put back (worn then), and head or body pieces that differ (those only a
// fresh build can change). False when the ped can't be read now.
// body: a head or body piece differs (a fresh build's job); other: a piece of a category with no name differs (tattoos,
// makeup, skin detail: the game's dressing brings them, a build doesn't change them, and they're never worth a build).
struct Diff { std::vector<metaped::Worn> extra, missing; bool body = false, other = false; bool empty() const { return extra.empty() && missing.empty() && !body && !other; } };
bool diffBefore(const std::vector<metaped::Worn>& want, const Ped& p, Diff* d) {
    *d = Diff{};
    std::vector<metaped::Worn> on;
    if (!piecesOn(p, &on)) return false;
    auto in = [](const std::vector<metaped::Worn>& v, uint32_t item) { return std::any_of(v.begin(), v.end(), [item](const metaped::Worn& x) { return x.item == item; }); };
    // A piece of a category that isn't clothing, an accessory or hair (the body, and the categories Kerosene has no name
    // for: tattoos, makeup, skin detail) comes with the build and the game's dressing, not one by one: in game
    // (2026-12-11) eight of them "didn't go back on" by key, 4 s of loads, and the next dressing brought them all.
    auto sort = [d](const metaped::Worn& x, std::vector<metaped::Worn>& list) {
        if (metaped::bodyPart(x.cat)) d->body = true;
        else if (!metaped::listable(x.cat)) d->other = true;
        else list.push_back(x);
    };
    for (const metaped::Worn& x : on)
        if (!in(want, x.item)) sort(x, d->extra);
    for (const metaped::Worn& x : want)
        if (!in(on, x.item)) sort(x, d->missing);
    return true;
}
// Worker fiber: lead w (on p) made to wear exactly what they wore before their first look, piece by piece: extra pieces
// off by item, missing ones back on by their own key (loaded first). True when only the head or body (if anything)
// still differs; *d says what's left.
bool exact(int w, const std::vector<metaped::Worn>& want, const Ped& p, Diff* d) {
    std::vector<uint32_t> tried;  // a piece that didn't go on isn't tried again (each try waits for its files)
    for (int pass = 1; pass <= 3; ++pass) {
        if (!diffBefore(want, p, d)) return false;
        d->missing.erase(std::remove_if(d->missing.begin(), d->missing.end(),
                                        [&tried](const metaped::Worn& x) { return std::find(tried.begin(), tried.end(), x.item) != tried.end(); }),
                         d->missing.end());
        if (d->extra.empty() && d->missing.empty()) break;
        util::log("way back: %s against what they wore (pass %d): off %s; back on %s", whoName(w), pass,
                  named(d->extra).c_str(), named(d->missing).c_str());
        for (const metaped::Worn& x : d->extra) metaped::removeItem(p, x.item, nullptr);
        for (const metaped::Worn& x : d->missing) {
            tried.push_back(x.item);
            metaped::PieceKey k = x.key;
            if (x.keyAt < 0 && !metaped::pieceKey(p, x.item, &k)) {
                util::log("way back: %s:%08X has no key for this body: it can't go back on by itself", metaped::name(x.cat).c_str(), x.item);
                continue;
            }
            for (int i = 0; i < 40 && metaped::pieceLoaded(k) == 0; ++i) {
                if (i % 10 == 0) metaped::requestPiece(k, nullptr);
                WAIT(50);
            }
            if (!metaped::wearPiece(p, k)) util::log("way back: %s:%08X didn't go back on", metaped::name(x.cat).c_str(), x.item);
        }
        WAIT(300);
    }
    // Only clothing, accessories and hair count against the result: a body piece differing is d->body (a fresh build's job)
    if (!diffBefore(want, p, d)) return false;
    d->missing.erase(std::remove_if(d->missing.begin(), d->missing.end(),
                                    [](const metaped::Worn& x) { return !(metaped::listable(x.cat) || metaped::hair(x.cat)); }),
                     d->missing.end());
    return d->extra.empty() && d->missing.empty();
}

// Worker fiber: lead w exactly as before their look, nothing of it left and nothing added. The game's held outfit
// cleared, built afresh from their story record (`rebuild`), dressed from their wardrobe; then piece by piece:
//   - what they wore before their first look known (g_back[w].before, taken when it went on): exactly that, every piece
//     (extra off, missing back on), and a fresh build again if the head or body differs;
//   - not known (a look worn before this build): every piece of the look (read off a hidden ped) that isn't their base
//     or their wardrobe's comes off.
// Then watched `watchSeconds` (the game can put pieces back). True when it holds; what they wear is kept as them.
// `toTarget` false (an outfit goes on next): only the look comes off; what they wore before isn't put back.
bool restoreLead(int w, Ped p, bool rebuild, double watchSeconds, const char* why, bool toTarget = true) {
    struct NotKept { NotKept() { wardrobe::recordHeld(false); } ~NotKept() { wardrobe::recordHeld(true); } } notKept;
    know(w, p);
    Back& b = g_back[w];
    std::vector<metaped::Worn> now, left;
    piecesOn(p, &now);
    util::log("way back: %s (%s): on them now: %s", whoName(w), why, named(now).c_str());
    // What they're put back in, piece for piece: what they wore before their first look (Restore); else, when they're built
    // afresh (which drops what the wardrobe doesn't hold), what they wore when last seen without the look. A guard
    // put-back that needs no fresh build only takes the look's pieces off: what else they wear now is theirs.
    const bool first = !b.before.empty() && !b.restored;
    std::vector<metaped::Worn> target = !toTarget ? std::vector<metaped::Worn>{} : first ? b.before : rebuild ? b.self : std::vector<metaped::Worn>{};
    if (!target.empty()) util::log("way back: %s %s: %s", whoName(w), first ? "before the look" : "as last seen without the look", named(target).c_str());
    // The look's pieces couldn't be read off a hidden ped: worked out here, for this Restore only (never kept: a guess
    // could take a piece of theirs for the look's). What's on them that the target doesn't have, or failing that, what
    // isn't their wardrobe's or base.
    const bool guessed = b.donor.empty();
    if (guessed) {
        const std::vector<uint32_t>& mine = wardrobeOf(w, true);
        for (const metaped::Worn& x : now) {
            const bool theirs = !target.empty() ? std::any_of(target.begin(), target.end(), [&x](const metaped::Worn& y) { return y.item == x.item; })
                                                : has(mine, x.item) || has(b.base, x.item);
            if (!theirs && !has(b.donor, x.item)) b.donor.push_back(x.item);
        }
        util::log("way back: the look's pieces worked out from what's on them (no hidden ped): %s", named(now).c_str());
    }
    struct Forget { Back& b; bool on; ~Forget() { if (on) { b.donor.clear(); b.donorModel = 0; b.donorLook = -1; } } } forget{b, guessed};
    const uint32_t lead = w ? kJason : kLucia;
    auto clean = [&](Diff* d) {  // true when nothing of the look is on them and (with a target) they wear exactly that
        p = game::me();
        if (!target.empty()) return exact(w, target, p, d) && !d->body;
        int n = leftOver(w, p, &left, true);
        for (int pass = 0; pass < 3 && n > 0; ++pass) {
            if (!takeOffPieces(w, p, left)) break;
            WAIT(400);
            n = leftOver(w, p, &left);
        }
        d->body = n > 0;
        d->extra = left;
        return n == 0;
    };
    Diff d;
    bool ok = false;
    // One fresh build, then dressing in place: the game can give the new ped the outfit it composed for the look a moment
    // later (in game, 2026-12-11: override 51181400 after each build, the head or body of the look with it), so the
    // outfit it holds is cleared and they're dressed from their wardrobe again, in place (no second build, nothing seen),
    // up to three times. A second build only when that doesn't do it.
    const bool guard = std::string(why) == "the guard";  // the guard's own put-backs: one build (it comes again if needed)
    for (int round = 1; round <= (guard ? 1 : 2) && !ok; ++round) {
        wardrobe::clearHeldOutfit();  // the outfit the game holds for them (it can hold the look): kept for Restore Story Outfit
        if (rebuild) {
            const bool rebuilt = game::rebuildStoryCharacter(lead);
            util::log("way back: %s built afresh from their story record: %s", whoName(w), rebuilt ? "ok" : "FAILED");
            if (!rebuilt) break;  // another try would build them again from wherever this one left control
        }
        for (int dress = 1; dress <= (guard ? 2 : 3) && !ok; ++dress) {
            WAIT(dress == 1 ? 150 : 300);
            wardrobe::clearHeldOutfit();
            const bool dressed = wardrobe::dressFromWardrobe(false);
            WAIT(250);
            ok = clean(&d);
            util::log("way back: %s, build %d, dressing %d (wardrobe %s): %s", whoName(w), round, dress, dressed ? "dressed" : "not dressed",
                      ok ? (d.other ? "clean but for tattoos, makeup or skin detail" : "clean")
                         : (d.body ? "the head or body differs" : ("left: " + named(d.extra) + "; missing: " + named(d.missing)).c_str()));
            if (ok && d.other && dress < (guard ? 2 : 3)) { ok = false; continue; }  // those come with the next dressing
            if (!ok && !d.body) break;  // clothes the game won't change: dressing again won't either
        }
        if (toTarget && !rebuild && target.empty()) target = b.self;  // built afresh from now on: back to them as last seen clean
        if (!ok && !d.body && rebuild) break;  // only clothes differ after a fresh build: a second one gives the same
        rebuild = true;  // a further round builds them afresh
    }
    // Watch: the game can put pieces back a moment later (the "flash").
    for (double t = 0; ok && t < watchSeconds; t += 0.5) {
        WAIT(500);
        if (who(game::me()) != w) return true;  // a switch or a cutscene took control: the guard carries on
        Diff now2;
        const bool off = !target.empty() ? (diffBefore(target, game::me(), &now2) && (now2.body || !now2.extra.empty() || !now2.missing.empty())) : leftOver(w, game::me(), &left) > 0;
        if (off) {
            util::log("way back: the game changed %s again after %.1f s: %s", whoName(w), t + 0.5,
                      !target.empty() ? ("off " + named(now2.extra) + "; back on " + named(now2.missing) + (now2.body ? "; head or body" : "")).c_str() : named(left).c_str());
            ok = clean(&d);
            for (int again = 0; again < 2 && !ok && d.body; ++again) {  // a head or body of the look's again: dressed in place
                wardrobe::clearHeldOutfit();
                wardrobe::dressFromWardrobe(false);
                WAIT(300);
                ok = clean(&d);
            }
            if (!ok && d.body) {  // still: one more fresh build
                wardrobe::clearHeldOutfit();
                game::rebuildStoryCharacter(lead);
                wardrobe::dressFromWardrobe(false);
                WAIT(300);
                ok = clean(&d);
            }
        }
    }
    piecesOn(game::me(), &now);
    if (!ok) {
        util::log("way back: %s isn't back as they were: %s; they wear %s", whoName(w),
                  d.body ? "the head or body differs" : ("left: " + named(d.extra) + "; missing: " + named(d.missing)).c_str(), named(now).c_str());
        return false;
    }
    b.self = now;
    save();
    util::log("way back: %s is back exactly as %s: they wear %s", whoName(w), !target.empty() ? "they were" : "they are without the look's pieces",
              named(now).c_str());
    return true;
}

// Worker fiber: put character w's look on p. quiet: the watcher's put-backs (logged, not announced).
bool apply(int w, const Ped& p, bool quiet) {
    g_applying = true;
    std::string why;
    const State st = g_st[w];
    // What they wore before, so the pieces the look shares with it aren't watched. Not when a look of theirs is already on
    // (another outfit of the same character, Wear Again): every piece is then the look's.
    std::vector<metaped::Component> before;
    if (!g_watching[w] || !showing(w, p)) metaped::look(p, &before, nullptr);
    const looks::Result r = looks::wearFrom(p, st.model, st.look, &why);
    g_lastApply = util::now();
    if (r == looks::Result::Done) {
        remember(w, p, before);
        g_back[w].guard = true;  // the look's own pieces are read when it's taken off (know)
        g_back[w].paused = false;
        save();
        g_watching[w] = true;
        g_applying = false;
        util::log("wear look: %s in %s's look %d (%zu head/body/hair pieces kept watch on)%s", whoName(w), modelLabel(st.model).c_str(), st.look,
                  g_expect[w].size(), quiet ? ", put back" : "");
        return true;
    }
    g_applying = false;
    util::log("wear look: %s in %s's look %d: %s (%s)", whoName(w), modelLabel(st.model).c_str(), st.look, looks::text(r), why.c_str());
    if (!quiet) util::notify(i18n::tr("Wear Their Look: %s's look didn't go on: %s").c_str(), modelLabel(st.model).c_str(), i18n::tr(why).c_str());
    return false;
}
}  // namespace

int* mode() { load(); return &g_mode; }
bool* keep() { load(); return &g_keep; }
bool* match() { load(); return &g_match; }
void saveSettings() { save(); }

bool active() {
    load();
    const int w = who(game::me());
    return w >= 0 && g_st[w].on;
}
std::string status() {
    load();
    const int w = who(game::basePed());
    if (w < 0) return i18n::tr("-");
    if (!g_st[w].on) return util::fmt(i18n::tr("%s as themselves").c_str(), whoName(w));
    return util::fmt(i18n::tr("%s as %s").c_str(), whoName(w), modelLabel(g_st[w].model).c_str()) +
           (g_paused[w] ? " " + i18n::tr("(paused)") : std::string());
}
uint64_t model() { load(); const int w = who(game::basePed()); return w >= 0 && g_st[w].on ? g_st[w].model : 0; }
int look() { load(); const int w = who(game::basePed()); return w >= 0 ? g_st[w].look : 0; }

// Wear look `index` of `model` (worker fiber). Called with you as anyone: a model you became is left first (you go back
// to your story character, then wear the look). False: the model has no look to wear, or it's not a person (the caller
// then becomes the model instead, and says why).
int start(uint64_t model, int index, std::string* why) {
    load();
    if (game::transformed() && !game::restoreOriginal()) { if (why) *why = i18n::tr("couldn't go back to your story character first"); return 0; }
    Ped me = game::me();
    int w = who(me);
    if (w < 0) { if (why) *why = i18n::tr("you aren't Jason or Lucia right now"); return 0; }
    std::string lw;
    const int n = looks::countOf(me, model, &lw);
    if (n <= 0) { if (why) *why = n < 0 ? lw : i18n::tr("it has no look of its own in the game's outfit data"); return 0; }

    // Match Body: the lead whose body the look was made for wears it.
    const char body = bodyOf(model);
    const int fits = leadFor(body);
    bool switched = false;
    if (g_match && fits >= 0 && fits != w) {
        std::string sw;
        if (!game::switchLead(fits == 1, &sw)) {
            util::notify(i18n::tr("%s's look is made for %s's body, and Kerosene couldn't switch you to %s: %s. Try again on foot "
                                  "in free roam, or turn Match Body off (Model Changer > Wear Their Look) to wear it as %s").c_str(),
                         modelLabel(model).c_str(), whoName(fits), whoName(fits), sw.c_str(), whoName(w));
            return -1;
        }
        switched = true;
        me = game::me();
        w = who(me);
        if (w != fits) { util::notify("%s", i18n::tr("The character switch didn't finish: pick the character again").c_str()); return -1; }
    }

    // What they wear now, before their first look: Restore puts exactly this back. Not taken while a look (or a piece of
    // the last one) is on them: a second look keeps the snapshot of the first.
    if (!g_st[w].on) {
        std::vector<metaped::Worn> now, left;
        if (piecesOn(me, &now) && (g_back[w].donor.empty() || leftOver(w, me, &left, true) == 0)) {
            g_back[w].before = now;
            g_back[w].restored = false;
            g_back[w].chosen.clear();  // `before` holds what's theirs now
            util::log("way back: %s before the look: %s", whoName(w), named(now).c_str());
        }
    }
    const State before = g_st[w];
    g_st[w] = {model, std::max(0, std::min(index, n - 1)), true};
    g_paused[w] = false;
    g_winCount = 0;
    if (!apply(w, me, false)) {
        g_st[w] = before;
        if (switched) {  // you're the other lead now: say so, and don't become the model instead
            util::notify(i18n::tr("You're %s now, but the game didn't put %s's look on: try again").c_str(), whoName(w), modelLabel(model).c_str());
            return -1;
        }
        if (why) *why = i18n::tr("the game didn't put the look on");
        return 0;
    }
    save();
    if (switched) util::notify(i18n::tr("Switched to %s: %s's look is made for %s's body").c_str(), whoName(w), modelLabel(model).c_str(), whoName(w));
    util::notify(i18n::tr("%s now looks like %s (look %d). Still %s to the game: missions, phone, shops and money work. Revert: Model Changer > Wear Their Look").c_str(),
                 whoName(w), modelLabel(model).c_str(), g_st[w].look, whoName(w));
    if (body == 'k' || body == 'i')
        util::notify(i18n::tr("%s's look is made for a child's body: on %s it can look stretched").c_str(), modelLabel(model).c_str(), whoName(w));
    else if (body == 'M' || body == 'F' || body == 'b')
        util::notify(i18n::tr("%s's look is made for a bigger body: on %s some of it can look off").c_str(), modelLabel(model).c_str(), whoName(w));
    else if (fits >= 0 && fits != w)
        util::notify(i18n::tr("Match Body is off: %s's look is made for %s's body, so on %s it can look stretched").c_str(),
                     modelLabel(model).c_str(), whoName(fits), whoName(w));
    ui::refresh();
    return 1;
}

// Another of the character's looks (dir +1 / -1), as a job.
void nextLook(int dir) {
    load();
    const int w = who(game::me());
    if (w < 0 || !g_st[w].on) return util::notify("%s", i18n::tr("Wear a character's look first (Model Changer > Choose a Model)").c_str());
    jobs::post(i18n::tr("Changing the look").c_str(), [w, dir] {
        const Ped me = game::me();
        const int n = looks::countOf(me, g_st[w].model);
        if (n <= 0) return util::notify("%s", i18n::tr("This character's looks can't be read right now").c_str());
        g_st[w].look = ((g_st[w].look + dir) % n + n) % n;
        g_paused[w] = false;
        if (apply(w, me, false)) {
            save();
            util::notify(i18n::tr("%s: look %d of %d").c_str(), modelLabel(g_st[w].model).c_str(), g_st[w].look, n);
        }
        ui::refresh();
    });
}

// Back to yourself (a job): Jason's or Lucia's own look, then the clothes their wardrobe says they wear.
void revert() {
    load();
    const int w = who(game::me());
    if (w < 0) return util::notify("%s", i18n::tr("Revert works as Jason or Lucia: Restore Original Character first").c_str());
    if (!g_st[w].on) return util::notify(i18n::tr("%s already looks like themselves").c_str(), whoName(w));
    g_st[w].on = false;
    g_paused[w] = false;
    g_expect[w].clear();
    g_watching[w] = false;
    save();
    g_back[w].guard = true;
    g_back[w].paused = false;
    save();
    jobs::post(i18n::tr("Back to your own look").c_str(), [w] {
        const bool ok = restoreLead(w, game::me(), true, 1.5, "Revert");
        if (ok) { g_back[w].restored = true; save(); }
        if (ok) util::notify(i18n::tr("%s looks like themselves again").c_str(), whoName(w));
        else util::notify(i18n::tr("The game keeps dressing %s in that look: press Restore Original Character again outside a mission "
                                   "or cutscene (ViceHook.log, \"way back\")").c_str(), whoName(w));
        ui::refresh();
    });
}

bool anyOn() {
    load();
    return g_st[0].on || g_st[1].on;
}
bool anyWorn() {
    load();
    return anyOn() || g_back[0].guard || g_back[1].guard;
}

// Restore Original Character (worker fiber, waits). A worn look is kept on purpose, across loads and restarts (Keep It
// On), so the ped you see after a restart can be Jason or Lucia in someone's look: the game says they're your own
// character, and Restore used to stop there ("You're already your own character"). Now both leads' saved looks are
// switched off (neither comes back after a load or a swap) and the lead you are goes back to themselves with nothing of
// the look left and nothing added (restoreLead). 0: nothing to do (no look ever worn, or nothing of it on you); 1: done;
// -1: a piece of the look stayed (said). `whoOut` gets the lead you are ("" when neither).
// An outfit went on you (the wardrobe's outfits, 0.11.0): its clothes, accessories and hair are yours, so the guard never
// takes one off as the last look's (a jacket the look had too). Not while a look is on (the outfit is worn in it).
void chose(const Ped& p) {
    load();
    const int w = who(p);
    if (w < 0 || g_st[w].on) return;
    std::vector<metaped::Worn> on;
    if (!piecesOn(p, &on)) return;
    Back& b = g_back[w];
    size_t added = 0;
    for (const metaped::Worn& x : on)
        if ((metaped::listable(x.cat) || metaped::hair(x.cat)) && !has(b.chosen, x.item)) b.chosen.push_back(x.item), ++added;
    if (b.chosen.size() > 400) b.chosen.erase(b.chosen.begin(), b.chosen.end() - 400);
    if (added) save();
}
int takeOff(std::string* whoOut, bool forOutfit) {
    load();
    if (!anyWorn()) return 0;
    const bool wasOn = anyOn();
    const Ped me = game::me();
    const int w = who(me);
    if (whoOut) *whoOut = w >= 0 ? whoName(w) : "";
    // Nothing of the look on them: they're themselves. Asked only once this way back has put them back at least once (or
    // knows what they wore before the look): a lead last "restored" by an earlier build can wear what that build put on
    // (its default look's hair and clothes), which isn't the look's, so the first Restore always builds them afresh.
    if (!wasOn && w >= 0 && (forOutfit || g_back[w].restored || !g_back[w].before.empty())) {
        know(w, me);
        std::vector<metaped::Worn> left;
        if (leftOver(w, me, &left, true) == 0) return 0;
    }
    for (int i = 0; i < 2; ++i) {
        if (g_st[i].on) util::log("way back: %s's saved look (%s) switched off by %s", whoName(i), modelLabel(g_st[i].model).c_str(),
                                  forOutfit ? "an outfit" : "Restore Original Character");
        g_st[i].on = false;
        g_paused[i] = false;
        g_expect[i].clear();
        g_watching[i] = false;
        g_back[i].paused = false;
        g_back[i].fixes = 0;
        g_back[i].bad = 0;
    }
    save();
    if (w < 0) return wasOn ? 1 : 0;  // you're neither lead: the saved looks are off, the guard sees to them later
    g_back[w].guard = true;
    // An outfit going on next (forOutfit): the look off and nothing more (the outfit is what they'll wear), not watched.
    const bool ok = forOutfit ? restoreLead(w, me, true, 0.0, "an outfit", false) : restoreLead(w, me, true, 1.5, "Restore Original Character");
    if (ok) {  // put back once: later wardrobe changes are theirs (the snapshot only protects their pieces now)
        g_back[w].restored = true;
        save();
    }
    if (!ok)
        util::notify(i18n::tr("The game keeps dressing %s in that look: press Restore Original Character again outside a mission "
                              "or cutscene (ViceHook.log, \"way back\")").c_str(), whoName(w));
    ui::refresh();
    return ok ? 1 : -1;
}

// The guard (UI fiber, from tick): a lead who has worn a look and wears none now is looked at twice a second; a piece of
// the look on them two looks in a row (1 s) and it comes off (a job): clothes and hair by item, a head or body by
// building them afresh. More than 4 times in a minute: paused, and said.
void backTick(double now) {
    if (now < g_backNext) return;
    g_backNext = now + 0.5;
    const Ped me = game::me();
    const int w = who(me);
    if (w < 0 || g_st[w].on || !g_back[w].guard || g_back[w].paused || g_applying || jobs::busy()) return;
    if (now - g_controlSince < kAfterControl || CAM::IS_SCREEN_FADED_OUT() || STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS()) return;
    if (g_back[w].donor.empty() && g_st[w].model && !g_back[w].learning) {
        // The look's pieces not read yet (a look worn before this build, or the other lead): read once, as a job.
        g_back[w].learning = true;
        jobs::post(i18n::tr("Back to your own look").c_str(), [w, me] { if (game::me() == me) know(w, me); });
        return;
    }
    std::vector<metaped::Worn> left;
    const int n = leftOver(w, me, &left);
    if (n <= 0) {
        g_back[w].bad = 0;
        // nothing of the look on them: this is them now (a wardrobe change included), what the guard puts back
        std::vector<metaped::Worn> on;
        if (n == 0 && piecesOn(me, &on) && itemsOf(on) != itemsOf(g_back[w].self)) {
            g_back[w].self = on;
            if (now - g_back[w].selfSaved > 5.0) { g_back[w].selfSaved = now; save(); }
        }
        return;
    }
    if (++g_back[w].bad < 2) return;
    g_back[w].bad = 0;
    Back& b = g_back[w];
    if (now - b.winStart > 60.0) b.winStart = now, b.fixes = 0;
    if (++b.fixes > 4) {
        b.paused = true;
        util::log("way back: the game put the look's pieces back on %s %d times in a minute: paused (%s)", whoName(w), b.fixes - 1, named(left).c_str());
        util::notify(i18n::tr("The game keeps dressing %s in a look they wore: press Restore Original Character outside a mission or cutscene").c_str(),
                     whoName(w));
        return;
    }
    bool body = false;
    for (const metaped::Worn& x : left) body |= metaped::bodyPart(x.cat);
    util::log("way back: pieces of the look they wore are on %s again: %s", whoName(w), named(left).c_str());
    jobs::post(i18n::tr("Back to your own look").c_str(), [w, me, body] {
        if (game::me() != me) return;
        restoreLead(w, me, body, 2.0, "the guard");
    });
}

// UI fiber, every frame (cheap: a look at the character twice a second while a look is worn).
void tick(double now) {
    load();
    if (now < g_next) return;
    g_next = now + kEvery;
    const Ped me = game::me();
    const int w = who(me);
    if (me != g_lastMe) { g_lastMe = me; g_controlSince = now; }  // a new ped (a load, a switch): give the game a moment
    backTick(now);  // the way back: a lead who wears no look kept in their own
    if (w < 0 || !g_st[w].on || !g_keep || g_paused[w] || g_applying || jobs::busy()) return;
    if (now - g_controlSince < kAfterControl || now - g_lastApply < kAgainAfter) return;
    if (CAM::IS_SCREEN_FADED_OUT() || STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS()) return;
    if (showing(w, me)) return;
    // The game dressed them again (or the look was never put on this session): put it back.
    if (now - g_winStart > 60.0) g_winStart = now, g_winCount = 0;
    if (++g_winCount > kMostPerMinute) {
        g_paused[w] = true;
        util::log("wear look: the game put %s's own look back %d times in a minute: paused", whoName(w), g_winCount - 1);
        util::notify(i18n::tr("Wear Their Look paused: the game keeps dressing %s itself (a mission outfit?). Wear Again in Model Changer > Wear Their Look").c_str(),
                     whoName(w));
        return;
    }
    const bool first = !g_watching[w];
    jobs::post(i18n::tr("Putting the look back").c_str(), [w, me, first] {
        if (game::me() != me) return;
        apply(w, me, !first);
    });
}

// Wear Again: the watcher un-paused and the look put on now.
void again() {
    load();
    const int w = who(game::me());
    if (w < 0 || !g_st[w].on) return util::notify("%s", i18n::tr("Wear a character's look first (Model Changer > Choose a Model)").c_str());
    g_paused[w] = false;
    g_winCount = 0;
    jobs::post(i18n::tr("Putting the look back").c_str(), [w] { apply(w, game::me(), false); ui::refresh(); });
}

// The simulator: forget what was loaded (a new session).
void testReset() { for (Back& b : g_back) b = Back{}; g_loaded = false; g_st[0] = g_st[1] = State{}; g_expect[0].clear(); g_expect[1].clear(); g_watching[0] = g_watching[1] = false; g_paused[0] = g_paused[1] = false; }
}  // namespace wearlook
