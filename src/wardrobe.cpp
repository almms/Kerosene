// Kerosene - wardrobe: the story characters' clothing, hair and cosmetics through the game's own inventory.
//
// GTA VI keeps Jason's and Lucia's clothes as inventory items (the same item database the shops sell from):
//   root ─ character (item 0x4F31C2D3, one per story character) ─ wardrobe (0x350BCC77 in slot 0x3DABBFA7)
//        ─ every clothing / cosmetic item the character owns, in its category slot, flag byte +0x28 = worn.
// Reading that tree tells exactly what the character has on; _INVENTORY_EQUIP_ITEM_WITH_GUID puts an owned item
// on, and VI_GIVE_ITEM_TO_PED_ASYNC adds one the character doesn't own yet.
//
// Clothing for any ped (0.10.0, NPC Inspector > Clothing): the CMetaPed load-and-equip path by nvianin
// (github.com/nvianin, GitHub issue #1); see metaped.cpp.
//
// Character Looks (0.10.0, on the same page for any ped): the model's own looks, each a whole outfit, put on by the
// game's own dressing; by dschmidt10 (github.com/dschmidt10, pull request #26); see looks.cpp.
//
// Translations (0.10.0): item, category and notification text in the selected language, by xuanwoa
// (github.com/xuanwoa, pull request #15).
#include "kerosene.h"

#include <algorithm>
#include <map>
#include <set>

namespace wardrobe {
namespace {
// name: the key the code uses (kPlaces, kParts); group 0 clothing, 1 hair & body; male / female: what the menu calls it on
// a man's or a woman's pages (0.11.0: the game files men's swim and dive tops under the same item type as bikini tops).
struct CatCategory { const char* name; int group; const char* male; const char* female; };
// gender 0 any, 1 male, 2 female; flags: 1 locked behind progress, 2 an award, 4 never sold, 8 story only (0.11.0)
// parts: the category whose body places and MetaPed parts the piece has (its game type). The 0.11.0 audit lists some
// pieces under a better category (leggings the game files as pants); they still take off and replace what their type does.
struct CatItem { uint32_t id; uint16_t cat; uint16_t name, variant; uint8_t gender, flags; uint16_t parts; };
// Customization outside the catalog (0.11.0): MetaPed pieces from the game's kit table and Jason's and Lucia's story
// outfit sets, put on the live look by key (item, pack), and the phone cases (inventory items in the phone's slot).
struct ExtraItem { uint32_t item, pack; int16_t cat; uint16_t name, variant; uint8_t gender, kind; };
enum : uint8_t { kExtraStory = 1, kExtraKit = 2, kExtraPhone = 3 };
enum : uint8_t { kFlagLocked = 1, kFlagAward = 2, kFlagUnsold = 4, kFlagStory = 8, kFlagNever = 16 };
#include "wardrobe_catalog.inc"
}  // namespace
}  // namespace wardrobe

namespace wardrobe {
namespace {
constexpr uint64_t kGetInventoryId = 0x5C09919CEC2DCB5Dull;  // (Ped) -> int
constexpr uint64_t kGuidFromItem = 0xE7A37576779202C1ull;    // (inv, parent*, item, slot, out*) -> BOOL
constexpr uint64_t kGetItem = 0x3B546F7668FF1710ull;         // (inv, guid*, out*) -> BOOL
constexpr uint64_t kGetChild = 0xD4C7C4BB3265B7A0ull;        // (inv, guid*, index, out*) -> BOOL
constexpr uint64_t kEquip = 0x7AD89F2F8CBCEE1Dull;           // (inv, guid*, BOOL on, Hash reason) -> int
constexpr uint32_t kCharacterItem = 0x4F31C2D3u, kWardrobeItem = 0x350BCC77u, kWardrobeSlot = 0x3DABBFA7u;
constexpr uint32_t kMale = 0x28B9713Fu, kFemale = 0xF31883A7u;  // the body item every wardrobe holds
// The body item is in the catalog too (category "Other", named Male / Female): it's never taken off, listed as worn
// clothing or counted as a piece (issue #13: Take Off Everything sent it for removal).
bool isBody(uint32_t item) { return item == kMale || item == kFemale; }

// INVENTORY_GET_INVENTORY_ITEM's record: +0x00 GUID, +0x10 item, +0x14 parent GUID, +0x24 slot, +0x28 worn,
// +0x30 quantity, +0x38 child count.
struct Rec {
    alignas(16) uint8_t b[128] = {};
    const uint64_t* guid() const { return reinterpret_cast<const uint64_t*>(b); }
    uint32_t u32(int o) const { uint32_t v; memcpy(&v, b + o, 4); return v; }
    uint32_t item() const { return u32(0x10); }
    uint32_t slot() const { return u32(0x24); }
    bool worn() const { return b[0x28] != 0; }
    uint32_t kids() const { return u32(0x38); }
    bool hasParent() const { return u32(0x14) | u32(0x18) | u32(0x1C) | u32(0x20); }
};

bool get(int inv, const uint64_t* guid, Rec* r) {
    *r = Rec{};
    return vh::invoke<BOOL>(kGetItem, inv, guid, r->b, FALSE) != FALSE;
}
bool child(int inv, const uint64_t* guid, int i, Rec* r) {
    *r = Rec{};
    return vh::invoke<BOOL>(kGetChild, inv, guid, i, r->b) != FALSE;
}
}  // namespace

int inventoryOf(const Ped& p) { return game::exists(p) ? vh::invoke<int>(kGetInventoryId, p) : -1; }

bool load(const Ped& p, Contents* out, std::string* why, int want) {
    *out = Contents{};
    const int inv = inventoryOf(p);
    out->inv = inv;
    if (inv == -1) {
        if (why) *why = "this ped has no wardrobe (only the story characters do)";
        return false;
    }
    // Any wardrobe, then up to the root.
    alignas(16) uint64_t zero[4] = {}, g[4] = {};
    if (!vh::invoke<BOOL>(kGuidFromItem, inv, zero, kWardrobeItem, kWardrobeSlot, g)) {
        if (why) *why = "no wardrobe in this character's inventory";
        return false;
    }
    Rec r;
    for (int up = 0; up < 8 && get(inv, g, &r) && r.hasParent(); ++up) memcpy(g, r.b + 0x14, 16);
    // Which story character: asked for (1 Jason, 0 Lucia), else the ped's own persistent character.
    int male = want;
    if (male < 0) {
        const uint32_t ch = uint32_t(vh::invoke<int>(0xE14D40F7F7B2B95Dull, p));
        male = ch == 0xD058819Fu ? 0 : 1;  // Lucia, else Jason
    }
    // Each character under the root: pick the one whose body item matches the ped.
    Rec root;
    if (!get(inv, g, &root)) {
        if (why) *why = "inventory root unreadable";
        return false;
    }
    std::vector<Contents> found;
    for (uint32_t i = 0; i < root.kids() && i < 64; ++i) {
        Rec c;
        if (!child(inv, g, int(i), &c) || c.item() != kCharacterItem) continue;
        for (uint32_t j = 0; j < c.kids() && j < 256; ++j) {
            Rec w;
            if (!child(inv, c.guid(), int(j), &w) || w.item() != kWardrobeItem) continue;
            Contents k;
            k.inv = inv;
            k.characterSlot = c.slot();
            memcpy(k.wardrobe, w.b, 16);
            for (uint32_t n = 0; n < w.kids() && n < 8192; ++n) {
                Rec e;
                if (!child(inv, w.guid(), int(n), &e)) continue;
                if (e.item() == kMale) k.male = 1;
                if (e.item() == kFemale) k.male = 0;
                Owned o;
                o.item = e.item();
                o.slot = e.slot();
                o.worn = e.worn();
                memcpy(o.guid, e.b, 16);
                k.items.push_back(o);
            }
            found.push_back(std::move(k));
        }
    }
    if (found.empty()) {
        if (why) *why = "no character wardrobe found";
        return false;
    }
    size_t best = 0;
    for (size_t i = 0; i < found.size(); ++i)
        if (found[i].male == male) { best = i; break; }
    *out = std::move(found[best]);
    return true;
}

int equip(int inv, const uint64_t guid[2], bool on, uint32_t reason) {
    alignas(16) uint64_t g[4] = {guid[0], guid[1], 0, 0};
    return vh::invoke<int>(kEquip, inv, g, on ? TRUE : FALSE, reason);
}

// ============================================================================================
//  Menu
// ============================================================================================
namespace {
constexpr uint32_t kJason = 0x072B3FF4u, kLucia = 0xD058819Fu;
int g_who = 0;                 // 0 automatic (the character you are), 1 Jason, 2 Lucia
bool g_ownedOnly = false, g_allGenders = false;  // 0.10.0: the whole catalog by default (people only saw what they owned)
bool g_hoverPreview = true;

// Hover-to-preview state: temporarily applies hovered clothing/cosmetics on the live MetaPed look
// and restores the pre-preview baseline when leaving the category or moving to a non-item row.
struct HoverPreview {
    bool active = false;
    bool isStory = false;
    Ped ped;
    uint64_t model = 0;
    uint32_t appliedId = 0;
    std::vector<uint32_t> appliedCats;
    std::vector<metaped::Worn> baselineWorn;
    std::vector<metaped::Worn> removedBaseline;
    // Debounce / pending state (UI fiber)
    uint64_t seq = 0;
    uint32_t pendingId = 0;
    bool pendingStory = false;
    Ped pendingPed;
    double pendingAt = 0;
    bool wantRestore = false;
} g_hover;
std::vector<uint32_t> g_catRowIds;      // item id per row in g_catMenu (0 for non-item rows)
std::vector<uint32_t> g_liveCatRowIds;  // item id per row in g_liveCat (0 for non-item rows)
int g_catMenu = -1, g_cat = 0, g_wearingMenu = -1, g_outfitsMenu = -1, g_storySave = -1, g_storyDelete = -1;
Contents g_c;                  // the last wardrobe read
bool g_cOk = false;
// Stay Undressed (0.9.2): the game dresses the character again when it rebuilds the look (walking into a safe house or
// another interior, a cutscene, a respawn), so Take Off Everything alone doesn't last. While this is on, wardrobe::tick
// looks at the controlled character twice a second and takes off whatever has come back. Session only, never saved.
bool g_keep = false;
double g_keepNext = 0, g_keepWin = 0;   // next look; start of the current minute
int g_keepCount = 0;                    // removals in this minute (a game that keeps fighting back switches it off)
Ped g_keepPed;                          // whose body-known flag is cached
bool g_keepStory = false;
constexpr double kKeepEvery = 0.4;
constexpr int kKeepMaxPerMinute = 100;
void keepOff(const char* why) {
    if (!g_keep) return;
    g_keep = false;
    util::log("wardrobe: stay undressed off: %s", why);
    util::notify(i18n::tr("Stay Undressed off: %s").c_str(), why);
    ui::refresh();
}
int g_storyKey = -1;  // the story character's body as the game's key builder takes it (reload(); -1 unknown)
int g_male = 1;                // whoMale() as of the last reload()
std::string g_cWhy;
const int kCatCount = int(sizeof(kCats) / sizeof(kCats[0]));
const int kItemCount = int(sizeof(kItems) / sizeof(kItems[0]));

const CatItem* catalog(uint32_t id) {
    // kItems is sorted by category then name; a linear scan of 6k entries is fast enough for menu building,
    // but lookups happen per owned item, so keep an index.
    static std::vector<std::pair<uint32_t, int>> idx;
    if (idx.empty()) {
        idx.reserve(size_t(kItemCount));
        for (int i = 0; i < kItemCount; ++i) idx.emplace_back(kItems[i].id, i);
        std::sort(idx.begin(), idx.end());
    }
    auto it = std::lower_bound(idx.begin(), idx.end(), std::make_pair(id, -1));
    return it != idx.end() && it->first == id ? &kItems[it->second] : nullptr;
}

const char* catSingular(const char* cat) {
    if (!cat) return "Item";
    static const struct { const char* cat; const char* singular; } kMap[] = {
        {"T-Shirts & Tops", "T-Shirt"}, {"Shirts", "Shirt"}, {"Sweatshirts", "Sweatshirt"},
        {"Hoodies", "Hoodie"}, {"Jackets & Coats", "Jacket"}, {"Vests & Gilets", "Vest"},
        {"Bras & Bikini Tops", "Bra"}, {"Bodysuits & Swimsuits", "Swimsuit"},
        {"Dresses & Jumpsuits", "Dress"}, {"Coveralls & Unitards", "Coverall"},
        {"Pants", "Pants"}, {"Shorts", "Shorts"}, {"Skirts", "Skirt"},
        {"Bikini Bottoms & Leggings", "Bikini Bottom"}, {"Leggings", "Leggings"},
        {"Shoes", "Shoes"}, {"Socks", "Socks"}, {"Hats & Caps", "Hat"},
        {"Helmets", "Helmet"}, {"Masks", "Mask"}, {"Glasses", "Glasses"},
        {"Headphones & Earbuds", "Headphones"}, {"Necklaces & Chains", "Necklace"},
        {"Watches", "Watch"}, {"Bracelets", "Bracelet"}, {"Rings", "Ring"},
        {"Gloves", "Gloves"}, {"Bags", "Bag"}, {"Body Armor", "Body Armor"},
        {"Outfits & Uniforms", "Outfit"}, {"Hairstyles", "Hairstyle"},
        {"Hair Color", "Hair Color"}, {"Facial Hair", "Facial Hair"},
        {"Facial Hair & Brow Color", "Brow Color"}, {"Eyebrows", "Eyebrows"},
        {"Makeup", "Makeup"}, {"Nails", "Nails"}, {"Tattoos", "Tattoo"},
        {"Piercings & Earrings", "Piercing"}, {"Grills", "Grill"}, {"Chest Hair", "Chest Hair"},
    };
    for (const auto& m : kMap)
        if (strcmp(cat, m.cat) == 0) return m.singular;
    return "Item";
}

// A category's name on a man's (Jason's) or a woman's (Lucia's) pages.
std::string catTitle(int c, bool male) {
    const char* d = male ? kCats[c].male : kCats[c].female;
    return i18n::name("category", d, d);
}
const int kExtraCount = int(sizeof(kExtras) / sizeof(kExtras[0]));
std::string xlabel(const ExtraItem& x) {
    std::string n = kStr[x.name];
    if (x.variant && kStr[x.variant][0]) n += " (" + std::string(kStr[x.variant]) + ")";
    return n;
}
// An extra piece by item (and pack: a kit item can come in several; 0 the first one listed).
const ExtraItem* extra(uint32_t item, uint32_t pack = 0) {
    const ExtraItem* first = nullptr;
    for (int i = 0; i < kExtraCount; ++i)
        if (kExtras[i].item == item && kExtras[i].kind != kExtraPhone) {
            if (!pack || kExtras[i].pack == pack) return &kExtras[i];
            if (!first) first = &kExtras[i];
        }
    return pack ? nullptr : first;
}
// How the game hands a piece out, for its description (catalog_shop / awards / unlocks, decoded for 0.11.0).
std::string flagNote(const CatItem& c) {
    std::string s;
    if (c.flags & kFlagNever) s += i18n::tr(" The game never unlocks it (probably cut).");
    else if (c.flags & kFlagLocked) s += i18n::tr(" Locked in the game until an award unlocks it.");
    if (c.flags & kFlagAward) s += i18n::tr(" Given by an award.");
    if (c.flags & kFlagUnsold) s += i18n::tr(" Not sold in any shop.");
    if (c.flags & kFlagStory) s += i18n::tr(" Part of a story outfit.");
    return s;
}
std::string label(const CatItem& c) {
    std::string n = kStr[c.name];
    if (n.empty()) {
        const char* base = c.cat < kCatCount ? catSingular(kCats[c.cat].name) : "Item";
        n = util::fmt("%s #%04X", base, c.id & 0xFFFFu);
    }
    if (c.variant && kStr[c.variant][0]) n += " (" + std::string(kStr[c.variant]) + ")";
    if (g_allGenders && c.gender != 0) n += c.gender == 1 ? " [M]" : " [F]";
    return i18n::nameHash("wardrobe_item", c.id, n);
}

// Pre-indexed catalog items per category index (built once for fast menu rebuilds).
const std::vector<int>& catItems(int catIdx) {
    static std::vector<std::vector<int>> idx;
    if (idx.empty()) {
        idx.resize(size_t(kCatCount));
        for (int i = 0; i < kItemCount; ++i) {
            if (kItems[i].cat >= kCatCount || isBody(kItems[i].id)) continue;
            // Merge categories with the same name in the same group (e.g. duplicate "Other").
            int target = kItems[i].cat;
            for (int d = 0; d < target; ++d) {
                if (kCats[d].group == kCats[target].group && strcmp(kCats[d].name, kCats[target].name) == 0) {
                    target = d;
                    break;
                }
            }
            idx[size_t(target)].push_back(i);
        }
    }
    static const std::vector<int> kEmpty;
    return (catIdx >= 0 && catIdx < kCatCount) ? idx[size_t(catIdx)] : kEmpty;
}

// 1 Jason, 0 Lucia, for the character the menu works on.
int whoMale() {
    if (g_who == 1) return 1;
    if (g_who == 2) return 0;
    // The story character whose ped you are (or were before a model change).
    const Ped base = game::basePed();
    for (uint32_t h : {kLucia, kJason}) {
        Ped sp = PERSCHAR::_GET_PERSCHAR_PED_INDEX(PERSCHAR::VI_GET_PERSISTENT_CHARACTER(h));
        if (game::exists(sp) && sp == base) return h == kJason ? 1 : 0;
    }
    // Neither story ped is the one you are (a switch in progress, a ped the game swapped in): ask the ped which story
    // character it is, as the wardrobe read does, before falling back to the character the session started as. Lucia
    // played after a switch used to get Jason's wardrobe here (#76).
    if (game::exists(base)) {
        const uint32_t ch = uint32_t(vh::invoke<int>(0xE14D40F7F7B2B95Dull, base));  // VI_GET_PERSCHAR_CHARACTER_HASH
        if (ch == kLucia) return 0;
        if (ch == kJason) return 1;
        // That native mostly answers 0 for a live ped (bodyshape.cpp): the body you play then. Jason and Lucia are
        // the only story characters with a wardrobe, so a woman's body is Lucia's.
        return PED::IS_PED_MALE(base) ? 1 : 0;
    }
    return game::originalCharacter() == kLucia ? 0 : 1;
}
const char* whoName() { return whoMale() ? "Jason" : "Lucia"; }
std::string whoLabel() { return i18n::name("category", whoName(), whoName()); }

Ped storyPed() {
    Entity pc = PERSCHAR::VI_GET_PERSISTENT_CHARACTER(whoMale() ? kJason : kLucia);
    Ped p = PERSCHAR::_GET_PERSCHAR_PED_INDEX(pc);
    return game::exists(p) ? p : game::basePed();
}

std::vector<std::pair<uint32_t, uint32_t>> g_ownedIdx;  // item id -> index in g_c.items, sorted (rebuilt by reload)

bool reload() {
    g_cWhy.clear();
    g_male = whoMale();
    g_cOk = load(storyPed(), &g_c, &g_cWhy, g_male);
    g_storyKey = game::exists(storyPed()) ? metaped::bodyGender(storyPed()) : -1;
    g_ownedIdx.clear();
    g_ownedIdx.reserve(g_c.items.size());
    for (size_t i = 0; i < g_c.items.size(); ++i) g_ownedIdx.emplace_back(g_c.items[i].item, uint32_t(i));
    std::sort(g_ownedIdx.begin(), g_ownedIdx.end());
    return g_cOk;
}

// The menus look up every catalog item here (6,311 of them): a binary search, not a scan of the wardrobe.
// Two copies of one piece (a wardrobe can hold them): the one being worn counts.
const Owned* owned(uint32_t id) {
    const Owned* first = nullptr;
    for (auto it = std::lower_bound(g_ownedIdx.begin(), g_ownedIdx.end(), std::make_pair(id, 0u)); it != g_ownedIdx.end() && it->first == id; ++it) {
        if (it->second >= g_c.items.size()) continue;
        const Owned* o = &g_c.items[it->second];
        if (o->worn) return o;
        if (!first) first = o;
    }
    return first;
}

const std::vector<char>* versions(int key);
// Whether a catalog piece is listed for the character (Both Genders off). #76 / #89: the catalog's own gender tag decides
// for every tagged piece (all clothing and most accessories carry one: men's 0xBA83522E, women's 0x207EC4AF; checked by
// name: every dress, skirt and bikini is women's, every beard and moustache men's). 0.10.0 asked the game's key builder
// instead for every piece, and it builds a key for the other body's pieces too, so Jason's lists showed Lucia's clothes
// and the other way round (picking one dressed him in hers). The key builder now only decides for untagged pieces
// (hair and brow colours, makeup, tattoos), which is what it was brought in for.
bool genderFits(const CatItem& c, bool male, int key) {
    if (c.gender) return (c.gender == 1) == male;
    if (const std::vector<char>* v = versions(key)) return (*v)[size_t(&c - kItems)] != 0;
    return true;
}
bool fits(const CatItem& c) { return g_allGenders || genderFits(c, g_male == 1, g_storyKey); }
// " (Men's)" / " (Women's)" after a piece's name while both genders are listed, so nobody has to guess whose it is (#76).
std::string genderTag(const CatItem& c, bool both) {
    if (!both || !c.gender) return "";
    return " " + i18n::tr(c.gender == 1 ? "(Men's)" : "(Women's)");
}

std::string wornIn(int cat) {
    std::string out;
    for (const Owned& o : g_c.items) {
        if (!o.worn || isBody(o.item)) continue;
        const CatItem* c = catalog(o.item);
        if (c && c->cat == cat) out += (out.empty() ? "" : ", ") + label(*c);
    }
    return out;
}

// Outfits: lists of worn item ids per character, in Kerosene\outfits.ini.
std::wstring outfitsPath() { return util::dataDir() + L"outfits.ini"; }
void saveOutfits(const util::Ini& ini) {
    util::Ini clean;  // only jason_* / lucia_* / model.* keys (an early 0.4.0 build wrote its header without a newline)
    for (const auto& kv : ini.kv) {
        const std::string& k = kv.first;
        if ((k.rfind("jason_", 0) == 0 || k.rfind("lucia_", 0) == 0 || k.rfind("model.", 0) == 0 || k.rfind("slot.", 0) == 0 ||
             k.rfind("count.", 0) == 0) &&
            k.find(' ') == std::string::npos && !kv.second.empty())
            clean.set(k, kv.second);
    }
    clean.save(outfitsPath(), "# Kerosene saved outfits: jason_N / lucia_N: the item ids each story character wears (Wardrobe > Outfits);\n"
                              "# slot.N = model|outfit: an outfit of any ped, with its model (0.10.0; see docs/DEVELOPING.md);\n"
                              "# =item:category[:key] every piece worn when it was saved (0.11.0, put back 1:1); count.* how many slots\n");
}
void clearStoryOutfit();
uint32_t charHash();
enum class Look { Failed, Live, Respawned, Saved, NotHere };
Look finishLook(bool keepStory, const std::vector<uint32_t>& wentOn, const std::vector<uint32_t>& cameOff);
std::string g_lookWhy;  // why the last change couldn't be shown
double g_dressAt = 0;   // when finishLook last asked the game to build the look (#75: it lands later)
// A story outfit: the wardrobe items worn, as hex ids, and (0.10.0) "live:ID" for each piece Kerosene put on the live
// look because the game wouldn't add it to the wardrobe. Without those a saved outfit lost every such piece.
std::vector<std::pair<uint32_t, uint32_t>> storyLivePieces();       // {item, category} Kerosene put on the live look
void storyLiveWear(uint32_t id, std::string name);                  // worker fiber
// 0.11.0: Jason or Lucia dressed in a whole list of pieces in one build of the game's own (see composeStory below).
struct Piece { uint32_t item, cat; metaped::PieceKey key; bool keyed; };
std::vector<Piece> piecesOn(const Ped& p, std::string* why = nullptr);
struct Composed { bool built = false; double seconds = 0; std::vector<uint32_t> taken, byHand, missing, skipped; };
Composed composeStory(const Ped& sp, const std::vector<uint32_t>& items, const std::vector<uint32_t>& live);
bool takeOffPed(const Ped p, const std::string who, const uint32_t item, const uint32_t cat, const std::string name, bool quiet = false);
bool wearOnPed(const Ped p, const std::string who, const uint32_t id, const std::string name, bool quiet = false, uint32_t pack = 0);
std::set<uint32_t> g_giveRefused;  // asked once per session: the give wait is 2 s
// #75: the outfit's live-look pieces on the story character, checked after the wardrobe's build has landed (dressStoryLive).
struct LiveResult { int put = 0, off = 0, rounds = 0; std::vector<uint32_t> missing; };
LiveResult dressStoryLive(const Ped& p, const std::vector<uint32_t>& live, const std::string& who, double builtAt);
bool wardrobeShows(const Ped& p, std::string* detail);
bool alive(const Ped& p);
uint32_t storyOutfit();
bool lookOnPed(const Ped p, const std::string who, const int index, const bool quiet);
int lastLook(const Ped& p);
void lookReplaced(const Ped& p);  // the wardrobe's build took the place of a Character Look Kerosene put on (#40)
bool lookShowing(const Ped& p, int index);  // that look is the one Kerosene put on, and its pieces are on p now (#40)
Ped persPed();                     // the story character's own ped (no fallback to you)
void phoneCase(uint32_t id, std::string name);  // Extra Pieces > Phone Cases (0.11.0)
bool wearingLook();  // Wear Their Look is on for the character you are: says so (a wardrobe change would be undone)
bool ensureOwned(uint32_t id);  // worker fiber
// The 1:1 list (0.11.0, defined with the outfits of any ped below).
bool exactToken(const std::string& e, std::vector<metaped::Worn>* out);
std::vector<metaped::Worn> everyPiece(const Ped& p);
std::string exactTokens(const std::vector<metaped::Worn>& v);
bool exactly(const Ped& p, const std::vector<metaped::Worn>& want, const std::string& who, std::vector<metaped::Worn>* left);
bool storyHasExact(const std::string& list) { return list.rfind("=", 0) == 0 || list.find(",=") != std::string::npos; }
std::string wornList() {
    std::string s;
    for (const Owned& o : g_c.items)
        if (o.worn) s += util::fmt("%s%08X", s.empty() ? "" : ",", o.item);
    for (const auto& [item, cat] : storyLivePieces()) s += util::fmt("%slive:%08X", s.empty() ? "" : ",", item);
    // #40: a Character Look Kerosene put on (and no wardrobe change since) is part of what the character wears.
    const Ped sp = persPed();
    if (game::exists(sp) && lookShowing(sp, lastLook(sp))) s += util::fmt("%slook:%d", s.empty() ? "" : ",", lastLook(sp));
    return s;
}
// A story character's outfit as saved (0.11.0): the wardrobe items and live pieces (wornList, so the game's own dressing
// keeps it), the character's look from Wear Their Look when one is on (wear:<model>:<look>), and every piece on them now,
// body, hair, makeup and tattoos included (=item:category:key): what the outfit is put back to, 1:1.
std::string storySaveList() {
    std::string s = wornList();
    if (wearlook::active() && wearlook::model())
        s += util::fmt("%swear:%016llX:%d", s.empty() ? "" : ",", (unsigned long long)wearlook::model(), wearlook::look());
    const Ped sp = persPed();
    if (game::exists(sp)) s += exactTokens(everyPiece(sp));
    if (!s.empty() && s[0] == ',') s.erase(0, 1);
    return s;
}
std::string itemName(uint32_t id) {
    const CatItem* c = catalog(id);
    if (!c)
        if (const ExtraItem* x = extra(id)) return xlabel(*x);
    return c ? label(*c) : util::fmt("Item %08X", id);
}
// Worker fiber: dress the story character in a saved list, 1:1: what the outfit doesn't have off (in the wardrobe and on
// the live look), what it has on. A piece the wardrobe no longer holds is added again; one the game won't add goes on the
// live look, as when it's picked in a category.
// Outfit presses (0.11.0): only the newest one is put on. A press while another outfit is still going on used to queue
// behind it, so several presses put on each outfit in turn, seconds apart ("it applies something else, or takes a while").
int g_outfitPress = 0;
void applyList(const std::string& list, std::string what) {
    keepOff("you changed into an outfit");
    const int press = ++g_outfitPress;
    util::toast(i18n::tr("Changing into %s...").c_str(), what.c_str());
    jobs::post(util::fmt("Changing into %s", what.c_str()).c_str(), [list, what, press] {
        if (press != g_outfitPress) return util::log("wardrobe: %s skipped: another outfit was picked after it", what.c_str());
        const double jobStart = util::now();
        // 0.11.0: a look from Wear Their Look comes off first, unless the outfit was saved in a look (wear:): then the
        // outfit's own look replaces it, with no fresh build.
        const bool hasLook = list.rfind("wear:", 0) == 0 || list.find(",wear:") != std::string::npos;
        if (wearlook::active() && !hasLook) wearlook::takeOff(nullptr, true);
        if (!reload()) return util::notify("Wardrobe unavailable: %s", g_cWhy.c_str());
        int n = 0, lookIdx = -1;  // lookIdx (#40): the Character Look the outfit was saved in
        std::vector<uint32_t> want, live, wentOn, cameOff;
        std::vector<metaped::Worn> exact;  // 0.11.0: every piece it had, put back 1:1 at the end
        uint64_t wearModel = 0;
        int wearIdx = 0;
        for (const std::string& raw : util::split(list, ',')) {
            const std::string h = util::trim(raw);
            if (exactToken(h, &exact)) continue;
            if (h.rfind("wear:", 0) == 0) {
                const std::vector<std::string> f = util::split(h.substr(5), ':');
                if (!f.empty()) wearModel = strtoull(f[0].c_str(), nullptr, 16);
                if (f.size() > 1) wearIdx = atoi(f[1].c_str());
                continue;
            }
            if (h.rfind("live:", 0) == 0) {
                if (uint32_t id = uint32_t(strtoul(h.c_str() + 5, nullptr, 16))) live.push_back(id);
            } else if (h.rfind("look:", 0) == 0) {
                lookIdx = atoi(h.c_str() + 5);
            } else if (uint32_t id = uint32_t(strtoul(h.c_str(), nullptr, 16))) {
                want.push_back(id);
            }
        }
        // A piece the wardrobe doesn't hold yet: asked for once (2 s) only when the outfit can't go on in one build; with
        // one build (0.11.0) it goes on as a live piece straight away, the way it went on when it was first worn.
        const bool oneBuild = lookIdx < 0 && !wearModel && metaped::canDress(nullptr);
        for (uint32_t id : want) {
            if (isBody(id) || owned(id) || !catalog(id)) continue;
            if (oneBuild || g_giveRefused.count(id) || !ensureOwned(id)) {
                if (!oneBuild) g_giveRefused.insert(id);
                live.push_back(id);
            }
        }
        reload();
        auto in = [](const std::vector<uint32_t>& v, uint32_t id) { return std::find(v.begin(), v.end(), id) != v.end(); };
        // Take off what the outfit doesn't have (a hat, glasses...), then put on what it does.
        const std::vector<Owned> before = g_c.items;
        for (const Owned& o : before) {
            if (!o.worn || isBody(o.item) || in(want, o.item) || !catalog(o.item)) continue;
            const uint64_t g[2] = {o.guid[0], o.guid[1]};
            equip(g_c.inv, g, false);
            cameOff.push_back(o.item);
            ++n;
            WAIT(0);
        }
        for (uint32_t id : want) {
            const Owned* o = owned(id);
            if (!o || o->worn || isBody(id)) continue;
            const uint64_t g[2] = {o->guid[0], o->guid[1]};
            equip(g_c.inv, g, true);
            wentOn.push_back(id);
            ++n;
            WAIT(0);
        }
        // #75: the wardrobe's build gives the game the wardrobe's pieces only, so every build drops the live-look pieces.
        // When the wardrobe already matches the outfit and the character shows it, there's nothing to build: no build,
        // nothing dropped, and pressing the same outfit again is a no-op instead of a gamble.
        const Ped sp = PERSCHAR::_GET_PERSCHAR_PED_INDEX(PERSCHAR::VI_GET_PERSISTENT_CHARACTER(charHash()));
        // 0.11.0: the whole outfit in one build of the game's (composeStory): the wardrobe's pieces, the ones it won't
        // hold, and every catalog piece of the 1:1 list (hair, colours, makeup). Already wearing it exactly: nothing to do.
        if (lookIdx < 0 && !wearModel && alive(sp) && metaped::canDress(nullptr)) {
            if (!exact.empty() && wentOn.empty() && cameOff.empty()) {
                std::vector<metaped::Worn> now = everyPiece(sp), diff;
                for (const metaped::Worn& x : exact)
                    if (std::none_of(now.begin(), now.end(), [&x](const metaped::Worn& y) { return y.item == x.item; })) diff.push_back(x);
                for (const metaped::Worn& x : now)
                    if (std::none_of(exact.begin(), exact.end(), [&x](const metaped::Worn& y) { return y.item == x.item; })) diff.push_back(x);
                if (diff.empty()) {
                    util::notify(i18n::tr("%s is already in %s").c_str(), whoLabel().c_str(), what.c_str());
                    return ui::refresh();
                }
            }
            // With its 1:1 list the build is that list (what was on them when it was saved); a wardrobe flag left on for a
            // piece that wasn't showing then would put it on, only for the 1:1 pass to take it off again.
            std::vector<uint32_t> items;
            if (!exact.empty()) {
                for (const metaped::Worn& x : exact)
                    if (!metaped::bodyPart(x.cat)) {
                        items.push_back(x.item);
                        if (catalog(x.item) && !owned(x.item) && std::find(live.begin(), live.end(), x.item) == live.end()) live.push_back(x.item);
                    }
            } else {
                items = want;
                for (uint32_t id : live) items.push_back(id);
            }
            const Composed c = composeStory(sp, items, live);
            if (c.built) {
                std::vector<metaped::Worn> differ;
                const bool same = exact.empty() || exactly(sp, exact, whoLabel(), &differ);
                if (sp == game::me()) wearlook::chose(sp);  // the guard never takes these off as a look's
                util::log("wardrobe: %s into %s: %zu off, %zu on in the wardrobe; one build, %.1f s in all", whoName(), what.c_str(), cameOff.size(),
                          wentOn.size(), util::now() - jobStart);
                if (same && c.missing.empty()) util::notify(i18n::tr("%s: %s, exactly as saved").c_str(), whoLabel().c_str(), what.c_str());
                else if (!c.missing.empty() || !differ.empty())
                    util::notify(i18n::tr("%s: %s, except %d piece%s the game wouldn't change (ViceHook.log)").c_str(), whoLabel().c_str(), what.c_str(),
                                 int(std::max(c.missing.size(), differ.size())), i18n::plural(std::max(c.missing.size(), differ.size())));
                else util::notify("%s: %s", whoLabel().c_str(), what.c_str());
                return ui::refresh();
            }
        }
        std::string shownWhy;
        const bool skipBuild = lookIdx < 0 && wentOn.empty() && cameOff.empty() && !g_keep && alive(sp) && lastLook(sp) < 0 &&
                               wardrobeShows(sp, &shownWhy);
        g_dressAt = 0;
        Look look = Look::Live;
        double builtAt = 0;  // when the game was last asked to dress the character (0: it wasn't)
        if (lookIdx >= 0) {
            // #40: an outfit saved in a Character Look: the look is the clothes (the wardrobe flags above are kept for
            // the next wardrobe change), then the live pieces go on over it. Already in it: nothing to put on again.
            // Not in the world: the wardrobe keeps its flags, but a look only exists on a ped, so it can't wait.
            if (!alive(sp)) look = Look::Failed, g_lookWhy = util::fmt(i18n::tr("%s isn't here to put the look on").c_str(), whoLabel().c_str());
            else if (!lookShowing(sp, lookIdx) || !wentOn.empty() || !cameOff.empty()) {
                clearStoryOutfit();
                if (lookOnPed(sp, whoLabel(), lookIdx, true)) builtAt = util::now(), ++n;
                else look = Look::Failed, g_lookWhy = util::fmt(i18n::tr("look %d didn't go on").c_str(), lookIdx);
            }
        } else if (!skipBuild) {
            look = finishLook(false, wentOn, cameOff);
            builtAt = look == Look::Respawned ? util::now() : g_dressAt;
        }
        const Ped spNow = look == Look::Respawned ? persPed() : sp;  // a respawn makes a new ped
        // The live look: Kerosene's pieces the outfit doesn't have off, the outfit's own on, and checked (#75): the
        // build lands asynchronously, so a piece read as "on" before it landed was dropped by it afterwards, and the old
        // count ("0 on the live look") read like success when nothing had been put back.
        LiveResult lr;
        const bool liveStep = (look == Look::Live || look == Look::Respawned) && alive(spNow);
        if (liveStep) {
            lr = dressStoryLive(spNow, live, whoLabel(), builtAt);
            n += lr.put + lr.off;
        }
        std::string missingList;
        for (uint32_t id : lr.missing) missingList += (missingList.empty() ? "" : ", ") + itemName(id);
        if (liveStep)
            util::log("wardrobe: %s into %s: %zu off, %zu on in the wardrobe%s; live look: %zu of %zu on (%d put on, %d taken off, %d round%s)%s%s",
                      whoName(), what.c_str(), cameOff.size(), wentOn.size(), skipBuild ? " (already showing: no build)" : "",
                      live.size() - lr.missing.size(), live.size(), lr.put, lr.off, lr.rounds, lr.rounds == 1 ? "" : "s",
                      lr.missing.empty() ? "" : ", MISSING: ", missingList.c_str());
        else
            util::log("wardrobe: %s into %s: %zu off, %zu on in the wardrobe; live look not checked (%zu piece%s): the character wasn't dressed",
                      whoName(), what.c_str(), cameOff.size(), wentOn.size(), live.size(), live.size() == 1 ? "" : "s");
        // 0.11.0: the look it was saved in (Wear Their Look), then every piece it had, 1:1.
        const Ped tp = persPed();
        if ((wearModel || !exact.empty()) && (look == Look::Live || look == Look::Respawned) && alive(tp)) {
            if (wearModel && !(wearlook::active() && wearlook::model() == wearModel && wearlook::look() == wearIdx)) {
                std::string why;
                if (wearlook::start(wearModel, wearIdx, &why) == 0) util::log("wardrobe: %s's look from the outfit didn't go on: %s", whoName(), why.c_str());
            }
            std::vector<metaped::Worn> differ;
            const bool same = exact.empty() || exactly(persPed(), exact, whoLabel(), &differ);
            if (persPed() == game::me()) wearlook::chose(game::me());  // the guard never takes these off as a look's
            if (same && !n && builtAt <= 0 && !wearModel) util::notify(i18n::tr("%s is already in %s").c_str(), whoLabel().c_str(), what.c_str());
            else if (same && n) util::notify(i18n::tr("%s: %s (%d item%s changed), exactly as saved").c_str(), whoLabel().c_str(), what.c_str(), n, i18n::plural(n));
            else if (same) util::notify(i18n::tr("%s: %s, exactly as saved").c_str(), whoLabel().c_str(), what.c_str());
            else util::notify(i18n::tr("%s: %s, except %d piece%s the game wouldn't change (ViceHook.log)").c_str(), whoLabel().c_str(),
                              what.c_str(), int(differ.size()), i18n::plural(differ.size()));
            ui::refresh();
            return;
        }
        if ((look == Look::Live || look == Look::Respawned) && persPed() == game::me())
            wearlook::chose(game::me());  // the guard never takes these off as a look's
        if (look == Look::NotHere) util::notify(i18n::tr("%s: %s saved in the wardrobe (%d item%s), worn the next time %s appears").c_str(), whoLabel().c_str(), what.c_str(), n,
                                                i18n::plural(n), whoLabel().c_str());
        else if (look == Look::Failed) util::notify(i18n::tr("%s: %s saved in the wardrobe (%d), but it couldn't be shown: %s").c_str(), whoLabel().c_str(), what.c_str(), n, g_lookWhy.c_str());
        else if (!lr.missing.empty())
            util::notify(i18n::tr("%s: %s is on except %s (the game wouldn't keep it on). Select the outfit again to retry").c_str(), whoLabel().c_str(),
                         what.c_str(), missingList.c_str());
        else if (!n && builtAt <= 0) util::notify(i18n::tr("%s is already in %s").c_str(), whoLabel().c_str(), what.c_str());
        else if (!n) util::notify("%s: %s", whoLabel().c_str(), what.c_str());  // dressed again in it (after Take Off Everything, say)
        else util::notify("%s: %s (%d item%s changed)", whoLabel().c_str(), what.c_str(), n, i18n::plural(n));
        ui::refresh();
    });
}
void rememberOriginal() {
    util::Ini ini;
    ini.load(outfitsPath());
    const std::string k = util::fmt("%s_original", whoMale() ? "jason" : "lucia");
    if (ini.get(k).empty() && g_cOk) {
        ini.set(k, wornList());
        saveOutfits(ini);
    }
}

// The equip native only flips the worn flag. A story outfit (prison jumpsuit and the like) keeps the
// old mesh until the character is spawned again, so every change clears that override and rebuilds.
constexpr uint64_t kGetOutfit = 0x8213FCAC2369AA2Bull;
constexpr uint64_t kSetOutfit = 0x12E2F421D207632Dull;
uint32_t charHash() { return whoMale() ? kJason : kLucia; }
uint32_t storyOutfit() { return uint32_t(vh::invoke<int>(kGetOutfit, charHash())); }
std::string storyKey() { return util::fmt("%s_story", whoMale() ? "jason" : "lucia"); }
int g_noRecord = 0;  // taking a look off: what the game holds then is the outfit it made for the look, not a story outfit
void clearStoryOutfit() {
    const uint32_t cur = storyOutfit();
    if (!cur) return;
    util::Ini ini;
    ini.load(outfitsPath());
    // Kept for Restore Story Outfit only when it can be a story outfit: never while a look from Wear Their Look is on or
    // coming off (in game, 2026-12-11: 51181400, the outfit the game made for the look, came back after every build;
    // kept as "the story outfit", Restore Story Outfit would have put the look back on).
    if (ini.get(storyKey()).empty() && !g_noRecord && !wearlook::anyOn()) {
        ini.set(storyKey(), util::fmt("%08X", cur));
        saveOutfits(ini);
    }
    vh::invoke<void>(kSetOutfit, charHash(), 0u);
    util::log("wardrobe: %s's outfit override %08X cleared (Restore Story Outfit puts it back)", whoName(), cur);
}
bool ensureOwned(uint32_t id) {
    if (owned(id)) return true;
    std::string why;
    const bool ok = vspawn::giveItem(storyPed(), id, 1, &why);
    for (int i = 0; i < 20; ++i) {
        WAIT(i ? 50 : 0);
        reload();
        if (owned(id)) return true;
    }
    util::log("wardrobe: give %08X -> %d %s", id, ok ? 1 : 0, why.c_str());
    return false;
}
bool waitWorn(uint32_t id, bool on) {
    for (int i = 0; i < 30; ++i) {
        WAIT(50);
        reload();
        const Owned* n = owned(id);
        if (on ? (n && n->worn) : (!n || !n->worn)) return true;
    }
    const Owned* n = owned(id);
    return on ? (n && n->worn) : (!n || !n->worn);
}
// Where a piece sits on the body. A new piece replaces every worn piece that shares a place with it (a dress the top
// and the pants, a hoodie the T-shirt, pants the shorts or the skirt), not only the one from its own menu category:
// in game a dress went on under the tank top and pants that stayed worn, 2026-12-07. Layers keep their own place
// (a jacket or vest over a top, socks in shoes); a bra or bikini top replaces the top so it shows, a top goes over a
// bra. Hair and body pieces replace their own category.
enum : uint32_t { kTop = 1, kLegs = 2, kOuter = 4, kVest = 8, kBra = 16, kFeet = 32, kSocks = 64, kHead = 128 };
struct Places { uint32_t places, replaces; };  // where it sits; what it takes the place of (a bra top shows: the top goes)
Places placesOf(uint32_t item) {
    const CatItem* c = catalog(item);
    if (!c) return {0, 0};
    static const struct { const char* cat; uint32_t places, replaces; } kPlaces[] = {
        {"T-Shirts & Tops", kTop, kTop}, {"Shirts", kTop, kTop}, {"Sweatshirts", kTop, kTop}, {"Hoodies", kTop, kTop},
        {"Jackets & Coats", kOuter, kOuter}, {"Vests & Gilets", kVest, kVest}, {"Bras & Bikini Tops", kBra, kBra | kTop},
        {"Bodysuits & Swimsuits", kTop | kLegs | kBra, kTop | kLegs | kBra}, {"Dresses & Jumpsuits", kTop | kLegs, kTop | kLegs},
        {"Coveralls & Unitards", kTop | kLegs, kTop | kLegs}, {"Outfits & Uniforms", kTop | kLegs | kOuter | kVest, kTop | kLegs | kOuter | kVest},
        {"Pants", kLegs, kLegs}, {"Shorts", kLegs, kLegs}, {"Skirts", kLegs, kLegs}, {"Bikini Bottoms & Leggings", kLegs, kLegs},
        {"Leggings", kLegs, kLegs}, {"Shoes", kFeet, kFeet}, {"Socks", kSocks, kSocks}, {"Hats & Caps", kHead, kHead},
        {"Helmets", kHead, kHead},
    };
    for (const auto& k : kPlaces)
        if (strcmp(k.cat, kCats[c->parts].name) == 0) return {k.places, k.replaces};
    return {0, 0};
}
// Worker fiber: take off (in the wardrobe) every worn piece the new one replaces. What came off.
std::vector<uint32_t> unequipReplaced(uint32_t item) {
    std::vector<uint32_t> off;
    const CatItem* ci = catalog(item);
    if (!ci) return off;
    const uint32_t replaces = placesOf(item).replaces;
    const std::vector<Owned> before = g_c.items;
    for (const Owned& o : before) {
        if (!o.worn || o.item == item || isBody(o.item)) continue;  // a new "Other" piece never takes the body off
        const CatItem* c = catalog(o.item);
        if (!c || (c->parts != ci->parts && !(replaces & placesOf(o.item).places))) continue;
        const uint64_t g[2] = {o.guid[0], o.guid[1]};
        equip(g_c.inv, g, false);
        off.push_back(o.item);
        WAIT(0);
    }
    return off;
}
// ---- Changing a piece (0.9.2). Every change used to respawn the story character (game::rebuildStoryCharacter): the
// game puts a respawned story character where it keeps them (from chapter 2 on, the safe house), control and the camera
// went there, and the respawned character could come back in a default outfit. Nothing is respawned now:
// - The wardrobe's worn flags change as before (the game dresses the character from them later too).
// - What came off is taken off the live character through the game's MetaPed removal (as Take Off Everything), by the
//   categories its wardrobe category uses (kParts).
// - What went on is put on by the game's own dressing: metaped::dress builds the character's look from its inventory
//   and wardrobe in place, the way the game dresses peds (0x0384FA70), with the game's completion code.
// Tried in game first and dropped (2026-12-07): the script call _0x445E49C55E96BD9E (only fills a look inventory), the
// revive re-dress 0x01CF4740 (only puts headphones back), and the respawn with control after the move (the game kept
// the character in the safe house).
// What each wardrobe category takes off: the game's MetaPed categories (each with its alt / proxy version).
struct CatParts { const char* cat; const char* parts; };
const CatParts kParts[] = {
    {"T-Shirts & Tops", "tshirts tanktops"}, {"Shirts", "shirts"}, {"Sweatshirts", "sweatshirts"}, {"Hoodies", "hoodies sweatshirts"},
    {"Jackets & Coats", "jackets coats"}, {"Vests & Gilets", "vests gilets"}, {"Bras & Bikini Tops", "bras"},
    {"Bodysuits & Swimsuits", "swimsuit lingerie"}, {"Dresses & Jumpsuits", "dress"}, {"Coveralls & Unitards", "costume cycling"},
    {"Pants", "pants"}, {"Shorts", "shorts cycling"}, {"Skirts", "skirts"}, {"Bikini Bottoms & Leggings", "undies"}, {"Leggings", "pants cycling"},
    {"Shoes", "shoes boots"}, {"Socks", "socks"}, {"Hats & Caps", "hats"}, {"Helmets", "helmets"}, {"Masks", "masks bandanas"},
    {"Glasses", "shades goggles"}, {"Headphones & Earbuds", "headphones"}, {"Necklaces & Chains", "necklaces neckwear"},
    {"Watches", "watches"}, {"Bracelets", "bracelets"}, {"Rings", "rings"}, {"Gloves", "gloves"},
    {"Bags", "backpacks handbags dufflebags bagstraps slings"}, {"Body Armor", "armortorso armorarm armorleg"},
    {"Piercings & Earrings", "piercings"},
};
std::vector<uint32_t> partsOf(uint32_t item) {
    std::vector<uint32_t> v;
    const CatItem* ci = catalog(item);
    if (!ci) return v;
    for (const CatParts& c : kParts) {
        if (strcmp(c.cat, kCats[ci->parts].name) != 0) continue;
        for (const std::string& n : util::split(c.parts, ' '))
            for (const char* pre : {"", "alt", "proxy"}) v.push_back(util::joaat((pre + n).c_str()));
    }
    return v;
}
bool isClothing(uint32_t item) {
    const CatItem* c = catalog(item);
    return c && kCats[c->parts].group == 0 && std::string(kCats[c->parts].name) != "Other";
}
// Worker fiber: take these pieces off the live character (their categories that are on it). The categories taken off;
// *missed: a piece none of whose categories was on the character.
std::vector<uint32_t> takeOffLive(const Ped& p, const std::vector<uint32_t>& items, bool* missed) {
    std::vector<uint32_t> on, present;
    std::string why;
    *missed = false;
    if (items.empty()) return present;
    if (!metaped::read(p, &on, &why)) {
        *missed = true;
        return present;
    }
    for (uint32_t it : items) {
        bool found = false;
        for (uint32_t x : partsOf(it)) {
            if (std::find(on.begin(), on.end(), x) == on.end()) continue;
            found = true;
            if (std::find(present.begin(), present.end(), x) == present.end()) present.push_back(x);
        }
        *missed |= !found;
    }
    if (present.empty() || !metaped::remove(p, present, &why)) return {};
    for (int i = 0; i < 6; ++i) {  // gone within a few frames; told again if the game puts it back
        WAIT(i ? 150 : 0);
        if (!metaped::read(p, &on, &why)) break;
        std::vector<uint32_t> back;
        for (uint32_t x : present) if (std::find(on.begin(), on.end(), x) != on.end()) back.push_back(x);
        if (back.empty()) break;
        if (i == 3) metaped::remove(p, back, nullptr);
    }
    util::log("wardrobe: took off in place [%s]", metaped::list(present).c_str());
    return present;
}
// Worker fiber: wait for an asynchronous look change to land, then hold still for 0.4 s. At most ~3 s.
bool settle(const Ped& p, const std::vector<metaped::Component>& from, std::vector<metaped::Component>* now) {
    bool changed = false;
    int still = 0;
    std::vector<metaped::Component> last = from;
    *now = from;
    for (int i = 0; i < 15 && still < 2; ++i) {
        WAIT(200);
        if (!game::exists(p) || !metaped::look(p, now, nullptr)) return changed;
        if (metaped::differs(from, *now)) changed = true;
        still = changed && !metaped::differs(last, *now) ? still + 1 : 0;
        last = *now;
    }
    return changed;
}
// Worker fiber: make the character match the wardrobe. wentOn / cameOff: the pieces whose worn flag just changed
// (both empty: dress from the wardrobe as it is, for Put Clothes Back). keepStory: a mission outfit they have on stays.
Look finishLook(bool keepStory, const std::vector<uint32_t>& wentOn, const std::vector<uint32_t>& cameOff) {
    const uint32_t mission = keepStory ? storyOutfit() : 0;
    if (!mission) clearStoryOutfit();  // a mission outfit would win over the wardrobe the next time the game dresses them
    if (!reload()) return Look::Failed;
    if (g_keep) return Look::Saved;  // Stay Undressed is on: the wardrobe changes, the character stays undressed
    // The story character's own ped: storyPed() falls back to you for reading a wardrobe, but Lucia's clothes must
    // never be put on Jason. Not in the world: the game dresses them from the wardrobe when they next appear.
    const Ped p = PERSCHAR::_GET_PERSCHAR_PED_INDEX(PERSCHAR::VI_GET_PERSISTENT_CHARACTER(charHash()));
    if (!game::exists(p)) return Look::NotHere;
    std::string why;
    if (!metaped::supported(&why)) {
        // Another game build: the old respawn is all there is.
        util::log("wardrobe: no live dressing (%s): respawning", why.c_str());
        const bool built = game::rebuildStoryCharacter(charHash());
        reload();
        return built ? Look::Respawned : Look::Failed;
    }
    bool missed = false;
    takeOffLive(p, cameOff, &missed);
    bool clothesOn = false;
    for (uint32_t it : wentOn) clothesOn |= isClothing(it);
    if (wentOn.empty() && !cameOff.empty() && !missed) return Look::Live;  // taken off in place: done
    // Otherwise the game dresses the character in the wardrobe as it is now. A piece that came off but wasn't found by
    // its wardrobe category (bike shorts can be in another one) is gone from that list, and the clothes come off first
    // so it can't stay, whether the game adds the new look or replaces the old.
    bool stripFirst = false;
    if (missed) {
        for (uint32_t it : cameOff) stripFirst |= isClothing(it);
        util::log("wardrobe: a piece that came off wasn't found on the character by category: dressing from the wardrobe%s",
                  stripFirst ? ", clothes off first" : "");
    }
    // The game is given the pieces to put on, all in one look: everything the wardrobe says is worn (the new piece
    // too, even if its worn flag didn't take), so the result is the wardrobe whether the game adds the look to the
    // character or replaces it. Given no pieces, it dresses the character in its own record of the look, not the
    // wardrobe (in game the old top came straight back, 2026-12-07).
    std::vector<uint32_t> pieces = wentOn;
    for (const Owned& o : g_c.items)
        if (o.worn && !isBody(o.item) && std::find(pieces.begin(), pieces.end(), o.item) == pieces.end() &&
            std::find(cameOff.begin(), cameOff.end(), o.item) == cameOff.end())
            pieces.push_back(o.item);
    std::vector<metaped::Component> before, after;
    g_lookWhy.clear();
    if (!metaped::look(p, &before, &why)) {
        g_lookWhy = why;
        return Look::Failed;
    }
    if (stripFirst) {
        const metaped::StripResult strip = metaped::plan(metaped::cats(before), true);
        if (!strip.requested.empty() && !metaped::remove(p, strip.requested, &why)) {
            g_lookWhy = why;
            return Look::Failed;
        }
        WAIT(0);
    }
    if (pieces.empty()) {  // nothing else is worn: the clothes are off, and that's the wardrobe
        if (stripFirst) return Look::Live;
        g_lookWhy = "nothing is worn in the wardrobe";
        return Look::Failed;
    }
    const std::vector<std::pair<uint32_t, uint32_t>> prevLive = storyLivePieces();
    if (!metaped::dress(p, pieces, &why)) {
        util::log("wardrobe: dress %s: %s", whoName(), why.c_str());
        if (stripFirst) {
            std::vector<metaped::Component> dummy;
            if (metaped::dress(p, {}, nullptr)) settle(p, before, &dummy);
        }
        g_lookWhy = why;
        return Look::Failed;
    }
    g_dressAt = util::now();
    lookReplaced(p);  // a Character Look Kerosene put on is gone under the wardrobe's look (#40: not saved with an outfit)
    const bool changed = settle(p, before, &after);
    // Preserve any live-worn pieces (from storyLiveWear) that weren't replaced by this wardrobe change.
    for (const auto& [lit, lcat] : prevLive) {
        if (std::find(wentOn.begin(), wentOn.end(), lit) != wentOn.end() ||
            std::find(cameOff.begin(), cameOff.end(), lit) != cameOff.end()) continue;
        bool replaced = false;
        const uint32_t lp = placesOf(lit).places;
        for (uint32_t w : wentOn)
            if (lp && (placesOf(w).replaces & lp)) replaced = true;
        if (replaced) continue;
        metaped::PieceKey lk;
        if (metaped::pieceKey(p, lit, &lk, nullptr)) metaped::wearPiece(p, lk);
    }
    bodyshape::invalidate();
    const int clothes = metaped::clothing(metaped::cats(after));
    // New clothing has to show, and a piece that came off has to go; Put Clothes Back has to leave clothing on. A hair
    // or body piece going on can't be checked from the look.
    const bool putBack = wentOn.empty() && cameOff.empty();
    const bool ok = clothesOn || (wentOn.empty() && stripFirst) ? changed : putBack ? (changed || clothes > 0) : true;
    util::log("wardrobe: dress %s in place: %zu piece%s, %zu on, %zu off, clothing %d -> %d, %s, %s", whoName(), pieces.size(),
              pieces.size() == 1 ? "" : "s", wentOn.size(), cameOff.size(), metaped::clothing(metaped::cats(before)), clothes,
              changed ? "changed" : "unchanged", ok ? "ok" : "FAILED");
    if (!ok) {
        g_lookWhy = "the game's dressing changed nothing";
        return Look::Failed;
    }
    return Look::Live;
}
// on: put it on, adding it to the wardrobe first when it isn't owned yet. Worker fiber.
// 0.10.0: a piece the game won't add to Jason's or Lucia's wardrobe (VI_GIVE_ITEM_TO_PED_ASYNC reports done, and the
// piece never arrives: seen in game for most unowned pieces) goes on their live look instead, the way it goes on any
// ped (below). It isn't in the wardrobe, so a wardrobe change, a safe house or a respawn dresses them without it.
void storyLiveOff(uint32_t item, uint32_t cat, std::string name);   // posts a job

void setPiece(uint32_t id, std::string name, bool on) {
    if (isBody(id)) return util::notify(i18n::tr("That's the body: it stays").c_str());
    if (wearingLook()) return;
    if (!on) {
        // Hair, hair colour, makeup, tattoos, nails: the game keeps them on the character (only piercings come off).
        const CatItem* c = catalog(id);
        if (c && kCats[c->cat].group == 1 && partsOf(id).empty())
            return util::notify(i18n::tr("%s stays on: the game keeps %s. Put another one on instead").c_str(), name.c_str(), util::lower(catTitle(c->cat, g_male == 1)).c_str());
    }
    if (on) keepOff("you put something on");
    jobs::post(util::fmt(on ? "Wearing %s" : "Taking off %s", name.c_str()).c_str(), [id, name, on] {
        if (!reload()) return util::notify("Wardrobe unavailable: %s", g_cWhy.c_str());
        std::vector<uint32_t> wentOn, cameOff;
        // #75: the live-look pieces on now. A wardrobe change that builds the look drops them all (the build only knows
        // the wardrobe), so the ones the new piece doesn't take the place of go back on afterwards.
        std::vector<uint32_t> liveKeep;
        const CatItem* nc = on ? catalog(id) : nullptr;
        for (const auto& [it, ct] : storyLivePieces()) {
            const CatItem* lc = catalog(it);
            if (nc && lc && (lc->parts == nc->parts || (placesOf(id).replaces & placesOf(it).places))) continue;  // replaced by the new piece
            liveKeep.push_back(it);
        }
        if (on) {
            // 0.11.0: the piece goes on in one build of the whole look with it (composeStory): what they wear now, less
            // what it takes the place of, plus it. Pants glued onto a body built without any could show the body
            // through them; a build hides the body under the clothes the game's way.
            const Ped sp = persPed();
            // Not over something a build can't make again: a Character Look (a mission or cutscene outfit), or any piece
            // of clothing that isn't in the catalog (it would be lost): there the piece goes on over it, as before.
            bool rebuildable = alive(sp) && metaped::canDress(nullptr) && !g_keep && !lookShowing(sp, lastLook(sp));
            const std::vector<uint32_t> itsParts = partsOf(id);
            if (rebuildable)
                for (const Piece& q : piecesOn(sp))
                    if ((metaped::listable(q.cat) || metaped::hair(q.cat)) && !catalog(q.item) && !metaped::bodyPart(q.cat)) {
                        const bool replaced = std::find(itsParts.begin(), itsParts.end(), q.cat) != itsParts.end();
                        if (!replaced) { rebuildable = false; break; }
                    }
            if (rebuildable) {
                const bool isLive = g_giveRefused.count(id) || !ensureOwned(id);
                if (isLive) {
                    g_giveRefused.insert(id);
                    util::log("wardrobe: the game wouldn't add %08X to %s's wardrobe: it goes on as a live piece", id, whoName());
                }
                const std::vector<uint32_t> off = unequipReplaced(id);  // the wardrobe pieces it replaces, off in the wardrobe too
                reload();
                if (!isLive) {
                    const Owned* o = owned(id);
                    if (o && !o->worn) {
                        const uint64_t g[2] = {o->guid[0], o->guid[1]};
                        equip(g_c.inv, g, true);
                        waitWorn(id, true);
                    }
                }
                // What's on them now, not everything the wardrobe says is worn: undressed (Take Off Everything), one piece
                // put on is that piece, not the whole wardrobe back.
                std::vector<uint32_t> items, live;
                for (const Piece& q : piecesOn(sp)) {
                    const CatItem* lc = catalog(q.item);
                    if (!lc || isBody(q.item) || q.item == id || std::find(off.begin(), off.end(), q.item) != off.end()) continue;
                    if (nc && (lc->parts == nc->parts || (placesOf(id).replaces & placesOf(q.item).places))) continue;  // it takes their place
                    items.push_back(q.item);
                    if (!owned(q.item)) live.push_back(q.item);
                }
                items.push_back(id);
                if (isLive) live.push_back(id);
                const Composed c = composeStory(sp, items, live);
                if (c.built) {
                    bool gone = std::find(c.missing.begin(), c.missing.end(), id) != c.missing.end();
                    if (std::find(c.skipped.begin(), c.skipped.end(), id) != c.skipped.end())  // the piece you picked: by hand
                        gone = !wearOnPed(sp, whoLabel(), id, name, true);
                    if (sp == game::me()) wearlook::chose(sp);
                    if (gone)
                        util::notify(i18n::tr("%s: %s didn't go on. Try again").c_str(), whoLabel().c_str(), name.c_str());
                    else util::notify("%s: %s", whoLabel().c_str(), name.c_str());
                    return ui::refresh();
                }
                if (isLive) return storyLiveWear(id, name);
            } else if (g_giveRefused.count(id) || !ensureOwned(id)) {
                g_giveRefused.insert(id);
                return storyLiveWear(id, name);
            }
            cameOff = unequipReplaced(id);  // the pieces it replaces
            reload();
            const Owned* o = owned(id);
            if (!o) return util::notify("%s: %s left the wardrobe", whoLabel().c_str(), name.c_str());
            if (!o->worn) {
                const uint64_t g[2] = {o->guid[0], o->guid[1]};
                equip(g_c.inv, g, true);
                waitWorn(id, true);
            }
            wentOn.push_back(id);
        } else {
            const Owned* o = owned(id);
            if (!o || !o->worn) return util::notify("%s isn't wearing %s", whoLabel().c_str(), name.c_str());
            const uint64_t g[2] = {o->guid[0], o->guid[1]};
            equip(g_c.inv, g, false);
            waitWorn(id, false);
            cameOff.push_back(id);
        }
        g_dressAt = 0;
        const Look look = finishLook(false, wentOn, cameOff);
        const double builtAt = look == Look::Respawned ? util::now() : g_dressAt;
        LiveResult lr;
        if (builtAt > 0 && (look == Look::Live || look == Look::Respawned) && alive(persPed()) && (!liveKeep.empty() || !storyLivePieces().empty())) {
            lr = dressStoryLive(persPed(), liveKeep, whoLabel(), builtAt);
            if (!liveKeep.empty())
                util::log("wardrobe: %s kept on the live look over the change: %zu of %zu (%d put back)", whoName(), liveKeep.size() - lr.missing.size(),
                          liveKeep.size(), lr.put);
        }
        const Owned* n = owned(id);
        const bool now = n && n->worn;
        if (look == Look::Failed) util::notify(i18n::tr("%s: %s %s the wardrobe, but it couldn't be shown: %s").c_str(), whoLabel().c_str(), name.c_str(), now ? "is on in" : "is off in", g_lookWhy.c_str());
        else if (look == Look::Saved) util::notify(i18n::tr(now ? "%s: %s is on in the wardrobe (Stay Undressed is on)" : "%s: %s is off in the wardrobe (Stay Undressed is on)").c_str(), whoLabel().c_str(), name.c_str());
        else if (look == Look::NotHere) util::notify(i18n::tr(now ? "%s: %s is on in the wardrobe; worn the next time %s appears" : "%s: %s is off in the wardrobe; worn the next time %s appears").c_str(), whoLabel().c_str(), name.c_str(), whoLabel().c_str());
        else if (on) {
            util::notify("%s: %s", whoLabel().c_str(), name.c_str());
            if (!now) util::log("wardrobe: %s shows, but the game didn't mark it worn in the wardrobe", name.c_str());
        } else if (!now) util::notify("%s took off %s", whoLabel().c_str(), name.c_str());
        else util::notify("%s can't go without %s (that slot stays filled)", whoLabel().c_str(), name.c_str());
        ui::refresh();
    });
}
// Take Off Everything (issue #13). The inventory way (clear the worn flags, respawn the character) can't work: the
// respawn dresses the character from its outfit again, and the clothes were back a second later. So the clothes come
// off the live ped through the game's MetaPed code (metaped.cpp), on whoever you control: Jason, Lucia or a model you
// became in Model Changer. The wardrobe isn't touched, so Put Clothes Back (a respawn) or any change of clothes dresses them.
std::string controlledName(const Ped& p) {
    for (uint32_t h : {kJason, kLucia})
        if (PERSCHAR::_GET_PERSCHAR_PED_INDEX(PERSCHAR::VI_GET_PERSISTENT_CHARACTER(h)) == p) return h == kJason ? "Jason" : "Lucia";
    return peds::nameOf(game::modelOf(p));
}
void takeAll() {
    const Ped target = game::me();
    std::string why;
    if (!game::exists(target)) return util::notify(i18n::tr("No character to undress").c_str());
    if (!metaped::supported(&why)) return util::notify(i18n::tr("Take Off Everything: %s").c_str(), why.c_str());
    const uint64_t model = game::modelOf(target);
    const std::string who = controlledName(target);
    jobs::post(i18n::tr("Taking clothes off").c_str(), [target, model, who] {
        if (game::me() != target || game::modelOf(target) != model) return util::notify(i18n::tr("You changed character before the clothes came off").c_str());
        const bool story = who == "Jason" || who == "Lucia";  // their body comes from the wardrobe
        const metaped::StripResult r = metaped::strip(target, story);
        if (r.ok && !r.requested.empty()) lookReplaced(target);  // a Character Look on them is gone with the clothes (#40)
        util::log("wardrobe: take off everything on %s had [%s]", who.c_str(), metaped::list(r.seen).c_str());
        util::log("wardrobe: take off everything on %s: %s; body layers %s%s; asked %zu [%s], off %zu, back %zu [%s], left on %zu [%s]%s%s",
                  who.c_str(), r.ok ? "ran" : "failed", r.base ? "there" : r.bodyAssumed ? "not listed (story character)" : "missing", r.base && !r.baseKept ? " (GONE afterwards)" : "",
                  r.requested.size(), metaped::list(r.requested).c_str(), r.removed.size(), r.returned.size(), metaped::list(r.returned).c_str(),
                  r.leftOn.size(), metaped::list(r.leftOn).c_str(), r.why.empty() ? "" : ": ", r.why.c_str());
        if (!r.ok) return util::notify(i18n::tr("Couldn't take %s's clothes off: %s").c_str(), who.c_str(), r.why.c_str());
        const int off = int(r.removed.size()), back = int(r.returned.size());
        if (r.requested.empty())
            util::notify(i18n::tr(r.leftOn.empty() ? "%s isn't wearing anything that comes off" : "%s has no body under its clothes: only accessories come off, and it wears none").c_str(),
                         who.c_str());
        else if (!back)
            util::notify(i18n::tr("%s: %d piece%s off%s").c_str(), who.c_str(), off, i18n::plural(off), (r.base || r.bodyAssumed ? std::string() : " " + i18n::tr("(accessories only: this model has no body under its clothes)")).c_str());
        else
            util::notify(i18n::tr("%s: %d piece%s off, %d put back by the game (%s)").c_str(), who.c_str(), off, i18n::plural(off), back, metaped::list(r.returned).c_str());
        ui::refresh();
    });
}
// The Stay Undressed toggle: on strips now (the same job as Take Off Everything) and keeps checking from then on.
void keepToggled() {
    std::string why;
    if (g_keep && !metaped::supported(&why)) {
        g_keep = false;
        util::notify(i18n::tr("Stay Undressed: %s").c_str(), why.c_str());
        return;
    }
    if (g_keep) {
        g_keepNext = 0, g_keepWin = 0, g_keepCount = 0, g_keepPed = Ped();
        util::notify(i18n::tr("Stay Undressed on: clothes that come back are taken off again").c_str());
        takeAll();
    } else {
        util::notify(i18n::tr("Stay Undressed off: Put Clothes Back dresses you").c_str());
    }
}
// Put Clothes Back: Jason or Lucia dressed in place in what the wardrobe says they wear (a respawn only when that fails).
// A wardrobe change would be undone by Wear Their Look's watcher (it puts the character's look back): say so instead.
bool wearingLook() {
    if (!wearlook::active()) return false;
    util::notify(i18n::tr("%s is wearing %s's look (Wear Their Look): Revert it first in Model Changer > Wear Their Look, or pick another of their looks there").c_str(),
                 whoLabel().c_str(), models::prettyName(peds::nameOf(wearlook::model())).c_str());
    return true;
}
void putBack() {
    if (wearingLook()) return;
    keepOff("you asked for the clothes back");  // even for a model that can't be dressed from here: the intent is clear
    const Ped target = game::me();
    const std::string who = controlledName(target);
    if (who != "Jason" && who != "Lucia")
        return util::notify(i18n::tr("%s isn't a story character: pick the model again in Model Changer to dress it").c_str(), who.c_str());
    const int forWho = who == "Jason" ? 1 : 2;  // the wardrobe of the character you are, whatever the Character row says
    jobs::post(i18n::tr("Putting clothes back").c_str(), [forWho, who] {
        const int keepWho = g_who;
        g_who = forWho;
        const Look look = finishLook(true, {}, {});
        g_who = keepWho;
        if (look == Look::Failed) util::notify(i18n::tr("%s: couldn't dress the character: %s").c_str(), who.c_str(), g_lookWhy.c_str());
        else util::notify(i18n::tr("%s is dressed again").c_str(), who.c_str());
        ui::refresh();
    });
}
void restoreStoryOutfit() {
    keepOff("you restored the story outfit");
    jobs::post("Restoring the story outfit", [] {
        // 0.11.0: a look from Wear Their Look comes off first, and stays off. Left on, Keep It On put it straight back a
        // second after the story outfit went on (in game, 2026-12-11: three presses, the look back each time).
        util::Ini ini;
        ini.load(outfitsPath());
        const std::string saved = ini.get(storyKey());  // read before the look comes off (nothing it holds is kept as this)
        bool lookOff = false;
        if (wearlook::active()) lookOff = wearlook::takeOff(nullptr, true) == 1;
        if (saved.empty() && lookOff) {
            util::notify(i18n::tr("Wear Their Look is off: %s is back in their own look").c_str(), whoLabel().c_str());
            return ui::refresh();
        }
        if (saved.empty()) {
            // The usual reason someone presses this: they look like another character. That's a worn look or a model,
            // not a story outfit, and Restore Original Character takes either off.
            if (wearlook::anyOn() || game::transformed())
                return util::notify("That's a character's look, not a story outfit: Model Changer > Restore Original Character takes it off");
            return util::notify("No story outfit was replaced yet");
        }
        const uint32_t outfit = uint32_t(strtoul(saved.c_str(), nullptr, 16));
        vh::invoke<void>(kSetOutfit, charHash(), outfit);
        // Dressed in place: the clothes off, then the game dresses the character in the outfit (an item bundle). If that
        // shows nothing, the respawn (the game dresses a respawned story character in its story outfit).
        bool built = false;
        const Ped p = PERSCHAR::_GET_PERSCHAR_PED_INDEX(PERSCHAR::VI_GET_PERSISTENT_CHARACTER(charHash()));
        std::vector<metaped::Component> before, after;
        if (reload() && game::exists(p) && metaped::canDress(nullptr) && metaped::look(p, &before, nullptr)) {
            const metaped::StripResult strip = metaped::plan(metaped::cats(before), true);
            if (strip.requested.empty() || metaped::remove(p, strip.requested, nullptr)) {
                WAIT(100);
                metaped::look(p, &before, nullptr);
                if (metaped::dress(p, {outfit}, nullptr)) built = settle(p, before, &after) && metaped::clothing(metaped::cats(after)) > 0;
                if (!built && metaped::dress(p, {}, nullptr)) settle(p, before, &after);  // never leave them undressed
            }
        }
        if (game::exists(p)) lookReplaced(p);  // the story outfit took the place of a Character Look (#40)
        util::log("wardrobe: story outfit %08X in place: %s", outfit, built ? "ok" : "didn't show, respawning");
        if (!built) built = game::rebuildStoryCharacter(charHash());
        reload();
        util::notify(i18n::tr(built ? "%s is back in the story outfit" : "%s: the story outfit was set, but the character couldn't be dressed").c_str(), whoLabel().c_str());
        ui::refresh();
    });
}

void search(int menuId) {
    ui::textInput("Search (part of a name or colour):", ui::get(menuId).filter, [menuId](const std::string& s) {
        ui::get(menuId).filter = s;
        ui::refresh();
    });
}

void header(ui::Menu& m) {
    if (!g_cOk) {
        m.info("Wardrobe", g_cWhy.empty() ? "Not read yet." : g_cWhy, [] { return std::string("unavailable"); });
    }
}

void addCategories(ui::Menu& m, int group) {
    std::vector<int> count(size_t(kCatCount), 0), have(size_t(kCatCount), 0);  // one pass over the catalog
    std::vector<uint32_t> live;  // on the live look: listed whatever their gender, as the category page lists them
    for (const auto& [item, cat] : storyLivePieces()) live.push_back(item);
    for (int i = 0; i < kItemCount; ++i) {
        const CatItem& it = kItems[i];
        if (it.cat >= kCatCount || kCats[it.cat].group != group || isBody(it.id)) continue;
        if (!fits(it)) {  // the other gender's piece: only when it's on (a dress Jason got from the #76 bug must be findable)
            const Owned* o = owned(it.id);
            if (!(o && o->worn) && std::find(live.begin(), live.end(), it.id) == live.end()) continue;
        }
        ++count[it.cat];
        have[it.cat] += owned(it.id) ? 1 : 0;
    }
    for (int c = 0; c < kCatCount; ++c) {
        if (kCats[c].group != group) continue;
        const int n = count[size_t(c)], own = have[size_t(c)];
        if (!n || (g_ownedOnly && !own)) continue;
        // Merge categories with the same name (two "Other" types).
        bool dup = false;
        for (int d = 0; d < c; ++d) dup |= kCats[d].group == group && std::string(kCats[d].name) == kCats[c].name;
        if (dup) continue;
        const int ci = c;
        std::string worn = wornIn(c);
        m.link(catTitle(c, g_male == 1), g_catMenu,
               util::fmt("%d items, %d in the wardrobe. Wearing: %s", n, own, worn.empty() ? i18n::tr("nothing").c_str() : worn.c_str()),
               [ci] { g_cat = ci; ui::get(g_catMenu).filter.clear(); })
            .val([n, own] { return g_ownedOnly ? util::fmt("%d", own) : util::fmt("%d", n); });
    }
}

// ---- One wardrobe for any ped (0.10.0, GitHub issue #1) -------------------------------------------------------------
// Jason and Lucia dress from their wardrobe (above). Every other ped (an NPC, a ped you spawned, a model you became in
// Peds) has no wardrobe: its look is a list of MetaPed pieces, so this side works on that list directly, through the
// game's own code (metaped.cpp, nvianin's path from issue #1):
//   - Wearing Now reads every piece (item, category, and its key from the game's record of it) and takes one off by
//     its item (RemoveMetaPedItem);
//   - a piece goes on after the game loaded it (key, request, poll), with what it covers taken off first;
//   - before Kerosene's first change to a ped its look is saved (keys), so Put Clothes Back can put it back exactly;
//   - outfits are lists of keys per model name; Dress Like Me copies keys from one ped to another.
// Whose look: the ped you control (Wardrobe, followed through model changes) or the NPC Inspector's ped. Per-ped state
// is keyed by the ped's handle and checked against its model, and dropped when the ped is gone.
enum class Live { Self, Npc, Story };  // Story (#40): Jason's or Lucia's own ped, from their Wardrobe page
Live g_liveMode = Live::Self;
Ped g_npc;                     // the NPC Inspector's ped, for Live::Npc
int g_liveMenu = -1, g_liveWearing = -1, g_liveClothing = -1, g_liveBody = -1, g_liveCat = -1, g_liveOutfits = -1, g_liveLooks = -1;
int g_outfitSave = -1, g_outfitDelete = -1;  // the outfit slots' Save Current As... and Delete pages
// Extra Pieces (0.11.0): the pieces outside the catalog, grouped (a category, -2 story outfit pieces, -3 phone cases,
// -1 the kit pieces the game's tables don't place), for Jason / Lucia (g_extraStory) or the live pages' ped.
int g_extraMenu = -1, g_extraCat = -1, g_extraGroup = -1;
bool g_extraStory = false;
int g_liveCatIdx = 0;
bool g_liveAllGenders = false;
bool g_liveKeep = false;       // the NPC Stay Undressed row (a copy of the ped's state: entries can be dropped)
Ped g_lastMe;                  // the ped you control, last time the menus looked (a model change refreshes them)
constexpr double kLoadWait = 6.0;        // seconds for one piece to load
constexpr double kLoadWaitMany = 10.0;   // for an outfit
constexpr int kOutfitSlots = 15;  // saved outfits of any model (slot.N) and each story character's (jason_N): at first
constexpr int kMoreSlots = 5, kMostSlots = 200;  // Add More Slots adds 5, up to 200 (0.11.0)

struct Saved { uint32_t item = 0, cat = 0; metaped::PieceKey key; bool keyed = false; };
struct PedState {
    Ped ped;
    uint64_t model = 0;
    bool snapped = false;
    std::vector<Saved> original;    // the look before Kerosene's first change
    std::vector<uint32_t> added;    // pieces Kerosene put on (shown as such in Wearing Now)
    bool keep = false;              // Stay Undressed for this NPC (you: g_keep)
    int look = -1;                  // the character look Kerosene last put on it (looks.cpp; -1 none since)
    int originalLook = -1;          // the character look it wore before Kerosene's first change, when known (-1 not known)
    double keepNext = 0, keepWin = 0;
    int keepCount = 0;
};
// By the whole ped handle (std::map: a toggle keeps a pointer to an entry's keep). Not by its first half alone: in this
// build that half is the same for every ped of a session (2026-12-09), so all peds shared one state and each ped
// touched (a Saved NPCs helper too) wiped the last one's: the look Kerosene put on, the clothes to put back.
using PedKey = std::pair<uint64_t, uint64_t>;
inline PedKey pedKey(const Ped& p) { return {p.a, p.b}; }
std::map<PedKey, PedState> g_peds;
double g_pedsClean = 0;

Ped liveTarget() { return g_liveMode == Live::Self ? game::me() : g_liveMode == Live::Story ? persPed() : g_npc; }
bool alive(const Ped& p) { return game::exists(p) && !PED::IS_PED_DEAD_OR_DYING(p, TRUE); }
bool storyPedNow(const Ped& p) {
    const std::string n = controlledName(p);
    return n == "Jason" || n == "Lucia";
}
std::string pedLabel(const Ped& p) {
    if (!game::exists(p)) return i18n::tr("none");
    const std::string n = controlledName(p);
    return n == "Jason" || n == "Lucia" ? i18n::name("category", n.c_str(), n) : models::prettyName(n);
}
PedState& stateOf(const Ped& p) {
    PedState& st = g_peds[pedKey(p)];
    const uint64_t m = game::modelOf(p);
    if (st.model != m || st.ped != p) {  // a new ped in a reused handle, or a model change: start again
        st = PedState{};
        st.ped = p;
        st.model = m;
    }
    return st;
}
std::vector<uint32_t>& addedOn(const Ped& p) { return stateOf(p).added; }
// The character look Kerosene last put on p, -1 none (read without making a state for the ped).
int lastLook(const Ped& p) {
    const auto it = g_peds.find(pedKey(p));
    return it != g_peds.end() && it->second.ped == p && it->second.model == game::modelOf(p) ? it->second.look : -1;
}

// The body of the ped the pages work on, read once per ped (not once per catalog item): its gender as the game's key
// builder takes it (0 / 1; -1 unknown), and IS_PED_MALE for the catalog's gender tags when that's unknown.
Ped g_gPed;
uint64_t g_gModel = 0;
bool g_gMale = true;
int g_gKey = -1;
int g_countsFor = -1;
std::vector<int> g_counts;
struct Body { bool male; int key; };
Body liveBody() {
    const Ped p = liveTarget();
    if (!game::exists(p)) return {true, -1};
    const uint64_t m = game::modelOf(p);
    if (p != g_gPed || m != g_gModel) {
        g_gPed = p;
        g_gModel = m;
        g_gMale = PED::IS_PED_MALE(p) != FALSE;
        g_gKey = metaped::bodyGender(p);
    }
    return {g_gMale, g_gKey};
}
// Which catalog pieces have a version for a body (by key gender): the game's key builder, once per gender per session.
// The catalog's own gender tags miss most cosmetics (hair and brow colours have none), so this is what the lists use.
const std::vector<char>* versions(int key) {
    static std::vector<char> v[2];
    static bool done[2] = {false, false};
    if (key < 0 || key > 1) return nullptr;
    if (!done[key]) {
        if (!metaped::canWear(nullptr)) return nullptr;
        v[key].assign(size_t(kItemCount), 0);
        int n = 0;
        for (int i = 0; i < kItemCount; ++i) n += v[key][size_t(i)] = metaped::itemFits(kItems[i].id, key) == 1;
        done[key] = true;
        util::log("wardrobe: %d of %d catalog pieces have a version for body %d", n, kItemCount, key);
    }
    return &v[key];
}
bool fitsBody(int i, const Body& b) { return g_liveAllGenders || genderFits(kItems[i], b.male, b.key); }  // as fits() (#76)
const std::vector<int>& liveCounts(const Body& b) {
    const int key = (b.male ? 1 : 0) | (g_liveAllGenders ? 2 : 0) | ((b.key + 1) << 2);
    if (key != g_countsFor) {
        g_countsFor = key;
        g_counts.assign(size_t(kCatCount), 0);
        for (int i = 0; i < kItemCount; ++i)
            if (kItems[i].cat < kCatCount && fitsBody(i, b) && !isBody(kItems[i].id)) ++g_counts[kItems[i].cat];
    }
    return g_counts;
}

// A piece's name: the catalog's, else a readable MetaPed category name ("Jacket #5678").
std::string prettyMetaCat(std::string n) {
    for (const char* pre : {"proxy", "alt"})
        if (n.rfind(pre, 0) == 0 && n.size() > strlen(pre)) n = n.substr(strlen(pre));
    static const struct { const char* raw; const char* clean; } kCatNames[] = {
        {"tshirts", "T-Shirt"}, {"tanktops", "Tank Top"}, {"shirts", "Shirt"},
        {"sweatshirts", "Sweatshirt"}, {"hoodies", "Hoodie"}, {"jackets", "Jacket"},
        {"coats", "Coat"}, {"vests", "Vest"}, {"gilets", "Gilet"}, {"bras", "Bra"},
        {"swimsuit", "Swimsuit"}, {"lingerie", "Lingerie"}, {"dress", "Dress"},
        {"costume", "Costume"}, {"cycling", "Activewear"}, {"pants", "Pants"},
        {"shorts", "Shorts"}, {"skirts", "Skirt"}, {"undies", "Underwear"},
        {"shoes", "Shoes"}, {"boots", "Boots"}, {"socks", "Socks"}, {"hats", "Hat"},
        {"helmets", "Helmet"}, {"masks", "Mask"}, {"bandanas", "Bandana"},
        {"shades", "Sunglasses"}, {"goggles", "Goggles"}, {"headphones", "Headphones"},
        {"necklaces", "Necklace"}, {"neckwear", "Neckwear"}, {"watches", "Watch"},
        {"bracelets", "Bracelet"}, {"rings", "Ring"}, {"gloves", "Gloves"},
        {"backpacks", "Backpack"}, {"handbags", "Handbag"}, {"dufflebags", "Duffel Bag"},
        {"bagstraps", "Bag Strap"}, {"slings", "Sling Bag"}, {"armortorso", "Torso Armor"},
        {"armorarm", "Arm Armor"}, {"armorleg", "Leg Armor"}, {"piercings", "Piercing"},
        {"hair", "Hair"}, {"hairstrands", "Hair Strands"}, {"hairaccessor", "Hair Accessory"},
        {"haircap", "Hair Cap"}, {"beard", "Beard"}, {"eyebrows", "Eyebrows"},
        {"holsters", "Holster"}, {"belts", "Belt"},
    };
    for (const auto& k : kCatNames)
        if (n == k.raw) return k.clean;
    if (!n.empty() && n[0] >= 'a' && n[0] <= 'z') n[0] = char(n[0] - 32);
    return n;
}

std::string pieceName(uint32_t item, uint32_t cat) {
    if (const CatItem* c = catalog(item)) return label(*c);
    std::string n = prettyMetaCat(metaped::name(cat));
    return util::fmt(i18n::tr("%s #%04X").c_str(), n.c_str(), item & 0xFFFFu);
}

// What a ped wears, one row per piece (the game's alt / proxy copies of a piece share its item), body and face left out.
// Only clothing, accessories, hair and beards (metaped::listable), catalog pieces, and pieces Kerosene put on: a piece in
// a category Kerosene doesn't know may be part of the body (0.10.0: in game, 2026-12-08, cs_mandy's skin parts were
// listed here, and taking one off left a hole in her), so it's never offered, taken off, saved or copied.
std::vector<Piece> piecesOn(const Ped& p, std::string* why) {
    std::vector<Piece> out;
    std::vector<metaped::Worn> w;
    if (!metaped::worn(p, &w, why)) return out;
    const auto st = g_peds.find(pedKey(p));
    const std::vector<uint32_t>* added = st != g_peds.end() && st->second.ped == p ? &st->second.added : nullptr;
    for (const metaped::Worn& x : w) {
        if (!x.item || metaped::bodyPart(x.cat)) continue;
        if (!metaped::listable(x.cat) && !catalog(x.item) && !(added && std::find(added->begin(), added->end(), x.item) != added->end())) continue;
        bool dup = false;
        for (Piece& q : out)
            if (q.item == x.item) {
                dup = true;
                if (!q.keyed && x.keyAt >= 0) q.key = x.key, q.keyed = true;
            }
        if (!dup) out.push_back({x.item, x.cat, x.key, x.keyAt >= 0});
    }
    return out;
}

// The pieces each character look of a model was seen to put on (items, sorted), learned whenever Kerosene puts a look
// on. A story model's own pieces have no key the game keeps (in game, 2026-12-08: cs_mandy's 34 pieces, none keyed), so
// they can't be put back one by one; Put Clothes Back puts such a ped back into the look it wore instead (0.10.0).
std::map<uint64_t, std::map<int, std::vector<uint32_t>>> g_lookItems;  // model key -> look -> its items
std::vector<uint32_t> itemSet(std::vector<uint32_t> v) {
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end()), v.end());
    return v;
}
int knownLook(uint64_t model, const std::vector<uint32_t>& items) {
    const auto m = g_lookItems.find(model);
    if (m == g_lookItems.end() || items.empty()) return -1;
    const std::vector<uint32_t> want = itemSet(items);
    for (const auto& [look, have] : m->second)
        if (have == want) return look;
    return -1;
}
std::vector<uint32_t> originalItems(const PedState& st) {
    std::vector<uint32_t> v;
    for (const Saved& s : st.original) v.push_back(s.item);
    return v;
}

// Before Kerosene's first change to a ped: remember its look (Put Clothes Back).
void snapshot(const Ped& p) {
    PedState& st = stateOf(p);
    if (st.snapped) return;
    std::string why;
    const std::vector<Piece> on = piecesOn(p, &why);
    if (on.empty() && !why.empty()) return;  // unreadable now: try again at the next change
    st.original.clear();
    int keyed = 0;
    for (const Piece& q : on) {
        st.original.push_back({q.item, q.cat, q.key, q.keyed});
        keyed += q.keyed;
    }
    st.snapped = true;
    st.originalLook = knownLook(st.model, originalItems(st));
    util::log("wardrobe: saved the look of %s: %zu pieces, %d with their own key%s", pedLabel(p).c_str(), on.size(), keyed,
              st.originalLook >= 0 ? util::fmt(", its look %d", st.originalLook).c_str() : "");
}

// Every LOD, as the game's own StreamAndEquipItem asks for it (key byte 10).
metaped::PieceKey allLods(metaped::PieceKey k) {
    k.hi = (k.hi & ~0x00FF0000u) | 0x000F0000u;
    return k;
}
// Worker fiber: ask the game for every key, then wait (polling every 100 ms) until all are loaded or `limit` passes.
std::vector<char> loadAll(const std::vector<metaped::PieceKey>& keys, double limit, const Ped& p, int* asks) {
    std::vector<char> ok(keys.size(), 0), refused(keys.size(), 0);
    const double t0 = util::now();
    double nextAsk = 0;
    for (;;) {
        bool all = true;
        for (size_t i = 0; i < keys.size(); ++i) {
            if (ok[i] || refused[i]) continue;
            if (metaped::pieceLoaded(keys[i]) == 1) ok[i] = 1;
            else all = false;
        }
        if (all || util::now() - t0 >= limit || !game::exists(p)) break;
        if (util::now() >= nextAsk) {
            for (size_t i = 0; i < keys.size(); ++i)
                if (!ok[i] && !refused[i] && !metaped::requestPiece(keys[i], nullptr)) refused[i] = 1;
            if (asks) ++*asks;
            nextAsk = util::now() + 1.0;
        }
        WAIT(100);
    }
    return ok;
}
// Worker fiber: load these keys together and put them on p. Pieces that went on; *missing: the ones that didn't.
int wearKeys(const Ped& p, const std::vector<metaped::PieceKey>& keys, std::vector<uint32_t>* missing) {
    std::vector<metaped::PieceKey> k;
    for (const metaped::PieceKey& x : keys) k.push_back(allLods(x));
    const std::vector<char> ok = loadAll(k, keys.size() > 1 ? kLoadWaitMany : kLoadWait, p, nullptr);
    int on = 0;
    for (size_t i = 0; i < k.size(); ++i) {
        if (!game::exists(p)) break;
        if (ok[i] && metaped::wearPiece(p, k[i])) {
            ++on;
            WAIT(0);
        } else if (missing) {
            missing->push_back(uint32_t(k[i].lo));
        }
    }
    return on;
}
// The categories a new piece takes the place of on this ped: clothing only over a body (or on Jason / Lucia),
// accessories always, and hair or a beard when the piece is one.
std::vector<uint32_t> coveredBy(const Ped& p, uint32_t id, bool story) {
    std::vector<uint32_t> off;
    std::vector<uint32_t> cats;
    if (!metaped::read(p, &cats, nullptr)) return off;
    const std::vector<uint32_t> removable = metaped::plan(cats, story).requested;
    const CatItem* c = catalog(id);
    const std::string catName = c ? kCats[c->parts].name : "";
    const bool hairPiece = catName == "Hairstyles" || catName == "Facial Hair";
    std::vector<uint32_t> parts = partsOf(id);
    if (hairPiece)
        for (const std::string& n : util::split(catName == "Hairstyles" ? "hair hairstrands" : "beard", ' '))
            for (const char* pre : {"", "alt", "proxy"}) parts.push_back(util::joaat((pre + n).c_str()));
    for (uint32_t cat : parts) {
        if (std::find(cats.begin(), cats.end(), cat) == cats.end() || std::find(off.begin(), off.end(), cat) != off.end()) continue;
        if (hairPiece || std::find(removable.begin(), removable.end(), cat) != removable.end()) off.push_back(cat);
    }
    return off;
}

// Worker fiber: one catalog piece onto p. quiet (#75: an outfit puts several on and reports once): no notifications.
// True when the game took the piece (whether or not it shows yet).
// The key of a piece outside the catalog (kExtras): the game's key builder only knows catalog items, so it's made the way
// the builder makes one (metaped.cpp: item, pack, (gender << 4) | 1, 0, every LOD, 0xFF) for p's body.
bool extraKey(const Ped& p, uint32_t id, uint32_t pack, metaped::PieceKey* k) {
    const ExtraItem* x = extra(id, pack);
    if (!x) return false;
    int g = metaped::bodyGender(p);
    if (g < 0) g = x->gender == 1 ? 1 : 0;
    k->lo = uint64_t(x->item) | (uint64_t(x->pack ? x->pack : 0x44E21C90u) << 32);
    k->hi = uint32_t((g << 4) | 1) | (0x0Fu << 16) | (0xFFu << 24);
    k->gender = g;
    return true;
}
bool wearOnPed(const Ped p, const std::string who, const uint32_t id, const std::string name, const bool quiet, const uint32_t pack) {
    // Every way out but success says why (unless quiet) and is false.
    auto say = [quiet](const std::string& text) { if (!quiet) util::notify("%s", text.c_str()); return false; };
    std::string why;
    if (!alive(p)) return say(util::fmt(i18n::tr("%s is gone").c_str(), who.c_str()));
    metaped::PieceKey k;
    if (pack ? !extraKey(p, id, pack, &k) : !metaped::pieceKey(p, id, &k, &why) && !(catalog(id) == nullptr && extraKey(p, id, 0, &k))) {
        util::log("wardrobe: %s on %s: no key: %s", name.c_str(), who.c_str(), why.c_str());
        return say(util::fmt(i18n::tr("%s: %s can't go on: %s").c_str(), who.c_str(), name.c_str(), why.c_str()));
    }
    snapshot(p);
    const double t0 = util::now();
    int asks = 0;
    const metaped::PieceKey key = allLods(k);
    const bool loaded = loadAll({key}, kLoadWait, p, &asks)[0] != 0;
    const double loadTime = util::now() - t0;
    if (!game::exists(p)) return say(util::fmt(i18n::tr("%s is gone").c_str(), who.c_str()));
    if (!loaded) {
        util::log("wardrobe: %s on %s: not loaded after %.1f s (%d requests)", name.c_str(), who.c_str(), loadTime, asks);
        return say(util::fmt(i18n::tr("%s: %s didn't load. Try again").c_str(), who.c_str(), name.c_str()));
    }
    const std::vector<uint32_t> off = coveredBy(p, id, storyPedNow(p));
    // Remember what's in `off` so if wearPiece fails we can restore it instead of leaving the ped half-undressed.
    std::vector<metaped::PieceKey> offKeys;
    if (!off.empty()) {
        std::vector<metaped::Worn> curWorn;
        if (metaped::worn(p, &curWorn, nullptr)) {
            for (const metaped::Worn& cw : curWorn) {
                if (cw.keyAt >= 0 && std::find(off.begin(), off.end(), cw.cat) != off.end())
                    offKeys.push_back(cw.key);
            }
        }
    }
    std::vector<metaped::Component> before;
    if (!off.empty() && metaped::remove(p, off, &why))
        for (int i = 0; i < 3; ++i) WAIT(0);
    metaped::look(p, &before, nullptr);
    if (!metaped::wearPiece(p, key)) {
        for (const metaped::PieceKey& okKey : offKeys) metaped::wearPiece(p, allLods(okKey));
        util::log("wardrobe: %s on %s: the game refused it (key %016llX %08X, gender %d)", name.c_str(), who.c_str(),
                  (unsigned long long)key.lo, key.hi, key.gender);
        return say(util::fmt(i18n::tr("%s: the game wouldn't put %s on (the ped may be too far away to change)").c_str(), who.c_str(), name.c_str()));
    }
    std::vector<metaped::Component> after;
    bool shows = settle(p, before, &after);
    // What it replaces, now that it's on: the other pieces in the categories it went into (a new hair colour replaces
    // the old one, a hat the hat, a bag the bag). The game adds a piece next to what's there; without this, colours and
    // accessories piled up and the first one kept showing. Clothing that covers the body only comes off a ped with a
    // body under it.
    std::vector<uint32_t> into, replaced;
    std::vector<metaped::Worn> w;
    if (metaped::worn(p, &w, nullptr)) {
        std::vector<uint32_t> cats;
        for (const metaped::Worn& x : w) {
            cats.push_back(x.cat);
            if (x.item == id && std::find(into.begin(), into.end(), x.cat) == into.end()) into.push_back(x.cat);
        }
        const bool body = storyPedNow(p) || metaped::hasBody(cats);
        for (const metaped::Worn& x : w) {
            if (!x.item || x.item == id || metaped::bodyPart(x.cat) || std::find(into.begin(), into.end(), x.cat) == into.end()) continue;
            if (metaped::covers(x.cat) && !body) continue;
            if (std::find(replaced.begin(), replaced.end(), x.item) == replaced.end()) replaced.push_back(x.item);
        }
        for (uint32_t it : replaced) metaped::removeItem(p, it, nullptr);
        if (!replaced.empty()) {
            std::vector<metaped::Component> mid = after;
            shows = settle(p, mid, &after) || shows;
            std::vector<uint32_t>& mine0 = addedOn(p);
            for (uint32_t it : replaced) mine0.erase(std::remove(mine0.begin(), mine0.end(), it), mine0.end());
        }
    }
    std::vector<uint32_t>& mine = addedOn(p);
    if (std::find(mine.begin(), mine.end(), id) == mine.end()) mine.push_back(id);
    std::string intoList, replacedList;
    for (uint32_t c : into) intoList += (intoList.empty() ? "" : " ") + metaped::name(c);
    for (uint32_t it : replaced) replacedList += util::fmt("%s%08X", replacedList.empty() ? "" : " ", it);
    util::log("wardrobe: %s on %s: key %016llX %08X gender %d, loaded in %.2f s (%d requests), took off [%s], went into [%s], replaced [%s], look %zu -> %zu components, %s",
              name.c_str(), who.c_str(), (unsigned long long)key.lo, key.hi, key.gender, loadTime, asks, metaped::list(off).c_str(), intoList.c_str(),
              replacedList.c_str(), before.size(), after.size(), shows ? "changed" : "UNCHANGED");
    // A hair or brow colour colours the catalog's hairstyles; most peds' own hair isn't one of them.
    const CatItem* ci = catalog(id);
    const std::string catName = ci ? kCats[ci->parts].name : "";
    bool ownHair = false;
    if (catName == "Hair Color" || catName == "Facial Hair & Brow Color")
        for (const metaped::Worn& x : w) {
            const std::string n = metaped::name(x.cat);
            if (x.item && (n.find("hair") != std::string::npos || n.find("beard") != std::string::npos) && n.find("hairaccessor") == std::string::npos &&
                n.find("haircap") == std::string::npos && !catalog(x.item))
                ownHair = true;
        }
    if (quiet) return true;
    if (ownHair)
        util::notify(i18n::tr("%s: %s is on, but colours only show on the catalog's hairstyles. Put one on from Hair & Body > Hairstyles first").c_str(),
                     who.c_str(), name.c_str());
    else if (shows) util::notify("%s: %s", who.c_str(), name.c_str());
    else util::notify(i18n::tr("%s: %s was put on, but nothing changed on screen (it may not fit this body)").c_str(), who.c_str(), name.c_str());
    bodyshape::invalidate();
    ui::refresh();
    return true;
}

// Worker fiber: one piece off p, by its item; if the game kept it, by its category when nothing else is in it.
// quiet: no notifications (an outfit change reports once). True when it came off.
bool takeOffPed(const Ped p, const std::string who, const uint32_t item, const uint32_t cat, const std::string name, const bool quiet) {
    auto say = [quiet](const std::string& text) { if (!quiet) util::notify("%s", text.c_str()); return false; };
    if (!alive(p)) return say(util::fmt(i18n::tr("%s is gone").c_str(), who.c_str()));
    snapshot(p);
    std::string why;
    std::vector<metaped::Component> before, after;
    metaped::look(p, &before, nullptr);
    if (!metaped::removeItem(p, item, &why)) return say(util::fmt(i18n::tr("%s: couldn't take %s off: %s").c_str(), who.c_str(), name.c_str(), why.c_str()));
    bool gone = settle(p, before, &after);
    const char* how = "by its item";
    if (!gone && cat) {
        int others = 0;  // other pieces in that category stay: only a category holding this piece alone comes off whole
        std::vector<metaped::Worn> w;
        metaped::worn(p, &w, nullptr);
        for (const metaped::Worn& x : w) others += x.cat == cat && x.item != item;
        if (!others && metaped::remove(p, {cat}, nullptr)) {
            gone = settle(p, before, &after);
            how = "by its category";
        }
    }
    std::vector<uint32_t>& mine = addedOn(p);
    mine.erase(std::remove(mine.begin(), mine.end(), item), mine.end());
    util::log("wardrobe: took %s (%08X) off %s %s: look %zu -> %zu components, %s", name.c_str(), item, who.c_str(), how, before.size(), after.size(),
              gone ? "changed" : "unchanged");
    if (quiet) return gone;
    if (gone) util::notify(i18n::tr("%s took off %s").c_str(), who.c_str(), name.c_str());
    else util::notify(i18n::tr("%s: the game keeps %s on").c_str(), who.c_str(), name.c_str());
    ui::refresh();
    return gone;
}

// Worker fiber: Take Off Everything on any ped (the body rule of metaped::strip).
void stripPed(const Ped p, const std::string who) {
    if (!alive(p)) return util::notify(i18n::tr("%s is gone").c_str(), who.c_str());
    snapshot(p);
    const metaped::StripResult r = metaped::strip(p, storyPedNow(p));
    util::log("wardrobe: take off everything on %s: %s; body layers %s; asked %zu [%s], off %zu, back %zu, left on %zu [%s]", who.c_str(),
              r.ok ? "ran" : "failed", r.base ? "there" : r.bodyAssumed ? "assumed" : "missing", r.requested.size(),
              metaped::list(r.requested).c_str(), r.removed.size(), r.returned.size(), r.leftOn.size(), metaped::list(r.leftOn).c_str());
    if (!r.ok) return util::notify(i18n::tr("Couldn't take %s's clothes off: %s").c_str(), who.c_str(), r.why.c_str());
    addedOn(p).clear();
    stateOf(p).look = -1;
    const int off = int(r.removed.size());
    if (r.requested.empty())
        util::notify(i18n::tr(r.leftOn.empty() ? "%s isn't wearing anything that comes off" : "%s has no body under its clothes: only accessories come off, and it wears none").c_str(), who.c_str());
    else
        util::notify(i18n::tr("%s: %d piece%s off%s").c_str(), who.c_str(), off, i18n::plural(off), (r.base || r.bodyAssumed ? std::string() : " " + i18n::tr("(accessories only: this model has no body under its clothes)")).c_str());
    ui::refresh();
}

// Worker fiber: Put Clothes Back on any ped: what wasn't there before comes off, what was there and is gone goes on again.
void restorePed(const Ped p, const std::string who) {
    if (!alive(p)) return util::notify(i18n::tr("%s is gone").c_str(), who.c_str());
    PedState& st = stateOf(p);
    if (!st.snapped) return util::notify(i18n::tr("%s is in its own clothes: Kerosene hasn't changed them").c_str(), who.c_str());
    const std::vector<Saved> original = st.original;
    const uint64_t model = st.model;
    int originalLook = st.originalLook >= 0 ? st.originalLook : knownLook(model, originalItems(st));
    std::vector<metaped::Component> before, after;
    metaped::look(p, &before, nullptr);
    // What has to go back on, and whether it can: a piece needs its key (from the game's record, or the catalog's).
    std::vector<uint32_t> onNow;
    for (const Piece& q : piecesOn(p)) onNow.push_back(q.item);
    std::vector<metaped::PieceKey> keys;
    int noKey = 0;
    for (const Saved& s : original) {
        if (std::find(onNow.begin(), onNow.end(), s.item) != onNow.end()) continue;
        metaped::PieceKey k = s.key;
        if (!s.keyed && !metaped::pieceKey(p, s.item, &k, nullptr)) { ++noKey; continue; }
        keys.push_back(k);
    }
    // Pieces without a key on a model with character looks (a story model's own clothes): back into its own look whole.
    // Nothing is taken off first, so a look that can't be found leaves the ped dressed.
    if (noKey && looks::count(p) > 0) {
        if (originalLook < 0) {
            util::log("wardrobe: put clothes back on %s: %d of its own pieces have no key and its look isn't known", who.c_str(), noKey);
            return util::notify(i18n::tr("%s's own clothes can't be put back piece by piece: put on the look it wore in Character Looks").c_str(), who.c_str());
        }
        std::string why;
        const looks::Result r = looks::wear(p, originalLook, &why);
        if (r != looks::Result::Done) {
            util::log("wardrobe: put clothes back on %s: its look %d: %s (%s)", who.c_str(), originalLook, looks::text(r), why.c_str());
            if (!game::exists(p)) return util::notify(i18n::tr("%s is gone").c_str(), who.c_str());
            return util::notify(i18n::tr("%s: look %d didn't go on: %s").c_str(), who.c_str(), originalLook, i18n::tr(why).c_str());
        }
        settle(p, before, &after);
        if (!game::exists(p)) return util::notify(i18n::tr("%s is gone").c_str(), who.c_str());
        PedState& back = stateOf(p);  // looked up again: the wait can drop a gone ped's state
        back.added.clear();
        back.look = originalLook;
        util::log("wardrobe: put clothes back on %s: its own look %d; look %zu -> %zu", who.c_str(), originalLook, before.size(), after.size());
        util::notify(i18n::tr("%s is back in its own clothes (look %d)").c_str(), who.c_str(), originalLook);
        return ui::refresh();
    }
    int off = 0;
    for (const Piece& q : piecesOn(p)) {
        bool was = false;
        for (const Saved& s : original) was |= s.item == q.item;
        if (!was && metaped::removeItem(p, q.item, nullptr)) ++off;
    }
    if (off) WAIT(200);
    std::vector<uint32_t> missing;
    const int on = keys.empty() ? 0 : wearKeys(p, keys, &missing);
    settle(p, before, &after);
    if (!game::exists(p)) return util::notify(i18n::tr("%s is gone").c_str(), who.c_str());
    PedState& back = stateOf(p);
    back.added.clear();
    back.look = -1;
    util::log("wardrobe: put clothes back on %s: %d off, %d of %zu back on, %zu didn't load, %d without a key; look %zu -> %zu", who.c_str(), off, on,
              keys.size(), missing.size(), noKey, before.size(), after.size());
    if (missing.empty() && !noKey) util::notify(i18n::tr("%s is back in its own clothes").c_str(), who.c_str());
    else util::notify(i18n::tr("%s is back in its own clothes, except %d piece%s the game wouldn't load").c_str(), who.c_str(),
                      int(missing.size()) + noKey, i18n::plural(int(missing.size()) + noKey));
    ui::refresh();
}

void learnLook(const Ped& p, int index);
// ---- Outfits for any ped: Kerosene\outfits.ini, "slot.N = <model name>|<outfit>" (0.10.0) -----------------------------
// Ten slots for any model, shown on every Outfits page (the Wardrobe as a model, NPC Inspector > Clothing, Spawner >
// Clothing) and on Jason's and Lucia's: wearing one of another model makes the ped that model first (you become it; an
// NPC is swapped for one of that model where it stands), then dresses it, so a slot is a whole character.
// An outfit is what the ped wears, saved so it comes back exactly (1:1):
//   look:N        the character look it starts from (looks.cpp), when the ped's own pieces have no key: a story model's
//                 clothes (cs_mandy's: none of 34 keyed) can only come back as its look
//   LO:HI         every other piece by its 12-byte key (LO:0 for a catalog piece the record held no key for: its key is
//                 built for the body when it goes on)
//   -ITEM         a piece of that look that wasn't worn (taken off after the look goes on)
//   ?ITEM         a piece that can't be saved (no key, not in the catalog): kept if the ped still wears it, so loading
//                 never takes off what couldn't have been put back
// Wearing one is a difference, not a strip and a redress: pieces not in the outfit come off, the ones it has and the ped
// lacks go on, the rest stays.
// The model is its own name (cs_mandy), not the name the menu shows. Before this an outfit was filed per model under the
// shown name in lower case ("model.cs mandy_1"), which has a space, and saveOutfits drops keys with a space, so no
// outfit of a ped in the lists was ever kept; outfits filed per model without a space (model.<name>_N) are moved into
// free slots the first time an Outfits page opens.
struct Outfit {
    int look = -1;
    std::vector<metaped::PieceKey> keys;
    std::vector<uint32_t> minus, kept;
    // 0.11.0: every piece the ped wore when it was saved (=item:category[:key lo:key hi:gender]), body, hair, makeup and
    // tattoos included: what the outfit is put back to, 1:1, after the look and keys above (exactly()). Only in saved
    // outfits (a slot, a saved NPC), always worn by a ped of the model it was saved on.
    std::vector<metaped::Worn> exact;
    bool empty() const { return look < 0 && keys.empty() && exact.empty(); }
    int pieces() const { return exact.empty() ? int(keys.size()) + (look >= 0 ? 1 : 0) : int(exact.size()); }
};
// The 1:1 list's tokens (also in a story character's outfit, jason_N, after its wardrobe items).
std::string exactTokens(const std::vector<metaped::Worn>& v) {
    std::string out;
    for (const metaped::Worn& x : v)
        out += util::fmt(",=%08X:%08X", x.item, x.cat) +
               (x.keyAt >= 0 ? util::fmt(":%016llX:%08X:%d", (unsigned long long)x.key.lo, x.key.hi, x.key.gender) : std::string());
    return out;
}
// One "=item:category[:key]" token into *out (false: not one).
bool exactToken(const std::string& e, std::vector<metaped::Worn>* out) {
    if (e.empty() || e[0] != '=') return false;
    const std::vector<std::string> f = util::split(e.substr(1), ':');
    if (f.size() < 2) return true;
    metaped::Worn w;
    w.item = uint32_t(strtoul(f[0].c_str(), nullptr, 16));
    w.cat = uint32_t(strtoul(f[1].c_str(), nullptr, 16));
    if (f.size() >= 5) {
        w.key.lo = strtoull(f[2].c_str(), nullptr, 16);
        w.key.hi = uint32_t(strtoul(f[3].c_str(), nullptr, 16));
        w.key.gender = atoi(f[4].c_str());
        w.keyAt = w.key.lo ? 0 : -1;
    }
    if (w.item) out->push_back(w);
    return true;
}
// Every piece on p now (with its key where the game's record holds one): what a saved outfit puts back 1:1.
std::vector<metaped::Worn> everyPiece(const Ped& p) {
    std::vector<metaped::Worn> w, out;
    if (!metaped::worn(p, &w, nullptr)) return out;
    for (const metaped::Worn& x : w)
        if (x.item && std::none_of(out.begin(), out.end(), [&x](const metaped::Worn& y) { return y.item == x.item; })) out.push_back(x);
    return out;
}
std::string pieceList(const std::vector<metaped::Worn>& v) {
    std::string out;
    for (const metaped::Worn& x : v) out += (out.empty() ? "" : " ") + metaped::name(x.cat) + util::fmt(":%08X", x.item);
    return out.empty() ? "none" : out;
}
int wearKeys(const Ped& p, const std::vector<metaped::PieceKey>& keys, std::vector<uint32_t>* missing);
// Worker fiber: p made to wear exactly `want` (a saved outfit's 1:1 list), piece by piece. Pieces it doesn't have come
// off by item (only clothing, accessories, hair and catalog pieces: a piece of an unknown category can be part of the
// body); pieces it has that p lacks go on by their own key. Hair only comes off once the saved hair is on in its place (a
// ped's own hair may have no key). Three passes; *left gets what still differs. True when p wears exactly that.
bool exactly(const Ped& p, const std::vector<metaped::Worn>& want, const std::string& who, std::vector<metaped::Worn>* left = nullptr) {
    auto in = [](const std::vector<metaped::Worn>& v, uint32_t item) { return std::any_of(v.begin(), v.end(), [item](const metaped::Worn& x) { return x.item == item; }); };
    std::vector<metaped::Worn> extra, missing, fixedNot;
    std::vector<uint32_t> tried;  // a piece that didn't go on isn't tried again (each try waits for its files)
    for (int pass = 1; pass <= 3; ++pass) {
        std::vector<metaped::Worn> on = everyPiece(p);
        if (on.empty()) break;
        extra.clear();
        missing.clear();
        fixedNot.clear();
        for (const metaped::Worn& x : want)
            if (!in(on, x.item)) (x.keyAt >= 0 && std::find(tried.begin(), tried.end(), x.item) == tried.end() ? missing : fixedNot).push_back(x);
        for (const metaped::Worn& x : on) {
            if (in(want, x.item)) continue;
            if (metaped::bodyPart(x.cat) || !(metaped::listable(x.cat) || catalog(x.item))) { fixedNot.push_back(x); continue; }
            // hair: only when no saved hair of the same kind is still missing (it would leave them bald)
            if (metaped::hair(x.cat) && std::any_of(fixedNot.begin(), fixedNot.end(), [&x](const metaped::Worn& y) { return y.cat == x.cat; })) {
                fixedNot.push_back(x);
                continue;
            }
            extra.push_back(x);
        }
        if (extra.empty() && missing.empty()) break;
        util::log("wardrobe: %s, 1:1 (pass %d): off %s; on %s", who.c_str(), pass, pieceList(extra).c_str(), pieceList(missing).c_str());
        // the missing first, so hair is never left off
        std::vector<metaped::PieceKey> keys;
        for (const metaped::Worn& x : missing) keys.push_back(x.key), tried.push_back(x.item);
        std::vector<uint32_t> didnt;
        if (!keys.empty()) wearKeys(p, keys, &didnt);
        for (const metaped::Worn& x : extra) metaped::removeItem(p, x.item, nullptr);
        WAIT(250);
    }
    // What still differs, read once more.
    std::vector<metaped::Worn> on = everyPiece(p), diff;
    for (const metaped::Worn& x : want)
        if (!in(on, x.item)) diff.push_back(x);
    for (const metaped::Worn& x : on)
        if (!in(want, x.item)) diff.push_back(x);
    if (left) *left = diff;
    if (diff.empty()) util::log("wardrobe: %s wears exactly the saved %zu pieces", who.c_str(), want.size());
    else util::log("wardrobe: %s differs from the saved outfit in %zu piece%s: %s", who.c_str(), diff.size(), diff.size() == 1 ? "" : "s",
                   pieceList(diff).c_str());
    return diff.empty();
}
std::string modelId(const Ped& p) {
    const uint64_t key = game::modelOf(p);
    const models::Model* m = models::find(models::PEDS, key);
    return m ? util::lower(m->name) : util::fmt("0x%016llX", (unsigned long long)key);
}
std::string slotKey(int slot) { return util::fmt("slot.%d", slot); }
uint64_t modelOfId(const std::string& id) {
    const bool hex = id.size() > 2 && id[0] == '0' && (id[1] == 'x' || id[1] == 'X');
    return hex ? strtoull(id.c_str() + 2, nullptr, 16) : util::modelKey(id);
}
std::string encode(const Outfit& o) {
    std::string out;
    auto add = [&](const std::string& t) { out += (out.empty() ? "" : ",") + t; };
    if (o.look >= 0) add(util::fmt("look:%d", o.look));
    for (const metaped::PieceKey& k : o.keys) add(util::fmt("%016llX:%08X", (unsigned long long)k.lo, k.hi));
    for (uint32_t it : o.minus) add(util::fmt("-%08X", it));
    for (uint32_t it : o.kept) add(util::fmt("?%08X", it));
    const std::string ex = exactTokens(o.exact);
    if (!ex.empty()) out += out.empty() ? ex.substr(1) : ex;
    return out;
}
Outfit decode(const std::string& s) {
    Outfit o;
    for (std::string e : util::split(s, ',')) {
        e = util::trim(e);
        if (e.empty()) continue;
        if (exactToken(e, &o.exact)) continue;
        if (e.rfind("look:", 0) == 0) { o.look = atoi(e.c_str() + 5); continue; }
        if (e[0] == '-' || e[0] == '?') {
            if (const uint32_t it = uint32_t(strtoul(e.c_str() + 1, nullptr, 16))) (e[0] == '-' ? o.minus : o.kept).push_back(it);
            continue;
        }
        const size_t c = e.find(':');
        if (c == std::string::npos) continue;
        metaped::PieceKey k;
        k.lo = strtoull(e.substr(0, c).c_str(), nullptr, 16);
        k.hi = uint32_t(strtoul(e.substr(c + 1).c_str(), nullptr, 16));
        if (uint32_t(k.lo)) o.keys.push_back(k);
    }
    return o;
}
struct Slot {
    uint64_t model = 0;
    std::string id;  // the model's own name, or 0x key
    Outfit o;
    bool empty() const { return !model || o.empty(); }
};
Slot readSlot(const util::Ini& ini, int slot) {
    Slot s;
    const std::string v = ini.get(slotKey(slot));
    const size_t bar = v.find('|');
    if (bar == std::string::npos) return s;
    s.id = util::trim(v.substr(0, bar));
    s.model = s.id.empty() ? 0 : modelOfId(s.id);
    s.o = decode(v.substr(bar + 1));
    return s;
}
std::string slotWho(const Slot& s) { return peds::nameOf(s.model); }
std::string slotSummary(const Slot& s) {
    if (s.empty()) return i18n::tr("Empty: save one first.");
    if (!s.o.exact.empty()) return util::fmt(i18n::tr("%s: %d pieces, saved 1:1").c_str(), slotWho(s).c_str(), int(s.o.exact.size()));
    return s.o.look >= 0 ? util::fmt(i18n::tr("%s: look %d and %d more").c_str(), slotWho(s).c_str(), s.o.look, int(s.o.keys.size()))
                         : util::fmt(i18n::tr("%s: %d pieces").c_str(), slotWho(s).c_str(), int(s.o.keys.size()));
}
// How many outfit slots a list has (count.slots: any model's; count.jason / count.lucia: a story character's): 15 at
// first, 5 more each time Add More Slots is pressed.
int slotCount(const util::Ini& ini, const std::string& which) {
    return std::max(kOutfitSlots, std::min(kMostSlots, ini.geti("count." + which, kOutfitSlots)));
}
int slotCount(const std::string& which) {
    util::Ini ini;
    ini.load(outfitsPath());
    return slotCount(ini, which);
}
// 5 more slots in a list (count.<which> in outfits.ini).
void addSlots(const std::string& which) {
    util::Ini ini;
    ini.load(outfitsPath());
    const int n = std::min(kMostSlots, slotCount(ini, which) + kMoreSlots);
    ini.seti("count." + which, n);
    saveOutfits(ini);
    util::notify(i18n::tr("%d outfit slots").c_str(), n);
}
// The Add More Slots row at the bottom of a list of outfit slots.
void addSlotsRow(ui::Menu& m, const std::string& which) {
    const int now = slotCount(which);
    if (now >= kMostSlots) return;
    m.action(i18n::tr("Add More Slots"), util::fmt(i18n::tr("%d more outfit slots here (%d now, up to %d).").c_str(), kMoreSlots, now, kMostSlots),
             [which] { addSlots(which); ui::refresh(); })
        .val([now] { return util::fmt("%d", now); });
}
// Outfits filed per model by earlier 0.10.0 builds (model.<model>_N): into free slots, once. True when any moved.
bool migrateOutfits(util::Ini& ini) {
    std::vector<std::pair<std::string, std::string>> old;
    for (const auto& kv : ini.kv)
        if (kv.first.rfind("model.", 0) == 0 && !kv.second.empty() && kv.first.find(' ') == std::string::npos) old.push_back(kv);
    bool moved = false;
    for (const auto& [k, v] : old) {
        const size_t us = k.rfind('_');
        if (us == std::string::npos || us <= 6) continue;
        int free = 0;
        for (int i = 1; i <= slotCount(ini, "slots") && !free; ++i)
            if (ini.get(slotKey(i)).empty()) free = i;
        if (!free) { util::log("wardrobe: no free outfit slot for %s (kept as it is)", k.c_str()); break; }
        ini.set(slotKey(free), k.substr(6, us - 6) + "|" + v);
        ini.set(k, "");
        util::log("wardrobe: outfit %s moved to slot %d", k.c_str(), free);
        moved = true;
    }
    return moved;
}

// What p wears now, as an outfit. sameModelLook: the look may be used (false when it's going on a ped of another model).
Outfit capture(const Ped& p, bool sameModelLook = true) {
    Outfit o;
    const std::vector<Piece> on = piecesOn(p);
    std::vector<uint32_t> items, loose;  // loose: no key and not in the catalog
    for (const Piece& q : on) {
        items.push_back(q.item);
        if (!q.keyed && !catalog(q.item)) loose.push_back(q.item);
    }
    const uint64_t model = game::modelOf(p);
    const auto sigs = g_lookItems.find(model);
    const std::vector<uint32_t>* sig = nullptr;
    if (sameModelLook && !loose.empty() && sigs != g_lookItems.end()) {
        // the look it wears: the one Kerosene put on last, else the one holding all its keyless pieces (most in common)
        const int last = lastLook(p);
        const auto it = sigs->second.find(last);
        if (it != sigs->second.end()) o.look = last, sig = &it->second;
        size_t best = 0;
        for (const auto& [look, have] : sigs->second) {
            if (sig) break;
            const bool holds = std::all_of(loose.begin(), loose.end(), [&](uint32_t x) { return std::binary_search(have.begin(), have.end(), x); });
            size_t common = 0;
            for (uint32_t x : items) common += std::binary_search(have.begin(), have.end(), x) ? 1 : 0;
            if (holds && common > best) best = common, o.look = look;
        }
        if (!sig && o.look >= 0) sig = &sigs->second.at(o.look);
    }
    for (const Piece& q : on) {
        if (sig && std::binary_search(sig->begin(), sig->end(), q.item)) continue;  // comes with the look
        if (q.keyed) o.keys.push_back(q.key);
        else if (catalog(q.item)) o.keys.push_back(metaped::PieceKey{q.item, 0, -1});
        else o.kept.push_back(q.item);
    }
    if (sig)
        for (uint32_t x : *sig)
            if (std::find(items.begin(), items.end(), x) == items.end()) o.minus.push_back(x);
    return o;
}
// The key of `k`'s piece for p's body: the same key when it was made for the same body, else built again for p (the
// same item and pack). False: the piece has no version for that body.
bool keyFor(const Ped& p, const metaped::PieceKey& k, metaped::PieceKey* out) {
    if (k.hi && int((k.hi & 0xFF) >> 4) == metaped::bodyGender(p)) { *out = k; return true; }  // key byte 8: gender << 4 | 1
    if (k.hi && metaped::pieceKey(p, uint32_t(k.lo), out, nullptr, uint32_t(k.lo >> 32))) return true;  // its pack, this body
    return metaped::pieceKey(p, uint32_t(k.lo), out, nullptr);                                        // the default pack
}
// Worker fiber: dress p in an outfit (a saved one, or another ped's look), 1:1: its look first when it has one, then
// every listed piece the outfit doesn't have off, and the pieces it has that p lacks on. Covering clothes on a ped with
// no body under them, and hair, only come off where a piece of the outfit took their place.
void dressPedIn(Ped p, const std::string who, const Outfit o, const std::string what) {
    if (!alive(p)) return util::notify(i18n::tr("%s is gone").c_str(), who.c_str());
    if (o.empty()) return util::notify(i18n::tr("%s: %s has nothing in it").c_str(), who.c_str(), what.c_str());
    if (p == game::me() && wearlook::active()) {  // the look you wear off first (it would come back)
        wearlook::takeOff(nullptr, true);
        p = game::me();  // built afresh: the ped you play now is a new one
        if (!alive(p)) return util::notify(i18n::tr("%s is gone").c_str(), who.c_str());
    }
    snapshot(p);
    std::vector<metaped::Component> before, after;
    metaped::look(p, &before, nullptr);
    if (o.look >= 0) {
        std::string why;
        const looks::Result r = looks::wear(p, o.look, &why);
        if (r != looks::Result::Done) {
            util::log("wardrobe: dressing %s in %s: its look %d: %s (%s)", who.c_str(), what.c_str(), o.look, looks::text(r), why.c_str());
            if (!game::exists(p)) return util::notify(i18n::tr("%s is gone").c_str(), who.c_str());
            return util::notify(i18n::tr("%s: look %d didn't go on: %s").c_str(), who.c_str(), o.look, i18n::tr(why).c_str());
        }
        std::vector<metaped::Component> mid;
        settle(p, before, &mid);
        if (!alive(p)) return util::notify(i18n::tr("%s is gone").c_str(), who.c_str());
        learnLook(p, o.look);
    }
    // What it should wear: the look's pieces (now on) but the ones taken off, the saved pieces for this body, and what
    // couldn't be saved if it's still on.
    std::vector<metaped::PieceKey> mine;
    int noFit = 0;
    for (const metaped::PieceKey& k : o.keys) {
        metaped::PieceKey own;
        if (keyFor(p, k, &own)) mine.push_back(own);
        else ++noFit;
    }
    std::vector<uint32_t> target(o.kept);
    const std::vector<Piece> now = piecesOn(p);
    // after its look: what the look put on, but the pieces it lists as off; a catalog piece left from before (never part of
    // a model's own look) stays only if the outfit has it
    if (o.look >= 0)
        for (const Piece& q : now)
            if (std::find(o.minus.begin(), o.minus.end(), q.item) == o.minus.end() && !catalog(q.item)) target.push_back(q.item);
    for (const metaped::PieceKey& k : mine) target.push_back(uint32_t(k.lo));
    auto wanted = [&](uint32_t item) { return std::find(target.begin(), target.end(), item) != target.end(); };
    std::vector<uint32_t> cats;
    metaped::read(p, &cats, nullptr);
    const bool body = storyPedNow(p) || metaped::hasBody(cats);
    int off = 0;
    // Held back, off only once a piece of the outfit takes their place: covering clothes on a ped with no body under them,
    // and hair (its own hair may have no key, so taking a hairstyle off could leave it bald).
    std::vector<Piece> held;
    for (const Piece& q : now) {
        if (wanted(q.item)) continue;
        if ((metaped::covers(q.cat) && !body) || metaped::hair(q.cat)) { held.push_back(q); continue; }
        if (metaped::removeItem(p, q.item, nullptr)) ++off;
    }
    if (off) WAIT(200);
    std::vector<metaped::PieceKey> toWear;
    for (const metaped::PieceKey& k : mine)
        if (std::find_if(now.begin(), now.end(), [&](const Piece& q) { return q.item == uint32_t(k.lo); }) == now.end()) toWear.push_back(k);
    std::vector<uint32_t> missing;
    const int on = toWear.empty() ? 0 : wearKeys(p, toWear, &missing);
    if (!held.empty()) {
        std::vector<metaped::Worn> w;
        metaped::worn(p, &w, nullptr);
        for (const Piece& q : held) {
            const bool replaced = std::any_of(w.begin(), w.end(), [&](const metaped::Worn& x) { return x.cat == q.cat && x.item != q.item && wanted(x.item); });
            if (replaced && metaped::removeItem(p, q.item, nullptr)) ++off;
        }
    }
    settle(p, before, &after);
    if (!game::exists(p)) return util::notify(i18n::tr("%s is gone").c_str(), who.c_str());
    // 0.11.0: a saved outfit's 1:1 list: anything still different, piece by piece (hair, makeup, tattoos, accessories...)
    std::vector<metaped::Worn> differ;
    const bool oneToOne = o.exact.empty() || exactly(p, o.exact, who, &differ);
    if (p == game::me()) wearlook::chose(p);  // the guard never takes these off as a look's
    PedState& st = stateOf(p);
    st.look = o.look;
    st.added.clear();
    for (const metaped::PieceKey& k : mine)
        if (std::find(missing.begin(), missing.end(), uint32_t(k.lo)) == missing.end()) st.added.push_back(uint32_t(k.lo));
    util::log("wardrobe: dressed %s in %s: look %d, %d off, %d of %zu pieces on (%zu already on), %zu didn't load, %d don't fit this body, "
              "%zu kept as they couldn't be saved; look %zu -> %zu", who.c_str(), what.c_str(), o.look, off, on, toWear.size(), mine.size() - toWear.size(),
              missing.size(), noFit, o.kept.size(), before.size(), after.size());
    for (const metaped::Worn& x : o.exact)
        if (std::none_of(st.added.begin(), st.added.end(), [&x](uint32_t i) { return i == x.item; }) && metaped::listable(x.cat)) st.added.push_back(x.item);
    if (!o.exact.empty() && oneToOne) util::notify(i18n::tr("%s is wearing %s, exactly as saved").c_str(), who.c_str(), what.c_str());
    else if (!o.exact.empty())
        util::notify(i18n::tr("%s is wearing %s, except %d piece%s the game wouldn't change (ViceHook.log)").c_str(), who.c_str(), what.c_str(),
                     int(differ.size()), i18n::plural(differ.size()));
    else if (!noFit && missing.empty()) util::notify(i18n::tr("%s is wearing %s").c_str(), who.c_str(), what.c_str());
    else util::notify(i18n::tr("%s is wearing %s: %d piece%s on, %d don't fit this body, %d didn't load").c_str(), who.c_str(), what.c_str(), on,
                      i18n::plural(on), noFit, int(missing.size()));
    ui::refresh();
}
// Save what p wears, with its model, as outfit `slot` (any slot, whatever was there). False (and why) when there's
// nothing that could be put back.
bool saveOutfit(const Ped& p, int slot, std::string* why) {
    Outfit o = capture(p);
    o.exact = everyPiece(p);
    if (std::none_of(o.exact.begin(), o.exact.end(), [](const metaped::Worn& x) { return x.keyAt >= 0; }) && o.look < 0 && o.keys.empty()) o.exact.clear();
    if (o.empty()) {
        if (why) *why = o.kept.empty() ? util::fmt(i18n::tr("%s isn't wearing anything to save").c_str(), pedLabel(p).c_str())
                                       : util::fmt(i18n::tr("%s's own clothes can't be saved piece by piece: put on the look it wears in Character Looks first, then save").c_str(),
                                                   pedLabel(p).c_str());
        return false;
    }
    util::Ini ini;
    ini.load(outfitsPath());
    ini.set(slotKey(slot), modelId(p) + "|" + encode(o));
    saveOutfits(ini);
    util::log("wardrobe: saved outfit %d: %s (%s): look %d, %zu pieces, %zu look pieces off, %zu that can't be saved; 1:1: %s", slot, pedLabel(p).c_str(),
              modelId(p).c_str(), o.look, o.keys.size(), o.minus.size(), o.kept.size(), pieceList(o.exact).c_str());
    return true;
}
// Worker fiber: you become `model`, then you're dressed in `o` (an outfit slot of another model, or of Jason's / Lucia's
// page).
void becomeIn(uint64_t model, const Outfit o, const std::string what) {
    const std::string label = peds::nameOf(model);
    if (!game::modelIsPed(model)) return util::notify("%s is not a ped model in this game build", label.c_str());
    if (!game::setPlayerModel(model)) return util::notify("The game didn't switch to %s (ViceHook.log)", label.c_str());
    for (int i = 0; i < 20 && !alive(game::me()); ++i) WAIT(100);
    const Ped me = game::me();
    if (animals::controlling()) animals::becameAnimal(me);
    util::log("wardrobe: became %s for %s", label.c_str(), what.c_str());
    dressPedIn(me, pedLabel(me), o, what);
}
// Worker fiber: the NPC swapped for a ped of `model` where it stands (the inspector selects the new one), dressed in `o`.
void replaceIn(const Ped old, uint64_t model, const Outfit o, const std::string what) {
    const std::string label = peds::nameOf(model);
    if (!alive(old)) return util::notify(i18n::tr("%s is gone").c_str(), pedLabel(old).c_str());
    const Vector3 pos = game::coords(old);
    const float heading = game::heading(old);
    const bool loaded = game::loadModel(model, 6000);
    if (!game::modelIsPed(model)) { game::releaseModel(model); return util::notify("%s is not a ped model in this game build", label.c_str()); }
    Ped np;
    const bool ok = game::createPed(model, pos, heading, &np);
    game::releaseModel(model);
    if (!ok || !game::exists(np)) {
        util::log("wardrobe: swapping %s for %s: no ped made (loaded %d)", pedLabel(old).c_str(), label.c_str(), loaded);
        return util::notify("Couldn't spawn %s (ViceHook.log)", label.c_str());
    }
    ENTITY::SET_ENTITY_AS_MISSION_ENTITY(np, TRUE, TRUE);
    ENTITY::SET_ENTITY_HEADING(np, heading);
    Ped gone = old;
    game::deleteEntity(gone);
    npc::select(np);
    pedClothingFor(np, "");
    util::log("wardrobe: swapped %s for %s for %s", pedLabel(old).c_str(), label.c_str(), what.c_str());
    dressPedIn(np, pedLabel(np), o, what);
}

// What look `index` of p's model put on (read just after it went on): kept for Put Clothes Back, and any ped of that
// model whose look before Kerosene's first change turns out to be this one is marked as wearing it then.
void learnLook(const Ped& p, int index) {
    std::vector<uint32_t> items;
    for (const Piece& q : piecesOn(p)) items.push_back(q.item);
    if (items.empty()) return;
    const uint64_t model = game::modelOf(p);
    std::vector<uint32_t>& known = g_lookItems[model][index];
    known = itemSet(items);
    for (auto& [h, st] : g_peds)
        if (st.model == model && st.snapped && st.originalLook < 0 && itemSet(originalItems(st)) == known) {
            st.originalLook = index;
            util::log("wardrobe: %s's own look was look %d", pedLabel(st.ped).c_str(), index);
        }
}

// Worker fiber: p in look `index` of its own model (Character Looks, looks.cpp: pull request #26), through the game's
// own dressing. The look before Kerosene's first change is saved first, so Put Clothes Back undoes it.
bool lookOnPed(const Ped p, const std::string who, const int index, const bool quiet) {
    auto say = [quiet](const std::string& text) { if (!quiet) util::notify("%s", text.c_str()); return false; };
    if (!alive(p)) return say(util::fmt(i18n::tr("%s is gone").c_str(), who.c_str()));
    if (p == game::me() && wearingLook()) return false;  // Wear Their Look would put its look straight back
    snapshot(p);
    std::vector<metaped::Component> before, after;
    const bool seen = metaped::look(p, &before, nullptr);  // the look can be read: the change can be checked
    std::string why;
    const double t0 = util::now();
    const looks::Result r = looks::wear(p, index, &why);
    if (r != looks::Result::Done) {
        util::log("wardrobe: look %d on %s: %s (%s) after %.1f s", index, who.c_str(), looks::text(r), why.c_str(), util::now() - t0);
        if (!game::exists(p)) return say(util::fmt(i18n::tr("%s is gone").c_str(), who.c_str()));
        return say(util::fmt(i18n::tr("%s: look %d didn't go on: %s").c_str(), who.c_str(), index, i18n::tr(why).c_str()));
    }
    const bool shows = !seen || settle(p, before, &after);
    if (!game::exists(p)) return say(util::fmt(i18n::tr("%s is gone").c_str(), who.c_str()));
    PedState& st = stateOf(p);
    st.added.clear();  // the whole look took the place of the pieces Kerosene had put on
    st.look = index;
    learnLook(p, index);
    util::log("wardrobe: %s in look %d after %.1f s: look %zu -> %zu components, %s", who.c_str(), index, util::now() - t0, before.size(), after.size(),
              !seen ? "not checked" : shows ? "changed" : "UNCHANGED");
    if (quiet) return true;
    if (shows) util::notify(i18n::tr("%s is in look %d").c_str(), who.c_str(), index);
    else util::notify(i18n::tr("%s: look %d was put on, but nothing changed on screen (it may be the look it wears)").c_str(), who.c_str(), index);
    ui::refresh();
    return true;
}

// The menu side: the ped is looked up when a row is used (it can have gone or changed since the page was drawn).
bool liveReady(Ped* p, std::string* who) {
    *p = liveTarget();
    if (!alive(*p)) {
        util::notify(i18n::tr(g_liveMode == Live::Npc ? "No ped to dress: select one first" : "No character to dress").c_str());
        return false;
    }
    std::string why;
    if (!metaped::canWear(&why)) {
        util::notify(i18n::tr("Clothing for peds: %s").c_str(), why.c_str());
        return false;
    }
    *who = pedLabel(*p);
    return true;
}
void livePut(uint32_t id, std::string name) {
    if (isBody(id)) return util::notify(i18n::tr("That's the body: it stays").c_str());
    Ped p;
    std::string who;
    if (!liveReady(&p, &who)) return;
    if (g_liveMode != Live::Npc) keepOff("you put something on");
    else stateOf(p).keep = g_liveKeep = false;
    jobs::post((i18n::tr("Dressing") + " " + who).c_str(), [p, who, id, name] { wearOnPed(p, who, id, name); });
}
void liveOff(uint32_t item, uint32_t cat, std::string name) {
    Ped p;
    std::string who;
    if (!liveReady(&p, &who)) return;
    jobs::post((i18n::tr("Undressing") + " " + who).c_str(), [p, who, item, cat, name] { takeOffPed(p, who, item, cat, name); });
}

// Character Looks: one of the ped's own model's looks (the menu side; the job is lookOnPed).
void liveLook(int index) {
    if (g_liveMode == Live::Story && wearingLook()) return;
    const Ped p = liveTarget();
    if (!alive(p)) return util::notify(i18n::tr(g_liveMode == Live::Npc ? "No ped to dress: select one first" : "No character to dress").c_str());
    std::string why;
    if (!looks::supported(&why)) return util::notify(i18n::tr("Character Looks: %s").c_str(), i18n::tr(why).c_str());
    if (g_liveMode != Live::Npc) keepOff("you put a look on");
    else stateOf(p).keep = g_liveKeep = false;
    const std::string who = pedLabel(p);
    jobs::post((i18n::tr("Dressing") + " " + who).c_str(), [p, who, index] { lookOnPed(p, who, index, false); });
}
void liveNextLook() {
    const Ped p = liveTarget();
    if (!alive(p)) return liveLook(0);  // says there's no ped
    std::string why;
    const int n = looks::count(p, &why);
    if (n < 0) return util::notify(i18n::tr("Character Looks: %s").c_str(), i18n::tr(why).c_str());
    if (n == 0) return util::notify(i18n::tr("%s has no looks of its own").c_str(), pedLabel(p).c_str());
    liveLook((lastLook(p) + 1) % n);
}
// Wear outfit `slot` on the page's ped: its own model is dressed; another model is made first (you become it, an NPC is
// swapped for one of it where it stands).
void wearSlot(int slot) {
    util::Ini ini;
    ini.load(outfitsPath());
    const Slot s = readSlot(ini, slot);
    if (s.empty()) return util::notify(i18n::tr("Outfit %d is empty").c_str(), slot);
    const std::string what = util::fmt(i18n::tr("outfit %d").c_str(), slot);
    Ped q;
    std::string who;
    if (!liveReady(&q, &who)) return;
    if (g_liveMode == Live::Self) keepOff("you changed into an outfit");
    else stateOf(q).keep = g_liveKeep = false;
    const Outfit o = s.o;
    const int press = ++g_outfitPress;  // only the newest outfit press is put on (applyList)
    util::toast(i18n::tr("Changing into %s...").c_str(), what.c_str());
    if (game::modelOf(q) == s.model) {
        jobs::post((i18n::tr("Dressing") + " " + who).c_str(), [q, who, o, what, press] { if (press == g_outfitPress) dressPedIn(q, who, o, what); });
        return;
    }
    const uint64_t model = s.model;
    if (g_liveMode == Live::Self) {
        jobs::post((i18n::tr("Changing model to") + " " + slotWho(s)).c_str(), [model, o, what, press] { if (press == g_outfitPress) becomeIn(model, o, what); });
        return;
    }
    if (storyPedNow(q) || bodyguards::isBodyguard(q))
        return util::notify(i18n::tr("%s can't be swapped for another model: pick an outfit of its own model").c_str(), who.c_str());
    jobs::post((i18n::tr("Changing model to") + " " + slotWho(s)).c_str(), [q, model, o, what, press] { if (press == g_outfitPress) replaceIn(q, model, o, what); });
}

// The look Kerosene last put on the page's ped, for the rows' values: read at most four times a second, not per row.
int liveLastLook() {
    static double at = 0;
    static Ped who;
    static int last = -1;
    const Ped q = liveTarget();
    if (util::now() - at > 0.25 || q != who) at = util::now(), who = q, last = game::exists(q) ? lastLook(q) : -1;
    return last;
}
// How many looks the page's ped has, read at most once a second (for the row's value; the looks are kept per model).
int liveLookCount() {
    static double at = 0;
    static Ped who;
    static int n = -1;
    const Ped q = liveTarget();
    if (util::now() - at > 1.0 || q != who) at = util::now(), who = q, n = alive(q) ? looks::count(q) : -1;
    return n;
}
// The model's own name (cs_mandy), for the look rows' descriptions.
std::string modelName(const Ped& p) {
    const uint64_t key = game::modelOf(p);
    const models::Model* m = models::find(models::PEDS, key);
    return m ? m->name : util::fmt("0x%016llX", (unsigned long long)key);
}

void addLiveCategories(ui::Menu& m, int group, const Body& body) {
    const std::vector<int>& count = liveCounts(body);
    for (int c = 0; c < kCatCount; ++c) {
        if (kCats[c].group != group || !count[size_t(c)]) continue;
        bool dup = false;
        int n = count[size_t(c)];
        for (int d = 0; d < kCatCount; ++d)
            if (d != c && kCats[d].group == group && std::string(kCats[d].name) == kCats[c].name) {
                if (d < c) dup = true;
                else n += count[size_t(d)];
            }
        if (dup) continue;
        const int ci = c;
        m.link(catTitle(c, body.male), g_liveCat, util::fmt(i18n::tr("%d items. Select one to put it on.").c_str(), n),
               [ci] { g_liveCatIdx = ci; ui::get(g_liveCat).filter.clear(); })
            .val([n] { return util::fmt("%d", n); });
    }
}

// The rows of the live wardrobe page (the Wardrobe for a model you became, or NPC Inspector > Clothing).
void liveRows(ui::Menu& m) {
    const Ped p = liveTarget();
    const bool ok = alive(p);
    std::string why;
    const bool can = metaped::canWear(&why);
    m.info(g_liveMode == Live::Self ? "Character" : "Ped",
           g_liveMode == Live::Self ? "The model you control (became in Model Changer). Jason and Lucia use their own wardrobe here."
                                    : "The ped selected in the NPC Inspector (or the one you spawned last with the Ped Spawner).",
           [] { return pedLabel(liveTarget()); });
    if (g_liveMode == Live::Npc)  // from woxa99's pull request #20
        m.action(i18n::tr("Select Nearest Ped"), i18n::tr("Dress someone else on this page: the person you face within 10 m, else the "
                 "nearest within 40 m. They become the NPC Inspector's ped too."), [] {
            const Ped q = peds::clothingCandidate();
            if (!alive(q)) return util::notify("%s", i18n::tr("Nobody within 40 m").c_str());
            npc::select(q);
            pedClothingFor(q, "");
            util::notify(i18n::tr("Clothing: now %s").c_str(), pedLabel(q).c_str());
            ui::refresh();
        });
    if (!can) m.info("Clothing", why, [] { return i18n::tr("unavailable"); }).na();
    m.link("Wearing Now", g_liveWearing, i18n::tr("Every piece on this ped, its own clothes included. Select one to take it off."))
        .val([] {
            static double at = 0;
            static Ped who;
            static size_t n = 0;
            const Ped q = liveTarget();
            if (util::now() - at > 1.0 || q != who) at = util::now(), who = q, n = alive(q) ? piecesOn(q).size() : 0;  // read at most once a second
            return util::fmt("%zu", n);
        });
    m.action(i18n::tr("Take Off Everything"), i18n::tr("Takes every piece of clothing and every accessory off this ped, underwear included. Hair, face "
             "and body stay. A model with no body under its clothes only loses its accessories."),
             [] {
                 Ped q;
                 std::string who;
                 if (!liveReady(&q, &who)) return;
                 jobs::post(i18n::tr("Taking clothes off").c_str(), [q, who] { stripPed(q, who); });
             }).exp();
    if (g_liveMode == Live::Self) {
        m.toggle(i18n::tr("Stay Undressed"), &g_keep, i18n::tr("Keeps you undressed: clothes the game puts back are taken off again within half a "
                 "second. Switches itself off when you put something on or ask for the clothes back."),
                 [] { if (g_keep && game::exists(game::me())) snapshot(game::me()); keepToggled(); }).exp()
            .noSave();  // never undresses anyone by itself at a game start (Remember Options)
    } else if (ok) {
        g_liveKeep = stateOf(p).keep;
        m.toggle(i18n::tr("Stay Undressed"), &g_liveKeep, i18n::tr("Keeps this ped undressed: clothes the game puts back are taken off again within half a "
                 "second, while the ped is around. Turning it on also takes everything off now."),
                 [p] {
                     PedState& s = stateOf(p);
                     s.keep = g_liveKeep;
                     if (!s.keep) return util::notify(i18n::tr("Stay Undressed off for %s").c_str(), pedLabel(p).c_str());
                     s.keepNext = 0, s.keepWin = 0, s.keepCount = 0;
                     const std::string who = pedLabel(p);
                     jobs::post(i18n::tr("Taking clothes off").c_str(), [p, who] { stripPed(p, who); });
                 }).exp()
            .noSave();  // this ped's own state, not a choice to keep
    }
    m.action(i18n::tr("Put Clothes Back"), i18n::tr("Back in the clothes this ped wore before Kerosene's first change: what wasn't there comes off, what "
             "was there goes on again, the game's own pieces included."),
             [] {
                 Ped q;
                 std::string who;
                 if (!liveReady(&q, &who)) return;
                 if (g_liveMode == Live::Self) keepOff("you asked for the clothes back");
                 else stateOf(q).keep = g_liveKeep = false;
                 jobs::post(i18n::tr("Putting clothes back").c_str(), [q, who] { restorePed(q, who); });
             });
    m.link("Character Looks", g_liveLooks, i18n::tr("The looks the game has for this ped's model, each a whole outfit, the ones it never picks at "
           "random included (cs_mandy's look 1). Select one to put it on."))
        .val([] { const int n = liveLookCount(); return n < 0 ? std::string("-") : util::fmt("%d", n); })
        .exp();
    m.link("Clothing", g_liveClothing, "Every top, jacket, pair of pants, shoes, hat, glasses, jewellery... Select any piece to put it on.");
    m.link("Hair & Body", g_liveBody, "Hairstyles, hair colour, facial hair, makeup, nails, tattoos, piercings, grills. Select any one to put it on.");
    m.link("Outfits", g_liveOutfits, i18n::tr("Saved outfits of any model, every piece 1:1: wear one, and a ped of another model becomes that model in it. Save what this ped wears in any slot (15, more at the bottom)."));
    if (g_liveMode == Live::Npc) {
        m.action(i18n::tr("Dress Like Me"), i18n::tr("Puts what you're wearing on this ped. Pieces made for the other body are made for its body; "
                 "the ones that have no version for it are left out."),
                 [] {
                     Ped q;
                     std::string who;
                     if (!liveReady(&q, &who)) return;
                     const Ped me = game::me();
                     const Outfit o = capture(me, game::modelOf(me) == game::modelOf(q));  // your look too when it's the same model
                     if (o.empty()) return util::notify(i18n::tr("You aren't wearing anything to copy").c_str());
                     jobs::post((i18n::tr("Dressing") + " " + who).c_str(), [q, who, o] { dressPedIn(q, who, o, i18n::tr("your clothes")); });
                 }).exp();
        m.action(i18n::tr("Dress Me Like This Ped"), i18n::tr("Puts this ped's clothes on you, when you're a model from Peds (Jason and Lucia dress "
                 "from their wardrobe)."),
                 [] {
                     Ped q;
                     std::string who;
                     if (!liveReady(&q, &who)) return;
                     const Ped me = game::me();
                     if (storyPedNow(me)) return util::notify(i18n::tr("Jason and Lucia dress from their wardrobe: become a model in Model Changer first").c_str());
                     const Outfit o = capture(q, game::modelOf(me) == game::modelOf(q));
                     if (o.empty()) return util::notify(i18n::tr("%s isn't wearing anything to copy").c_str(), who.c_str());
                     keepOff("you put something on");
                     const std::string meName = pedLabel(me), what = util::fmt(i18n::tr("%s's clothes").c_str(), who.c_str());
                     jobs::post((i18n::tr("Dressing") + " " + meName).c_str(), [me, meName, o, what] { dressPedIn(me, meName, o, what); });
                 }).exp();
    }
    m.toggle("Both Genders", &g_liveAllGenders, "Also list pieces made for the other gender (they may not fit). While it's on, every tagged "
             "piece says (Men's) or (Women's) after its name.", [] { ui::refresh(); });
    m.info("Note", i18n::tr("Any piece from the catalog, on any ped: each one is loaded by the game, takes the place of what it covers and goes "
           "on where the ped stands. A piece made for another body may not show. The game can dress an ambient ped again "
           "when it reloads it; peds you spawned keep their clothes."),
           [] { return std::string("EXP"); });
}

void buildLiveMenus() {
    g_liveMenu = wardrobe::pedClothingMenu();
    g_liveWearing = ui::create("Wearing Now", "wardrobe_live_wearing");
    g_liveClothing = ui::create("Clothing", "wardrobe_live_clothing");
    g_liveBody = ui::create("Hair & Body", "wardrobe_live_body");
    g_liveCat = ui::create("Category", "wardrobe_live_category");
    g_liveOutfits = ui::create("Outfits", "wardrobe_live_outfits");
    g_liveLooks = ui::create("Character Looks", "wardrobe_live_looks");
    g_outfitSave = ui::create("Save Current As", "wardrobe_outfit_save");
    g_outfitDelete = ui::create("Delete an Outfit", "wardrobe_outfit_delete");
    ui::get(g_liveMenu).rebuild = [](ui::Menu& m) {
        g_liveMode = Live::Npc;
        liveRows(m);
    };
    ui::get(g_liveClothing).rebuild = [](ui::Menu& m) {
        addLiveCategories(m, 0, liveBody());
        m.link("Extra Pieces", g_extraMenu, i18n::tr("Pieces the game has outside its clothing catalog: from its kit tables (NPC and shop-display "
               "hats, glasses, shoes, bags...) and Jason's and Lucia's story outfit sets. They have no names in the game's files."),
               [] { g_extraStory = false; })
            .exp()
            .markNew("0.11.0");
    };
    g_extraMenu = ui::create("Extra Pieces", "wardrobe_extra");
    g_extraCat = ui::create("Extra Pieces", "wardrobe_extra_group");
    ui::get(g_extraMenu).rebuild = [](ui::Menu& m) {
        const bool male = g_extraStory ? g_male == 1 : liveBody().male;
        const bool both = g_extraStory ? g_allGenders : g_liveAllGenders;
        std::map<int, int> n;  // group -> pieces for this body
        for (int i = 0; i < kExtraCount; ++i) {
            const ExtraItem& x = kExtras[i];
            if (x.kind == kExtraPhone && !g_extraStory) continue;  // a phone case goes on Jason's or Lucia's phone
            if (!both && x.gender != (male ? 1 : 2)) continue;
            ++n[x.kind == kExtraPhone ? -3 : x.kind == kExtraStory ? -2 : x.cat];
        }
        m.info("Note", i18n::tr("Not in the game's clothing catalog, so they have no names: numbered per kind. Each goes on the live look "
               "like an unowned catalog piece. Kit pieces are the game's own NPC and shop-display pieces; some may not fit or show "
               "on this body (the notification says so)."), [] { return std::string("EXP"); });
        for (const auto& [g, cnt] : n) {
            const int gv = g;
            const std::string title = g == -3 ? i18n::tr("Phone Cases") : g == -2 ? i18n::tr("Story Outfit Pieces")
                                    : g == -1 ? i18n::tr("Unsorted Kit Pieces") : catTitle(g, male);
            m.link(title, g_extraCat, util::fmt(i18n::tr("%d items. Select one to put it on.").c_str(), cnt), [gv] { g_extraGroup = gv; })
                .val([cnt] { return util::fmt("%d", cnt); });
        }
    };
    ui::get(g_extraCat).rebuild = [](ui::Menu& m) {
        const bool male = g_extraStory ? g_male == 1 : liveBody().male;
        const bool both = g_extraStory ? g_allGenders : g_liveAllGenders;
        const int g = g_extraGroup;
        m.title = g == -3 ? i18n::tr("Phone Cases") : g == -2 ? i18n::tr("Story Outfit Pieces") : g == -1 ? i18n::tr("Unsorted Kit Pieces") : catTitle(g, male);
        for (int i = 0; i < kExtraCount; ++i) {
            const ExtraItem& x = kExtras[i];
            const int xg = x.kind == kExtraPhone ? -3 : x.kind == kExtraStory ? -2 : x.cat;
            if (xg != g || (!both && x.gender != (male ? 1 : 2))) continue;
            if (x.kind == kExtraPhone && !g_extraStory) continue;
            const std::string l = xlabel(x) + (both ? " " + i18n::tr(x.gender == 1 ? "(Men's)" : "(Women's)") : std::string());
            const uint32_t id = x.item, pack = x.pack;
            const bool phone = x.kind == kExtraPhone;
            m.action(l, util::fmt(i18n::tr(phone ? "Puts this case on the character's phone (added to their inventory first). Item 0x%08X."
                                                 : "Select to put it on. Item 0x%08X, pack 0x%08X.").c_str(), id, pack ? pack : 0x44E21C90u),
                     [id, pack, l, phone] {
                         if (phone) return phoneCase(id, l);
                         Ped p;
                         std::string who;
                         if (g_extraStory) {
                             p = persPed();
                             who = whoLabel();
                             if (!alive(p)) return util::notify(i18n::tr("%s isn't here").c_str(), who.c_str());
                             keepOff("you put something on");
                         } else if (!liveReady(&p, &who)) {
                             return;
                         }
                         jobs::post((i18n::tr("Dressing") + " " + who).c_str(), [p, who, id, l, pack] { wearOnPed(p, who, id, l, false, pack); });
                     });
        }
    };
    ui::get(g_liveBody).rebuild = [](ui::Menu& m) { addLiveCategories(m, 1, liveBody()); };
    ui::get(g_liveCat).rebuild = [](ui::Menu& m) {
        g_liveCatRowIds.clear();
        if (g_liveCatIdx < 0 || g_liveCatIdx >= kCatCount) return;
        const Body body = liveBody();
        m.title = catTitle(g_liveCatIdx, body.male);
        m.action(util::fmt("Search in %s", i18n::tr(m.title).c_str()), "Filter by name or colour.", [] { search(ui::currentMenu()); });
        g_liveCatRowIds.push_back(0);
        if (!m.filter.empty()) {
            m.action("Clear Search", "Show the whole category.", [] { ui::get(ui::currentMenu()).filter.clear(); ui::refresh(); });
            g_liveCatRowIds.push_back(0);
        }
        const std::string f = util::lower(m.filter);
        const Ped p = liveTarget();
        std::vector<uint32_t> on;  // what the ped wears now, read once for the page
        if (alive(p))
            for (const Piece& q : piecesOn(p)) on.push_back(q.item);
        const std::vector<int>& indices = catItems(g_liveCatIdx);
        m.items.reserve(indices.size() + 2);
        for (int i : indices) {
            const CatItem& c = kItems[i];
            if (!fitsBody(i, body)) continue;
            const std::string l = label(c) + genderTag(c, g_liveAllGenders);
            if (!f.empty() && util::lower(l).find(f) == std::string::npos) continue;
            const uint32_t idv = c.id;
            const bool wearing = std::find(on.begin(), on.end(), idv) != on.end();
            g_liveCatRowIds.push_back(idv);
            m.action(l, util::fmt(i18n::tr(wearing ? "Wearing it now: select to take it off. Item 0x%08X.%s" : "Select to put it on. Item 0x%08X.%s").c_str(), idv,
                                  c.gender == 1 ? i18n::tr(" Men's.").c_str() : c.gender == 2 ? i18n::tr(" Women's.").c_str() : "") + flagNote(c),
                     [idv, l, wearing] {
                         ++g_hover.seq;
                         g_hover.pendingId = 0;
                         g_hover.pendingAt = 0;
                         g_hover.wantRestore = false;
                         if (g_hover.active) {
                             if (g_hover.appliedId && g_hover.appliedId != idv && game::exists(g_hover.ped))
                                 metaped::removeItem(g_hover.ped, g_hover.appliedId, nullptr);
                             g_hover.active = false;
                             g_hover.appliedId = 0;
                             g_hover.appliedCats.clear();
                             g_hover.removedBaseline.clear();
                             g_hover.baselineWorn.clear();
                         }
                         if (wearing) liveOff(idv, 0, l); else livePut(idv, l);
                     })
                .val([wearing] { return i18n::tr(wearing ? "Wearing" : "Put On"); });
        }
    };
    ui::get(g_liveWearing).rebuild = [](ui::Menu& m) {
        const Ped p = liveTarget();
        std::string why;
        if (!alive(p)) { m.info("Ped", "No ped selected.", [] { return i18n::tr("none"); }); return; }
        const std::vector<Piece> on = piecesOn(p, &why);
        if (on.empty()) { m.info("Wearing Now", why.empty() ? i18n::tr("Nothing that comes off.") : why, [] { return std::string("0"); }); return; }
        const std::vector<uint32_t>& mine = addedOn(p);
        for (const Piece& q : on) {
            const std::string l = pieceName(q.item, q.cat);
            const bool byKerosene = std::find(mine.begin(), mine.end(), q.item) != mine.end();
            const uint32_t item = q.item, cat = q.cat;
            m.action(l, util::fmt(i18n::tr("%s. Select to take it off. Item 0x%08X.").c_str(), metaped::name(q.cat).c_str(), q.item),
                     [item, cat, l] { liveOff(item, cat, l); })
                .val([byKerosene] { return i18n::tr(byKerosene ? "Put On" : "Own"); });
        }
    };
    // Character Looks (0.10.0, pull request #26 by dschmidt10): the model's own looks, any one of them on the ped.
    ui::get(g_liveLooks).rebuild = [](ui::Menu& m) {
        const Ped p = liveTarget();
        if (!alive(p)) { m.info("Ped", "No ped selected.", [] { return i18n::tr("none"); }); return; }
        m.info(g_liveMode != Live::Npc ? "Character" : "Ped", "Whose looks these are: the ped this page dresses.", [] { return pedLabel(liveTarget()); });
        std::string why;
        std::vector<uint32_t> ids;
        if (!looks::list(p, &ids, &why)) {
            m.info("Character Looks", why, [] { return i18n::tr("unavailable"); }).na();
            return;
        }
        if (ids.empty()) {
            m.info("Character Looks", "This model has no looks of its own in the game's outfit data: dress it from Clothing and Hair & Body instead.",
                   [] { return std::string("0"); });
            return;
        }
        const int n = int(ids.size());
        const std::string model = modelName(p);
        m.action("Next Look", util::fmt("Put on the next of this model's %d looks (after the last one, the first again).", n), [] { liveNextLook(); })
            .val([n] {
                const int last = liveLastLook();
                return last < 0 ? util::fmt("%d looks", n) : util::fmt("%d of %d", last, n - 1);
            })
            .exp();
        const uint64_t modelKey = game::modelOf(p);
        for (int i = 0; i < n; ++i) {
            m.action(util::fmt("Look %d", i),
                     util::fmt("Puts look %d of %s on (outfit:%s#look=%d, id 0x%08X): the whole look, in place of what it wears. Right: "
                               "star it in Model Changer > Saved Character Looks (or take the star off).", i, pedLabel(p).c_str(),
                               model.c_str(), i, ids[size_t(i)]),
                     [i] { liveLook(i); })
                .right([modelKey, i] { peds::toggleSavedLook(modelKey, i); }, "Star")  // woxa99, pull request #20
                .val([modelKey, i] {
                    const bool starred = peds::isLookSaved(modelKey, i);
                    if (liveLastLook() == i) return i18n::tr(starred ? "Starred, Put On" : "Put On");
                    return starred ? i18n::tr("Starred") : std::string();
                })
                .exp();
        }
        m.info("Note", i18n::tr("The game's own dressing puts the whole look on, where the ped stands. When the game dresses the ped again itself "
               "(a cutscene, a respawn, a model change) it picks its own look: choose it again. Put Clothes Back undoes it."),
               [] { return std::string("EXP"); });
    };
    ui::get(g_liveOutfits).rebuild = [](ui::Menu& m) {
        const Ped p = liveTarget();
        if (!alive(p)) { m.info("Ped", "No ped selected.", [] { return i18n::tr("none"); }); return; }
        util::Ini ini;
        ini.load(outfitsPath());
        if (migrateOutfits(ini)) saveOutfits(ini);
        m.action(i18n::tr("Original Look"), i18n::tr("Put Clothes Back: what this ped wore before Kerosene's first change."), [] {
            Ped q;
            std::string who;
            if (liveReady(&q, &who)) jobs::post(i18n::tr("Putting clothes back").c_str(), [q, who] { restorePed(q, who); });
        });
        const uint64_t here = game::modelOf(p);
        const int slots = slotCount(ini, "slots");
        for (int n = 1; n <= slots; ++n) {
            const Slot sl = readSlot(ini, n);
            std::string desc = slotSummary(sl);
            if (!sl.empty())
                desc += ". " + (sl.model == here ? i18n::tr("Change into this saved outfit.")
                                : g_liveMode == Live::Self ? util::fmt(i18n::tr("You become %s, in this outfit.").c_str(), slotWho(sl).c_str())
                                                           : util::fmt(i18n::tr("This ped is swapped for %s where it stands, in this outfit.").c_str(), slotWho(sl).c_str()));
            const std::string who = sl.empty() ? i18n::tr("empty") : slotWho(sl);
            m.action(util::fmt(i18n::tr("Outfit %d").c_str(), n), desc, [n] { wearSlot(n); }).val([who] { return who; });
        }
        // Your story character's own outfits, while you're a model: back to them in that outfit.
        if (g_liveMode == Live::Self && game::transformed()) {
            const std::string story = whoMale() ? "jason" : "lucia";
            for (int n = 1, most = slotCount(ini, story); n <= most; ++n) {
                const std::string cur = ini.get(util::fmt("%s_%d", story.c_str(), n));
                if (cur.empty()) continue;
                m.action(util::fmt(i18n::tr("%s Outfit %d").c_str(), whoLabel().c_str(), n),
                         util::fmt(i18n::tr("Back to %s, in their saved outfit %d.").c_str(), whoLabel().c_str(), n), [cur, n] {
                             keepOff("you changed into an outfit");
                             jobs::post(i18n::tr("Restoring your character").c_str(), [cur, n] {
                                 if (!game::restoreOriginal()) return util::notify("Couldn't switch back (ViceHook.log)");
                                 applyList(cur, util::fmt(i18n::tr("outfit %d").c_str(), n));
                             });
                         });
            }
        }
        m.link("Save Current As...", g_outfitSave, i18n::tr("Save what this ped wears, with its model, in any slot: every piece, 1:1."));
        m.link("Delete an Outfit...", g_outfitDelete, i18n::tr("Empty a slot."));
        addSlotsRow(m, "slots");
    };
    ui::get(g_outfitSave).rebuild = [](ui::Menu& m) {
        util::Ini ini;
        ini.load(outfitsPath());
        const int slots = slotCount(ini, "slots");
        for (int n = 1; n <= slots; ++n) {
            const Slot sl = readSlot(ini, n);
            const std::string who = sl.empty() ? i18n::tr("empty") : slotWho(sl);
            m.action(util::fmt(i18n::tr("Outfit %d").c_str(), n),
                     sl.empty() ? i18n::tr("Save what this ped wears here.") : util::fmt(i18n::tr("Holds %s: saving here replaces it.").c_str(), slotSummary(sl).c_str()), [n] {
                         const Ped q = liveTarget();
                         if (!alive(q)) return util::notify(i18n::tr("No ped to dress: select one first").c_str());
                         std::string why;
                         if (!saveOutfit(q, n, &why)) return util::notify("%s", why.c_str());
                         util::Ini in2;
                         in2.load(outfitsPath());
                         util::notify(i18n::tr("Saved outfit %d: %s").c_str(), n, slotSummary(readSlot(in2, n)).c_str());
                         ui::refresh();
                     }).val([who] { return who; });
        }
        addSlotsRow(m, "slots");
    };
    ui::get(g_outfitDelete).rebuild = [](ui::Menu& m) {
        util::Ini ini;
        ini.load(outfitsPath());
        int listed = 0;
        const int slots = slotCount(ini, "slots");
        for (int n = 1; n <= slots; ++n) {
            const Slot sl = readSlot(ini, n);
            if (sl.empty()) continue;
            ++listed;
            m.action(util::fmt(i18n::tr("Delete Outfit %d").c_str(), n), slotSummary(sl), [n] {
                util::Ini in2;
                in2.load(outfitsPath());
                in2.set(slotKey(n), "");
                saveOutfits(in2);
                util::notify(i18n::tr("Outfit %d deleted").c_str(), n);
                ui::refresh();
            }).val([who = slotWho(sl)] { return who; });
        }
        if (!listed) m.info("Outfits", "No saved outfits.", [] { return std::string("0"); });
    };
}

void storyLiveWear(uint32_t id, std::string name) {
    const Ped p = storyPed();
    util::log("wardrobe: the game wouldn't add %08X to %s's wardrobe: putting it on the live look", id, whoName());
    if (wearOnPed(p, whoLabel(), id, name)) {
        unequipReplaced(id);  // only unequip replaced wardrobe pieces once the live piece is actually on
        reload();
    }
}
Ped persPed() { return PERSCHAR::_GET_PERSCHAR_PED_INDEX(PERSCHAR::VI_GET_PERSISTENT_CHARACTER(charHash())); }
void lookReplaced(const Ped& p) {
    const auto it = g_peds.find(pedKey(p));
    if (it != g_peds.end() && it->second.ped == p) it->second.look = -1;
}
// Kerosene's record of the look (lastLook) can outlive it: Take Off Everything, a cutscene or a safe house dress the
// character without Kerosene. So a look counts as on only when the pieces it was seen to put on (learnLook) are all on
// the character now; unknown pieces count as not on, so the look is put on again rather than trusted (review of #40).
bool lookShowing(const Ped& p, int index) {
    if (index < 0 || lastLook(p) != index) return false;
    const auto m = g_lookItems.find(game::modelOf(p));
    if (m == g_lookItems.end()) return false;
    const auto l = m->second.find(index);
    if (l == m->second.end() || l->second.empty()) return false;
    std::vector<uint32_t> on;
    for (const Piece& q : piecesOn(p)) on.push_back(q.item);
    for (uint32_t it : l->second)
        if (std::find(on.begin(), on.end(), it) == on.end()) return false;
    return true;
}
std::vector<std::pair<uint32_t, uint32_t>> storyLivePieces() {
    std::vector<std::pair<uint32_t, uint32_t>> out;
    const Ped p = storyPed();
    if (!game::exists(p)) return out;
    auto it = g_peds.find(pedKey(p));
    if (it == g_peds.end() || it->second.added.empty() || it->second.ped != p) return out;
    for (const Piece& q : piecesOn(p))
        if (std::find(it->second.added.begin(), it->second.added.end(), q.item) != it->second.added.end()) out.push_back({q.item, q.cat});
    return out;
}
// #75: is the story character showing what its wardrobe says it wears? Every worn clothing piece of the wardrobe must be
// on its live look (by item), and no mission outfit may be set (finishLook drops it). False when it can't be told, so
// the caller builds the look as before: this only ever saves a build, it never skips a needed one.
bool wardrobeShows(const Ped& p, std::string* detail) {
    if (!metaped::supported(nullptr) || storyOutfit()) return false;
    std::vector<metaped::Worn> w;
    if (!metaped::worn(p, &w, nullptr)) return false;
    int clothes = 0, missing = 0;
    for (const Owned& o : g_c.items) {
        if (!o.worn || isBody(o.item) || !isClothing(o.item)) continue;
        ++clothes;
        if (std::none_of(w.begin(), w.end(), [&o](const metaped::Worn& x) { return x.item == o.item; })) ++missing;
    }
    if (detail) *detail = util::fmt("%d of %d wardrobe clothing pieces on the look", clothes - missing, clothes);
    return clothes > 0 && !missing;
}
// Worker fiber (#75): the outfit's live-look pieces (`live`: pieces the game wouldn't add to the wardrobe) on the story
// character p, and Kerosene's other live-look pieces off. The wardrobe's build (finishLook -> metaped::dress) gives the
// game the wardrobe's pieces only and lands asynchronously: whenever it lands it removes the live pieces, including
// after they were put back, and a read taken before it landed still shows them (the reporter's 2, 1 or 0 pieces for the
// same press). So nothing is trusted until the look has held still and the build has had time to land (builtAt: when it
// was asked for, 0 for no build), and the pieces are watched for a while after the last ones went on: one that
// disappears goes on again, up to kLiveRounds times. Whatever is still missing at the end is reported, not counted as done.
constexpr int kLiveRounds = 3;
constexpr double kBuildLands = 2.5;  // seconds after a build before its result is trusted (in game it lands in about 1 s)
constexpr double kLiveWatch = 1.5;   // seconds the pieces are watched after the last ones went on
bool lookQuiet(const Ped& p, int maxPolls) {  // the look unchanged for 0.6 s (4 polls 150 ms apart), at most maxPolls polls
    std::vector<metaped::Component> last, now;
    if (!metaped::look(p, &last, nullptr)) return false;
    int still = 0;
    for (int i = 0; i < maxPolls && still < 4; ++i) {
        WAIT(150);
        if (!game::exists(p) || !metaped::look(p, &now, nullptr)) return false;
        still = metaped::differs(last, now) ? 0 : still + 1;
        last = now;
    }
    return still >= 4;
}
LiveResult dressStoryLive(const Ped& p, const std::vector<uint32_t>& live, const std::string& who, double builtAt) {
    LiveResult r;
    std::vector<uint32_t> put;
    auto has = [](const std::vector<uint32_t>& v, uint32_t id) { return std::find(v.begin(), v.end(), id) != v.end(); };
    auto onNow = [&p]() {
        std::vector<uint32_t> v;
        for (const Piece& q : piecesOn(p)) v.push_back(q.item);
        return v;
    };
    // Let the build land before anything is read. With no live pieces to put on or take off, a second (it lands in about
    // one in game) and the look holding still are enough: the full 2.5 s is for pieces that a late build would drop.
    const bool nothingLive = live.empty() && storyLivePieces().empty();
    while (builtAt > 0 && util::now() - builtAt < (nothingLive ? 1.0 : kBuildLands) && alive(p)) WAIT(100);
    lookQuiet(p, 20);
    if (nothingLive) return r;
    // Kerosene's live pieces the outfit doesn't have come off.
    for (const auto& [item, cat] : storyLivePieces())
        if (!has(live, item) && takeOffPed(p, who, item, cat, itemName(item), true)) ++r.off;
    double watchUntil = live.empty() ? 0 : util::now() + (builtAt > 0 ? kLiveWatch : 0.0);
    for (;;) {
        if (!alive(p)) { r.missing = live; break; }
        const std::vector<uint32_t> on = onNow();
        r.missing.clear();
        for (uint32_t id : live)
            if (!has(on, id) && !has(r.missing, id)) r.missing.push_back(id);
        if (r.missing.empty()) {
            if (util::now() >= watchUntil) break;  // on, and stayed on
            WAIT(150);
            continue;
        }
        if (r.rounds == kLiveRounds) break;
        if (r.rounds) util::log("wardrobe: %zu live-look piece%s gone again after round %d: putting %s back", r.missing.size(),
                                r.missing.size() == 1 ? "" : "s", r.rounds, r.missing.size() == 1 ? "it" : "them");
        ++r.rounds;
        for (uint32_t id : r.missing)
            if (wearOnPed(p, who, id, itemName(id), true) && !has(put, id)) put.push_back(id);
        lookQuiet(p, 20);
        watchUntil = util::now() + kLiveWatch;
    }
    r.put = int(put.size());  // pieces put on, each once however many rounds it took
    return r;
}
// One build for the whole look (0.11.0). A piece the game won't add to Jason's or Lucia's wardrobe used to be glued on
// after the wardrobe's build, one by one (a second each, then a watch): an outfit took 5 to 20 s, and pants glued onto
// a body built without any could leave the body showing through them (the game hides the body under clothes when it
// builds a look, not when a piece is added to one). The game's dressing builds from a list in a look inventory of its
// own, not from the wardrobe, so every piece goes in that list: the wardrobe's, the ones it won't hold, hair, colours,
// makeup. One build, about a second, the body hidden the game's way. A piece the build didn't take goes on by hand.
// live: the pieces that aren't in the wardrobe (remembered as Kerosene's, so a later change keeps them).
Composed composeStory(const Ped& sp, const std::vector<uint32_t>& items, const std::vector<uint32_t>& live) {
    Composed c;
    std::vector<uint32_t> list;
    for (uint32_t id : items)
        if (id && !isBody(id) && catalog(id) && std::find(list.begin(), list.end(), id) == list.end()) list.push_back(id);
    if (list.empty() || !alive(sp) || !metaped::canDress(nullptr)) return c;
    const double t0 = util::now();
    std::vector<metaped::Component> before, after;
    metaped::look(sp, &before, nullptr);
    std::vector<uint32_t> wasOn;
    for (const Piece& q : piecesOn(sp)) wasOn.push_back(q.item);
    clearStoryOutfit();  // the outfit the game holds would win over the list
    std::string why;
    if (!metaped::dress(sp, list, &why)) {
        util::log("wardrobe: one build for %s refused: %s", whoName(), why.c_str());
        return c;
    }
    c.built = true;
    g_dressAt = util::now();
    lookReplaced(sp);
    settle(sp, before, &after);
    std::vector<uint32_t> on;
    for (const Piece& q : piecesOn(sp)) on.push_back(q.item);
    std::vector<uint32_t>& mine = addedOn(sp);
    mine.clear();
    auto has = [](const std::vector<uint32_t>& v, uint32_t id) { return std::find(v.begin(), v.end(), id) != v.end(); };
    std::vector<uint32_t> hand;
    for (uint32_t id : list) {
        if (has(on, id)) c.taken.push_back(id);
        // By hand only what was showing before or isn't the wardrobe's: a wardrobe piece the build leaves out and that
        // wasn't on doesn't show on this body either way (trying cost 3 s of waiting for a change that never comes).
        else if (!has(live, id) && !has(wasOn, id)) c.skipped.push_back(id);
        else hand.push_back(id);
    }
    if (!hand.empty()) {
        // The build left pieces out: it may still be landing (#75: a late build drops what went on before it landed), so
        // it's given the time it can take before they go on, and they're checked once more after.
        while (util::now() - g_dressAt < kBuildLands && alive(sp)) WAIT(100);
        lookQuiet(sp, 20);
        for (int round = 0; round < 2 && !hand.empty(); ++round) {
            for (uint32_t id : hand)
                if (!has(c.byHand, id) && wearOnPed(sp, whoLabel(), id, itemName(id), true)) c.byHand.push_back(id);
            WAIT(600);
            std::vector<uint32_t> now, again;
            for (const Piece& q : piecesOn(sp)) now.push_back(q.item);
            for (uint32_t id : hand)
                if (!has(now, id)) again.push_back(id);
            for (uint32_t id : again) c.byHand.erase(std::remove(c.byHand.begin(), c.byHand.end(), id), c.byHand.end());
            hand = again;
        }
        c.missing = hand;
    }
    for (uint32_t id : live)
        if (std::find(c.missing.begin(), c.missing.end(), id) == c.missing.end() && std::find(mine.begin(), mine.end(), id) == mine.end()) mine.push_back(id);
    c.seconds = util::now() - t0;
    util::log("wardrobe: %s in one build: %zu pieces, %zu taken by the build, %zu put on by hand after it, %zu didn't go on, %zu wardrobe "
              "piece%s left out by the game, %.1f s", whoName(), list.size(), c.taken.size(), c.byHand.size(), c.missing.size(), c.skipped.size(),
              c.skipped.size() == 1 ? "" : "s", c.seconds);
    return c;
}
// A phone case (0.11.0): an inventory item that fits the phone's slot (851847C4), not the wardrobe's. It's found in the
// character's inventory the way the wardrobe is (by item and slot), added first when it isn't there, then equipped as a
// wardrobe piece is. The game shows it on the phone. Not checked in game yet: each step says what it did.
constexpr uint32_t kPhoneCaseSlot = 0x851847C4u;
bool findItem(int inv, uint32_t item, uint32_t slot, uint64_t out[2]) {
    alignas(16) uint64_t zero[4] = {}, g[4] = {};
    if (!vh::invoke<BOOL>(kGuidFromItem, inv, zero, item, slot, g)) return false;
    out[0] = g[0], out[1] = g[1];
    return g[0] || g[1];
}
void phoneCase(uint32_t id, std::string name) {
    jobs::post((i18n::tr("Changing the phone case") + "").c_str(), [id, name] {
        const Ped p = persPed();
        const std::string who = whoLabel();
        if (!alive(p)) return util::notify(i18n::tr("%s isn't here").c_str(), who.c_str());
        const int inv = inventoryOf(p);
        if (inv == -1) return util::notify("%s", i18n::tr("No inventory to put a phone case in").c_str());
        uint64_t g[2] = {};
        bool have = findItem(inv, id, kPhoneCaseSlot, g);
        if (!have) {
            std::string why;
            vspawn::giveItem(p, id, 1, &why);
            for (int i = 0; i < 20 && !have; ++i) {
                WAIT(i ? 100 : 0);
                have = findItem(inv, id, kPhoneCaseSlot, g);
            }
            util::log("wardrobe: phone case %08X for %s: given, %s", id, whoName(), have ? "in the inventory" : "never arrived");
        }
        if (!have) return util::notify(i18n::tr("%s: the game wouldn't add %s").c_str(), who.c_str(), name.c_str());
        const int r = equip(inv, g, true);
        util::log("wardrobe: phone case %08X on %s's phone: equip -> %d", id, whoName(), r);
        util::notify(i18n::tr(r ? "%s's phone: %s" : "%s: the game wouldn't put %s on the phone").c_str(), who.c_str(), name.c_str());
    });
}
void storyLiveOff(uint32_t item, uint32_t cat, std::string name) {
    const Ped p = storyPed();
    const std::string who = whoLabel();
    jobs::post((i18n::tr("Undressing") + " " + who).c_str(), [p, who, item, cat, name] { takeOffPed(p, who, item, cat, name); });
}

// Stay Undressed for NPCs, and dropping the state of peds that are gone: UI fiber, a few reads every half second.
void liveTick(double now) {
    if (now >= g_pedsClean) {
        g_pedsClean = now + 2.0;
        for (auto it = g_peds.begin(); it != g_peds.end();)
            it = !game::exists(it->second.ped) || game::modelOf(it->second.ped) != it->second.model ? g_peds.erase(it) : std::next(it);
    }
    const Ped me = game::me();
    if (me != g_lastMe) {  // a model change while a wardrobe page is open: show the new ped
        g_lastMe = me;
        g_gPed = Ped{};
        if (ui::isOpen() && g_liveMode == Live::Self) ui::refresh();
    }
    if (jobs::busy()) return;
    for (auto& [h, st] : g_peds) {
        if (!st.keep || now < st.keepNext) continue;
        st.keepNext = now + kKeepEvery;
        if (!alive(st.ped)) { st.keep = false; if (h == pedKey(g_npc)) g_liveKeep = false; continue; }
        std::vector<uint32_t> cats;
        if (!metaped::read(st.ped, &cats, nullptr)) continue;
        const metaped::StripResult r = metaped::plan(cats, false);
        if (r.requested.empty()) continue;
        if (now - st.keepWin > 60.0) st.keepWin = now, st.keepCount = 0;
        if (++st.keepCount > kKeepMaxPerMinute) {
            st.keep = false;
            if (h == pedKey(g_npc)) g_liveKeep = false;
            util::notify(i18n::tr("Stay Undressed off for %s: the game keeps putting them back").c_str(), pedLabel(st.ped).c_str());
            continue;
        }
        std::string why;
        const bool done = metaped::remove(st.ped, r.requested, &why);
        util::log("wardrobe: stay undressed (%s): %zu back [%s], %s", pedLabel(st.ped).c_str(), r.requested.size(), metaped::list(r.requested).c_str(),
                  done ? "taken off" : why.c_str());
    }
}
}  // namespace

int buildMenu() {
    int id = ui::create("Wardrobe", "wardrobe");
    int clothing = ui::create("Clothing", "wardrobe_clothing");
    int body = ui::create("Hair & Body", "wardrobe_body");
    g_catMenu = ui::create("Category", "wardrobe_category");
    g_wearingMenu = ui::create("Wearing Now", "wardrobe_wearing");
    g_outfitsMenu = ui::create("Outfits", "wardrobe_outfits");
    g_storySave = ui::create("Save Current As", "wardrobe_outfits_save");
    g_storyDelete = ui::create("Delete an Outfit", "wardrobe_outfits_delete");
    buildLiveMenus();
    const int shape = bodyshape::buildMenu();  // 0.10.0: Jason's and Lucia's body, face, fit and bounce

    ui::get(id).rebuild = [clothing, body, shape](ui::Menu& m) {
        // A model you became in Model Changer has no wardrobe: the same page, on its live look (0.10.0).
        const Ped me = game::me();
        if (game::exists(me) && game::basePed() != me) {  // you became another ped (Model Changer)
            g_liveMode = Live::Self;
            g_lastMe = me;
            liveRows(m);
            return;
        }
        g_liveMode = Live::Self;  // back from Character Looks (Live::Story): the live pages never keep aiming at the story ped
        reload();
        if (g_cOk) rememberOriginal();
        header(m);
        static const std::vector<std::string> kWho = {"Automatic", "Jason", "Lucia"};
        m.list("Character", &g_who, kWho, "Whose wardrobe: automatic is the story character you are (or were before a model change).",
               [] { ui::refresh(); })
            .val([] { return whoLabel(); })
            .noSave();
        m.link("Wearing Now", g_wearingMenu, i18n::tr("Everything the character has on in the wardrobe. Select an item to take it off."))
            .val([] { int n = 0; for (auto& o : g_c.items) n += o.worn && !isBody(o.item); return util::fmt("%d", n); });
        m.action(i18n::tr("Take Off Everything"), i18n::tr("Takes every piece of clothing and every accessory off "
                 "the character you control (Jason, Lucia or a model you became), underwear included; hair, face and "
                 "body stay, and a model with no body under its clothes only loses its accessories. The wardrobe "
                 "isn't changed: Put Clothes Back, a wardrobe change, a mission or a cutscene dresses them again."), [] { takeAll(); }).exp();
        m.toggle(i18n::tr("Stay Undressed"), &g_keep, i18n::tr("Keeps whoever you control undressed: clothes the "
                 "game puts back (a safe house or other interior, a respawn, some cutscenes) come off again within "
                 "half a second. Turning it on takes everything off now; it switches itself off when you put "
                 "something on, ask for the clothes back, or the game keeps fighting it."), [] { keepToggled(); }).exp()
            .noSave();  // never undresses anyone by itself at a game start (Remember Options)
        m.action(i18n::tr("Put Clothes Back"), i18n::tr("Jason or Lucia: dressed again where they stand, in what their wardrobe says they wear. "
                 "Another model: pick it again in Model Changer."), [] { putBack(); });
        m.link("Clothing", clothing, "Every top, jacket, pair of pants, shoes, hat, glasses, jewellery... Select any piece to put it on, owned or not.");
        m.link("Hair & Body", body, "Hairstyles, hair colour, facial hair, makeup, nails, tattoos, piercings, grills. Select any one to put it on.");
        // #40: the mission and cutscene outfits the game keeps as looks of Jason's and Lucia's own models (until 0.11.0
        // this page was only reachable as a model from Model Changer, which breaks the story; here it's the real one).
        m.link("Character Looks", g_liveLooks, i18n::tr("Every look the game has for the character's own model, each a whole outfit, the ones it only "
               "uses in missions and cutscenes included. Changes the real Jason or Lucia where they stand; Put Clothes Back or any "
               "wardrobe change dresses them from the wardrobe again. Save Current As keeps the look with the outfit."),
               [] { g_liveMode = Live::Story; })
            .val([] {
                static double at = 0;
                static int n = -1;
                if (util::now() - at > 1.0) at = util::now(), n = alive(persPed()) ? looks::count(persPed()) : -1;  // once a second at most
                return n < 0 ? std::string("-") : util::fmt("%d", n);
            })
            .exp()
            .markNew("0.11.0");
        m.link("Body Shape", shape, "Reshape the character you play: fat and muscle per body part, chest, hips, butt, body size, face shape, "
               "clothes fit and bounce. Jason and Lucia each keep their own.").exp();
        m.link("Outfits", g_outfitsMenu, "Save what you're wearing, change back, or go back to the original outfit.");
        m.action("Restore Story Outfit", "Put back the mission outfit that was on before the first wardrobe change (the prison jumpsuit, for example).",
                 [] { restoreStoryOutfit(); });
        m.toggle("Wardrobe Items Only", &g_ownedOnly, "On: list what the character owns. Off: the whole catalog. Selecting a piece adds it if needed, then puts it on or takes it off.",
                 [] {});
        m.toggle("Both Genders", &g_allGenders, "Also list men's and women's pieces for the other character (they may not fit). While it's on, "
                 "every tagged piece says (Men's) or (Women's) after its name.", [] { ui::refresh(); });
        m.toggle("Hover Preview", &g_hoverPreview, "Temporarily preview clothing and cosmetics on your character while scrolling through category lists. Restores on leave.",
                 [] { settingsm::save(); });
        m.info("Items Owned", "Clothing and cosmetic items in the character's wardrobe.",
               [] { return g_cOk ? util::fmt("%zu", g_c.items.size()) : std::string("-"); });
        m.info("Note", i18n::tr("A piece put on or taken off updates the wardrobe and changes the character where "
               "they stand, through the game's own dressing: nothing is respawned. A mission outfit that would hide "
               "the change is dropped (the first is kept for Restore Story Outfit). Take Off Everything leaves the "
               "wardrobe as it is."),
               [] { return std::string("EXP"); });
        m.info("Catalog", "Clothing and cosmetics the game sells, with names from its own text tables.",
               [] { return util::fmt("%d items", kItemCount); });
    };
    ui::get(clothing).rebuild = [](ui::Menu& m) {
        reload();
        header(m);
        addCategories(m, 0);
        m.link("Extra Pieces", g_extraMenu, i18n::tr("Pieces the game has outside its clothing catalog: from its kit tables and Jason's and Lucia's "
               "story outfit sets, and the phone cases. They go on the live look (phone cases on the phone)."), [] { g_extraStory = true; })
            .exp()
            .markNew("0.11.0");
    };
    ui::get(body).rebuild = [](ui::Menu& m) { reload(); header(m); addCategories(m, 1); };

    ui::get(g_catMenu).rebuild = [](ui::Menu& m) {
        g_catRowIds.clear();
        if (g_cat < 0 || g_cat >= kCatCount) return;
        reload();
        m.title = catTitle(g_cat, g_male == 1);
        m.action(util::fmt("Search in %s", i18n::tr(m.title).c_str()), "Filter by name or colour.", [] { search(ui::currentMenu()); });
        g_catRowIds.push_back(0);
        if (!m.filter.empty()) {
            m.action("Clear Search", "Show the whole category.", [] { ui::get(ui::currentMenu()).filter.clear(); ui::refresh(); });
            g_catRowIds.push_back(0);
        }
        const std::string f = util::lower(m.filter);
        std::vector<std::pair<uint32_t, uint32_t>> live = storyLivePieces();  // on the live look, not in the wardrobe (0.10.0)
        const std::vector<int>& indices = catItems(g_cat);
        m.items.reserve(indices.size() + 2);
        for (int i : indices) {
            const CatItem& c = kItems[i];
            uint32_t liveCat = 0;
            bool onLive = false;
            for (const auto& [it, ct] : live) if (it == c.id) onLive = true, liveCat = ct;
            const Owned* o = owned(c.id);
            // A piece of the other gender is listed only with Both Genders on, unless it's on the character: what's
            // worn can always be found and taken off.
            if (!fits(c) && !onLive && !(o && o->worn)) continue;
            if (onLive) {
                const std::string l = label(c) + genderTag(c, g_allGenders || !fits(c));
                if (!f.empty() && util::lower(l).find(f) == std::string::npos) continue;
                const uint32_t idv = c.id;
                g_catRowIds.push_back(idv);
                m.action(l, util::fmt(i18n::tr("Put on by Kerosene, not in the wardrobe (the game wouldn't add it). Select to take it off. Item 0x%08X.").c_str(), idv),
                         [idv, liveCat, l] {
                             ++g_hover.seq;
                             g_hover.pendingId = 0; g_hover.pendingAt = 0; g_hover.wantRestore = false;
                             if (g_hover.active) {
                                 if (g_hover.appliedId && g_hover.appliedId != idv && game::exists(g_hover.ped))
                                     metaped::removeItem(g_hover.ped, g_hover.appliedId, nullptr);
                                 g_hover.active = false; g_hover.appliedId = 0;
                                 g_hover.appliedCats.clear();
                                 g_hover.removedBaseline.clear(); g_hover.baselineWorn.clear();
                             }
                             storyLiveOff(idv, liveCat, l);
                         })
                    .val([] { return i18n::tr("Wearing"); });
                continue;
            }
            if (g_ownedOnly && !o) continue;
            std::string l = label(c) + genderTag(c, g_allGenders || !fits(c));
            if (!f.empty() && util::lower(l).find(f) == std::string::npos) continue;
            const uint32_t idv = c.id;
            const bool worn = o && o->worn;
            const bool has = o != nullptr;
            g_catRowIds.push_back(idv);
            m.action(l,
                     util::fmt("%s. Item 0x%08X.%s", worn ? "Wearing it now (select to take it off)" : has ? "Select to put it on"
                                                                                                          : "Not in the wardrobe yet: select to add it and put it on",
                               idv, c.gender == 1 ? " Men's." : c.gender == 2 ? " Women's." : "") + flagNote(c),
                     [idv, l, worn] {
                         ++g_hover.seq;
                         g_hover.pendingId = 0; g_hover.pendingAt = 0; g_hover.wantRestore = false;
                         if (g_hover.active) {
                             if (g_hover.appliedId && g_hover.appliedId != idv && game::exists(g_hover.ped))
                                 metaped::removeItem(g_hover.ped, g_hover.appliedId, nullptr);
                             g_hover.active = false; g_hover.appliedId = 0;
                             g_hover.appliedCats.clear();
                             g_hover.removedBaseline.clear(); g_hover.baselineWorn.clear();
                         }
                         setPiece(idv, l, !worn);
                     })
                .val([worn, has] { return i18n::tr(worn ? "Wearing" : has ? "Owned" : "Add"); });
        }
    };
    auto setupHover = [](int menuId, bool isStory) {
        ui::get(menuId).onFocus = [menuId, isStory](int sel) {
            const auto& ids = isStory ? g_catRowIds : g_liveCatRowIds;
            const uint32_t id = (sel >= 0 && size_t(sel) < ids.size()) ? ids[size_t(sel)] : 0;
            if (id == 0) {
                thumbs::clearHover();
            } else {
                const ui::Menu& m = ui::get(menuId);
                const std::string lbl = (sel >= 0 && size_t(sel) < m.items.size()) ? m.items[size_t(sel)].label : std::string();
                thumbs::setHoveredClothing(id, lbl, m.title);
            }
            if (!g_hoverPreview || id == 0) {
                ++g_hover.seq;
                g_hover.pendingId = 0;
                g_hover.pendingAt = 0;
                if (g_hover.active) g_hover.wantRestore = true;
                return;
            }
            if (g_hover.active && g_hover.appliedId == id) {
                g_hover.pendingId = 0;
                g_hover.pendingAt = 0;
                g_hover.wantRestore = false;
                return;
            }
            ++g_hover.seq;
            g_hover.pendingId = id;
            g_hover.pendingStory = isStory;
            g_hover.pendingPed = isStory ? storyPed() : liveTarget();
            g_hover.pendingAt = util::now() + 0.25;
            g_hover.wantRestore = false;
        };
        ui::get(menuId).onLeave = [] {
            thumbs::clearHover();
            ++g_hover.seq;
            g_hover.pendingId = 0;
            g_hover.pendingAt = 0;
            if (g_hover.active) g_hover.wantRestore = true;
        };
    };
    setupHover(g_catMenu, true);
    setupHover(g_liveCat, false);

    ui::get(g_wearingMenu).rebuild = [](ui::Menu& m) {
        reload();
        header(m);
        for (const auto& [item, cat] : storyLivePieces()) {  // on the live look, not in the wardrobe (0.10.0)
            const std::string l = itemName(item);  // a catalog piece or an extra piece (0.11.0)
            const uint32_t it = item, ct = cat;
            m.action(l, util::fmt(i18n::tr("Put on by Kerosene, not in the wardrobe (the game wouldn't add it). Select to take it off. Item 0x%08X.").c_str(), item),
                     [it, ct, l] { storyLiveOff(it, ct, l); })
                .val([] { return i18n::tr("Put On"); });
        }
        for (const Owned& o : g_c.items) {
            if (!o.worn || isBody(o.item)) continue;  // the body isn't a piece you can take off
            const CatItem* c = catalog(o.item);
            if (!c) continue;
            std::string l = label(*c);
            const uint32_t idv = o.item;
            m.action(l, util::fmt("%s. Select to take it off. Item 0x%08X.", catTitle(c->cat, g_male == 1).c_str(), idv), [idv, l] { setPiece(idv, l, false); })
                .val([c] { return catTitle(c->cat, g_male == 1); });
        }
    };

    // Jason's / Lucia's outfits, then the saved outfits of every other model (you become that model in it), on one short
    // page: saving is on its own page. (0.10.0: the other models' outfits were listed below ten rows, under the save rows,
    // where nobody saw them.)
    ui::get(g_outfitsMenu).rebuild = [](ui::Menu& m) {
        reload();
        header(m);
        util::Ini ini;
        ini.load(outfitsPath());
        if (migrateOutfits(ini)) saveOutfits(ini);
        const std::string who = whoMale() ? "jason" : "lucia";
        const std::string orig = ini.get(who + "_original");
        m.action("Original Outfit", "What the character wore when you first opened the Wardrobe.", [orig] {
            if (orig.empty()) return util::notify("No original outfit saved yet");
            applyList(orig, "the original outfit");
        });
        // The saved ones only (15 slots and more would push everything else off the page): every slot, the empty ones
        // too, is on Save Current As....
        const int mine = slotCount(ini, who);
        int saved = 0;
        for (int s = 1; s <= mine; ++s) {
            const std::string key = util::fmt("%s_%d", who.c_str(), s), cur = ini.get(key);
            if (cur.empty()) continue;
            ++saved;
            m.action(util::fmt("Wear Outfit %d", s), "Change into this saved outfit.", [cur, s] { applyList(cur, util::fmt("outfit %d", s)); })
                .val([cur] { return i18n::tr(storyHasExact(cur) ? "saved 1:1" : "saved"); });
        }
        if (!saved)
            m.info("No Saved Outfits", "Save what the character wears with Save Current As... below: every piece, 1:1.",
                   [mine] { return util::fmt("0 / %d", mine); });
        for (int n = 1, slots = slotCount(ini, "slots"); n <= slots; ++n) {
            const Slot sl = readSlot(ini, n);
            if (sl.empty()) continue;
            const uint64_t model = sl.model;
            const Outfit o = sl.o;
            const std::string label = slotWho(sl), what = util::fmt(i18n::tr("outfit %d").c_str(), n);
            m.action(util::fmt(i18n::tr("%s: Outfit %d").c_str(), label.c_str(), n),
                     slotSummary(sl) + ". " + util::fmt(i18n::tr("You become %s, in this outfit.").c_str(), label.c_str()), [model, o, what, label] {
                         std::string why;
                         if (!metaped::canWear(&why)) return util::notify(i18n::tr("Clothing for peds: %s").c_str(), why.c_str());
                         keepOff("you changed into an outfit");
                         jobs::post((i18n::tr("Changing model to") + " " + label).c_str(), [model, o, what] { becomeIn(model, o, what); });
                     })
                .exp();
        }
        m.link("Save Current As...", g_storySave, i18n::tr("Save what the character is wearing, every piece 1:1 (a look from Wear Their Look too), in one of its outfit slots."));
        m.link("Delete an Outfit...", g_storyDelete, i18n::tr("Empty one of the character's outfit slots."));
        addSlotsRow(m, who);
    };
    ui::get(g_storySave).rebuild = [](ui::Menu& m) {
        reload();
        header(m);
        util::Ini ini;
        ini.load(outfitsPath());
        const std::string who = whoMale() ? "jason" : "lucia";
        const int mine = slotCount(ini, who);
        for (int s = 1; s <= mine; ++s) {
            const std::string key = util::fmt("%s_%d", who.c_str(), s), cur = ini.get(key);
            m.action(util::fmt("Save Current As Outfit %d", s), "Remember everything the character is wearing now.", [key, s] {
                if (!reload()) return util::notify("Wardrobe unavailable");
                const std::string list = storySaveList();
                util::Ini in2;
                in2.load(outfitsPath());
                in2.set(key, list);
                saveOutfits(in2);
                util::log("wardrobe: %s saved as outfit %d: %s", whoName(), s, list.c_str());
                util::notify("Saved outfit %d", s);
                ui::refresh();
            }).val([cur] { return i18n::tr(cur.empty() ? "empty" : storyHasExact(cur) ? "saved 1:1" : "saved"); });
        }
        addSlotsRow(m, who);
    };
    ui::get(g_storyDelete).rebuild = [](ui::Menu& m) {
        reload();
        header(m);
        util::Ini ini;
        ini.load(outfitsPath());
        const std::string who = whoMale() ? "jason" : "lucia";
        int listed = 0;
        for (int s = 1, mine = slotCount(ini, who); s <= mine; ++s) {
            const std::string key = util::fmt("%s_%d", who.c_str(), s);
            if (ini.get(key).empty()) continue;
            ++listed;
            m.action(util::fmt(i18n::tr("Delete Outfit %d").c_str(), s), i18n::tr("Empty this slot."), [key, s] {
                util::Ini in2;
                in2.load(outfitsPath());
                in2.set(key, "");
                saveOutfits(in2);
                util::notify(i18n::tr("Outfit %d deleted").c_str(), s);
                ui::refresh();
            });
        }
        if (!listed) m.info("Outfits", "No saved outfits.", [] { return std::string("0"); });
    };
    return id;
}

// Stay Undressed: UI fiber, no waiting. A look is a few pointer reads under SEH; a removal is only made when clothes are
// really on the character, and never while a wardrobe job is running.
namespace {
void removePreviewPiece(const Ped& p, uint32_t id, const std::vector<uint32_t>& cats) {
    if (!id || !alive(p)) return;
    metaped::removeItem(p, id, nullptr);
    WAIT(50);
    // DirectEquipItem can attach across frames; remove any categories `id` still occupies.
    for (int pass = 0; pass < 2; ++pass) {
        std::vector<uint32_t> stillCats;
        std::vector<metaped::Worn> cur;
        if (metaped::worn(p, &cur, nullptr)) {
            for (const metaped::Worn& w : cur) {
                if (w.item == id && std::find(stillCats.begin(), stillCats.end(), w.cat) == stillCats.end())
                    stillCats.push_back(w.cat);
            }
        }
        if (stillCats.empty() && pass == 0) stillCats = cats;
        if (stillCats.empty()) break;
        metaped::remove(p, stillCats, nullptr);
        WAIT(50);
    }
}

void restoreHoverJob() {
    if (!g_hover.active) return;
    const Ped p = g_hover.ped;
    const uint32_t prevId = g_hover.appliedId;
    const std::vector<uint32_t> prevCats = g_hover.appliedCats;
    const bool isStory = g_hover.isStory;
    const std::vector<metaped::Worn> restoreItems = g_hover.removedBaseline;
    g_hover.active = false;
    g_hover.appliedId = 0;
    g_hover.appliedCats.clear();
    g_hover.removedBaseline.clear();
    g_hover.baselineWorn.clear();
    if (!alive(p)) return;
    jobs::post("Restoring preview", [p, prevId, prevCats, isStory, restoreItems] {
        if (!alive(p)) return;
        if (prevId) removePreviewPiece(p, prevId, prevCats);
        bool stillOn = false;
        if (prevId) {
            std::vector<metaped::Worn> cur;
            if (metaped::worn(p, &cur, nullptr))
                for (const metaped::Worn& w : cur)
                    if (w.item == prevId) { stillOn = true; break; }
        }
        bool needStoryDress = isStory && (!restoreItems.empty() || stillOn);
        std::vector<metaped::PieceKey> keys;
        for (const metaped::Worn& w : restoreItems) {
            if (w.keyAt >= 0) keys.push_back(allLods(w.key));
            else if (isStory) needStoryDress = true;
        }
        if (needStoryDress) {
            const uint32_t outfit = storyOutfit();
            if (outfit) {
                std::vector<metaped::Component> before, after;
                metaped::look(p, &before, nullptr);
                if (metaped::dress(p, {outfit}, nullptr)) settle(p, before, &after);
            } else {
                std::vector<uint32_t> pieces;
                for (const Owned& o : g_c.items)
                    if (o.worn && !isBody(o.item)) pieces.push_back(o.item);
                std::vector<uint32_t> live;
                for (const auto& [lit, lcat] : storyLivePieces()) live.push_back(lit);
                for (uint32_t lit : live)
                    if (std::find(pieces.begin(), pieces.end(), lit) == pieces.end()) pieces.push_back(lit);
                if (!pieces.empty()) {
                    std::vector<metaped::Component> before, after;
                    metaped::look(p, &before, nullptr);
                    if (metaped::dress(p, pieces, nullptr)) settle(p, before, &after);
                }
            }
        } else if (!keys.empty()) {
            loadAll(keys, 1.5, p, nullptr);
            for (const metaped::PieceKey& k : keys) {
                if (!alive(p)) break;
                metaped::wearPiece(p, k);
            }
        } else if (!isStory && !restoreItems.empty()) {
            const PedState& st = stateOf(p);
            if (st.originalLook >= 0 && looks::count(p) > 0) looks::wear(p, st.originalLook, nullptr);
        }
        bodyshape::invalidate();
    });
}

void applyHoverJob(Ped p, uint32_t id, bool isStory, uint64_t seq) {
    jobs::post("Previewing item", [p, id, isStory, seq] {
        if (g_hover.seq != seq || g_hover.wantRestore) return;
        if (!alive(p) || !metaped::canWear(nullptr)) return;
        metaped::PieceKey k;
        if (!metaped::pieceKey(p, id, &k, nullptr)) {
            if (g_hover.active) g_hover.wantRestore = true;
            return;
        }
        const metaped::PieceKey key = allLods(k);
        if (!loadAll({key}, 1.5, p, nullptr)[0]) {
            if (g_hover.active) g_hover.wantRestore = true;
            return;
        }
        if (g_hover.seq != seq || g_hover.wantRestore || !alive(p)) return;

        if (!g_hover.active || g_hover.ped != p || g_hover.model != game::modelOf(p)) {
            if (!isStory) snapshot(p);  // keep true pre-preview outfit for Put Clothes Back on live peds
            g_hover.baselineWorn.clear();
            metaped::worn(p, &g_hover.baselineWorn, nullptr);
            g_hover.removedBaseline.clear();
            g_hover.appliedId = 0;
            g_hover.appliedCats.clear();
            g_hover.ped = p;
            g_hover.model = game::modelOf(p);
            g_hover.isStory = isStory;
            g_hover.active = true;
        }
        if (g_hover.appliedId && g_hover.appliedId != id)
            removePreviewPiece(p, g_hover.appliedId, g_hover.appliedCats);

        if (g_hover.seq != seq || g_hover.wantRestore || !alive(p)) {
            g_hover.wantRestore = true;
            return;
        }

        const std::vector<uint32_t> off = coveredBy(p, id, isStory || storyPedNow(p));
        if (!off.empty()) {
            for (const metaped::Worn& bw : g_hover.baselineWorn) {
                if (!bw.item || std::find(off.begin(), off.end(), bw.cat) == off.end()) continue;
                bool already = false;
                for (const metaped::Worn& rb : g_hover.removedBaseline)
                    if (rb.item == bw.item && rb.cat == bw.cat) { already = true; break; }
                if (!already) g_hover.removedBaseline.push_back(bw);
            }
            metaped::remove(p, off, nullptr);
            WAIT(50);
        }
        if (g_hover.seq != seq || g_hover.wantRestore || !alive(p)) {
            g_hover.wantRestore = true;
            return;
        }
        if (metaped::wearPiece(p, key)) {
            g_hover.appliedId = id;
            g_hover.appliedCats = off;
            // Wait briefly for DirectEquipItem to attach so we record every category it landed in.
            for (int w = 0; w < 8; ++w) {
                WAIT(50);
                if (!alive(p)) break;
                std::vector<metaped::Worn> nowWorn;
                bool found = false;
                if (metaped::worn(p, &nowWorn, nullptr)) {
                    for (const metaped::Worn& nw : nowWorn) {
                        if (nw.item == id) {
                            found = true;
                            if (std::find(g_hover.appliedCats.begin(), g_hover.appliedCats.end(), nw.cat) == g_hover.appliedCats.end())
                                g_hover.appliedCats.push_back(nw.cat);
                        }
                    }
                }
                if (found || g_hover.seq != seq || g_hover.wantRestore) break;
            }
            if (g_hover.seq != seq || g_hover.wantRestore) g_hover.wantRestore = true;
            else thumbs::onClothingApplied(p, id);
            bodyshape::invalidate();
        }
    });
}

void hoverTick(double now) {
    if (g_hover.active) {
        const int cur = ui::currentMenu();
        const Ped target = g_hover.isStory ? storyPed() : liveTarget();
        if (!ui::isOpen() || (cur != g_catMenu && cur != g_liveCat) || target != g_hover.ped) {
            ++g_hover.seq;
            g_hover.pendingId = 0;
            g_hover.pendingAt = 0;
            g_hover.wantRestore = true;
        }
    }
    if (jobs::busy()) return;
    if (g_hover.wantRestore) {
        g_hover.wantRestore = false;
        restoreHoverJob();
        return;
    }
    if (g_hover.pendingId && now >= g_hover.pendingAt) {
        const uint32_t id = g_hover.pendingId;
        const Ped p = g_hover.pendingPed;
        const bool isStory = g_hover.pendingStory;
        const uint64_t seq = g_hover.seq;
        g_hover.pendingId = 0;
        g_hover.pendingAt = 0;
        if (g_hoverPreview && alive(p)) applyHoverJob(p, id, isStory, seq);
    }
}
}  // namespace

bool& hoverPreviewEnabled() { return g_hoverPreview; }

void tick(double now) {
    liveTick(now);
    hoverTick(now);
    if (!g_keep || now < g_keepNext) return;
    g_keepNext = now + kKeepEvery;
    if (jobs::busy()) return;
    const Ped me = game::me();
    if (!game::exists(me)) return;
    std::vector<uint32_t> cats;
    if (!metaped::read(me, &cats, nullptr)) {  // mid-rebuild, loading, or no look to read: try again next time
        std::string why;
        if (!metaped::supported(&why)) keepOff("the game's clothing code switched off");
        return;
    }
    if (me != g_keepPed) {  // a new body (interior, respawn, model change): is it a story character?
        g_keepPed = me;
        const std::string who = controlledName(me);
        g_keepStory = who == "Jason" || who == "Lucia";
    }
    const metaped::StripResult r = metaped::plan(cats, g_keepStory);
    if (r.requested.empty()) return;
    if (now - g_keepWin > 60.0) g_keepWin = now, g_keepCount = 0;
    if (++g_keepCount > kKeepMaxPerMinute) return keepOff("the game keeps putting them back");
    std::string why;
    const bool ok = metaped::remove(me, r.requested, &why);
    util::log("wardrobe: stay undressed: %zu back [%s], %s%s%s", r.requested.size(), metaped::list(r.requested).c_str(), ok ? "taken off" : "failed",
              ok ? "" : ": ", ok ? "" : why.c_str());
}

// Wear Their Look's way back: what the wardrobe of the lead you are says they wear (items; none when you aren't one).
std::vector<uint32_t> wornItems() {
    std::vector<uint32_t> v;
    const std::string who = controlledName(game::me());
    if (who != "Jason" && who != "Lucia") return v;
    const int keepWho = g_who;
    g_who = who == "Jason" ? 1 : 2;
    if (reload())
        for (const Owned& o : g_c.items)
            if (o.worn && !isBody(o.item)) v.push_back(o.item);
    g_who = keepWho;
    return v;
}
uint32_t heldOutfit() {
    const std::string who = controlledName(game::me());
    if (who != "Jason" && who != "Lucia") return 0;
    const int keepWho = g_who;
    g_who = who == "Jason" ? 1 : 2;
    const uint32_t h = storyOutfit();
    g_who = keepWho;
    return h;
}
// The outfit the game holds for the lead you are (a mission outfit, or one it composed while they wore a look) cleared,
// kept for Restore Story Outfit, so the game's next dressing is the wardrobe.
void stayUndressedOff(const char* why) { keepOff(why); }
void recordHeld(bool on) { g_noRecord += on ? -1 : 1; if (g_noRecord < 0) g_noRecord = 0; }
void clearHeldOutfit() {
    const std::string who = controlledName(game::me());
    if (who != "Jason" && who != "Lucia") return;
    const int keepWho = g_who;
    g_who = who == "Jason" ? 1 : 2;
    clearStoryOutfit();
    g_who = keepWho;
}
bool dressFromWardrobe(bool keepStory) {
    const std::string who = controlledName(game::me());
    if (who != "Jason" && who != "Lucia") return false;
    const int keepWho = g_who;
    g_who = who == "Jason" ? 1 : 2;
    const Look look = finishLook(keepStory, {}, {});
    g_who = keepWho;
    return look == Look::Live || look == Look::Respawned;
}
int pedClothingMenu() {
    static int id = -1;  // made on first use: Peds and the NPC Inspector link here, and Peds is built before the Wardrobe
    if (id < 0) id = ui::create("Clothing", "wardrobe_ped");
    return id;
}
void pedClothingFor(const Ped& p, const std::string&) {
    g_liveMode = Live::Npc;
    g_npc = p;
    if (g_liveCat >= 0) ui::get(g_liveCat).filter.clear();
}
// Saved Character Looks (Peds, 0.10.1): a starred look on a ped you spawned, or on you as that model.
void wearCharacterLook(const Ped& p, int index) { lookOnPed(p, pedLabel(p), index, false); }
void becomeInLook(uint64_t model, int index) {
    const std::string label = models::prettyName(peds::nameOf(model));
    if (!game::modelIsPed(model)) return util::notify("%s is not a ped model in this game build", label.c_str());
    keepOff("you became a saved look");
    if (!game::setPlayerModel(model)) return util::notify("The game didn't switch to %s (ViceHook.log)", label.c_str());
    for (int i = 0; i < 20 && !alive(game::me()); ++i) WAIT(100);
    const Ped me = game::me();
    if (animals::controlling()) animals::becameAnimal(me);
    lookOnPed(me, pedLabel(me), index, false);
}
// Simulator and lab: the pages' jobs, on the ped given (the NPC side).
void testPedWear(const Ped& p, uint32_t id) {
    pedClothingFor(p, "");
    const CatItem* c = catalog(id);
    livePut(id, c ? label(*c) : util::fmt("%08X", id));
}
void testPedTakeOff(const Ped& p, uint32_t id) {
    pedClothingFor(p, "");
    uint32_t cat = 0;
    for (const Piece& q : piecesOn(p)) if (q.item == id) cat = q.cat;
    liveOff(id, cat, pieceName(id, cat));
}
void testPedStrip(const Ped& p) { pedClothingFor(p, ""); const std::string who = pedLabel(p); jobs::post("Taking clothes off", [p, who] { stripPed(p, who); }); }
void testPedLook(const Ped& p, int index) {
    pedClothingFor(p, "");
    const std::string who = pedLabel(p);
    stateOf(p).keep = g_liveKeep = false;
    jobs::post("Dressing", [p, who, index] { lookOnPed(p, who, index, false); });
}
int testPedLastLook(const Ped& p) { return lastLook(p); }
std::string testStoryOutfit() { reload(); return storySaveList(); }
int testSlotCount(const std::string& which) { return slotCount(which); }
void testAddSlots(const std::string& which) { addSlots(which); }  // what Save Current As writes (0.11.0: 1:1)
void testApplyStoryList(const std::string& list) { applyList(list, "the test outfit"); }
void testRestoreStoryOutfit() { restoreStoryOutfit(); }
void testPedRestore(const Ped& p) { pedClothingFor(p, ""); const std::string who = pedLabel(p); jobs::post("Putting clothes back", [p, who] { restorePed(p, who); }); }
void testPedKeep(const Ped& p, bool on) {
    pedClothingFor(p, "");
    stateOf(p).keep = g_liveKeep = on;
    if (on) { const std::string who = pedLabel(p); jobs::post("Taking clothes off", [p, who] { stripPed(p, who); }); }
}
bool testPedSaveOutfit(const Ped& p, int slot) { return saveOutfit(p, slot, nullptr); }
void testPedWearOutfit(const Ped& p, int slot) {
    pedClothingFor(p, "");
    wearSlot(slot);  // the page's own path: dressed, or swapped for the slot's model
}
void testSelfWearOutfit(int slot) {
    g_liveMode = Live::Self;
    wearSlot(slot);  // as from the Wardrobe while you're a model
}
std::string testPedOutfitValue(const Ped& p, int slot) {
    util::Ini ini;
    ini.load(outfitsPath());
    (void)p;
    return ini.get(slotKey(slot));
}
void testDressLikeMe(const Ped& p) {
    const Ped me = game::me();
    const Outfit o = capture(me, game::modelOf(me) == game::modelOf(p));
    const std::string who = pedLabel(p);
    jobs::post("Dressing", [p, who, o] { dressPedIn(p, who, o, "your clothes"); });
}
int testPedState(const Ped& p, int what) {  // 0 saved pieces, 1 added pieces, 2 states kept
    if (what == 2) return int(g_peds.size());
    auto it = g_peds.find(pedKey(p));
    if (it == g_peds.end()) return -1;
    return what == 0 ? (it->second.snapped ? int(it->second.original.size()) : -1) : int(it->second.added.size());
}

// ---- Saved NPCs (Model Changer > Saved NPCs, 0.10.1) ----------------------------------------------------------------------
// woxa99's idea (pull request #20: twenty slots that save a nearby NPC and spawn it again in the same outfit), built on
// the outfit code above instead of the pull request's own: it kept one outfit hash per NPC (read through an unnamed
// native) and asked the game's outfit task for it again, so an NPC wearing a mix of pieces, which has no such hash,
// came back in its model's default clothes. Here the outfit is every piece by its key, as Wardrobe > Outfits saves it.
// Kerosene\saved_npcs.ini: "npc.N = <model name>|<outfit>" (encode()); nothing after the bar when the ped's clothes
// couldn't be saved piece by piece: it comes back in its model's own look.
namespace {
std::wstring savedNpcsPath() { return util::dataDir() + L"saved_npcs.ini"; }
struct SavedNpc {
    uint64_t model = 0;
    Outfit o;
};
// ---- which look a ped wears (models with looks: the prison's m_int_prolo_f_00 has 72) --------------------------------
// The game doesn't say which look a ped wears, and its clothes have no keys of their own, so a look can only be told by
// its pieces. Each look's pieces are learned once per model, on a hidden ped (learnLooks), and kept in
// Kerosene\look_items.ini ("<model key>.<look> = item,item,..."), so only the first save of a model waits; then the look
// holding all of a ped's pieces is chosen, or the closest one (bestLook). Looks are only ever tried on that hidden ped,
// never on a ped you see or on you. In game, 2026-12-09: trying looks on the spawned ped (and on you, for Become Them)
// one by one at a second each, 17 at a time, was slow and visible, and found nothing.
std::set<uint64_t> g_looksLearned;  // models whose loaded looks were learned this session (look_items.ini holds the rest)
bool g_lookFileRead = false;
std::wstring lookItemsPath() { return util::dataDir() + L"look_items.ini"; }
std::vector<uint32_t> itemsOn(const Ped& p) {
    std::vector<uint32_t> v;
    for (const Piece& q : piecesOn(p)) v.push_back(q.item);
    return itemSet(v);
}
void readLookFile() {
    if (g_lookFileRead) return;
    g_lookFileRead = true;
    util::Ini ini;
    ini.load(lookItemsPath());
    for (const auto& [k, v] : ini.kv) {
        const size_t dot = k.find('.');
        if (dot == std::string::npos) continue;
        const uint64_t model = strtoull(k.substr(0, dot).c_str(), nullptr, 16);
        const int look = atoi(k.c_str() + dot + 1);
        std::vector<uint32_t> items;
        for (const std::string& h : util::split(v, ','))
            if (const uint32_t it = uint32_t(strtoul(util::trim(h).c_str(), nullptr, 16))) items.push_back(it);
        if (model && look >= 0 && !items.empty()) g_lookItems[model][look] = itemSet(items);
    }
}
void writeLookFile(uint64_t model) {
    util::Ini ini;
    ini.load(lookItemsPath());
    for (const auto& [look, items] : g_lookItems[model]) {
        std::string v;
        for (uint32_t it : items) v += (v.empty() ? "" : ",") + util::fmt("%08X", it);
        ini.set(util::fmt("%016llX.%d", (unsigned long long)model, look), v);
    }
    ini.save(lookItemsPath(), "# Kerosene: the pieces of each look of a model (Model Changer > Saved NPCs learns them once): <model key>.<look> = items\n");
}
// The look of `model` whose pieces hold all of `loose`; else the one sharing the most of them (*exact false), at least
// half. -1: none.
int bestLook(uint64_t model, const std::vector<uint32_t>& loose, bool* exact, int* shared) {
    *exact = false;
    *shared = 0;
    const auto m = g_lookItems.find(model);
    if (m == g_lookItems.end() || loose.empty()) return -1;
    const std::vector<uint32_t> want = itemSet(loose);
    int best = -1;
    size_t bestCommon = 0, bestExtra = SIZE_MAX;
    for (const auto& [look, have] : m->second) {
        size_t common = 0;
        for (uint32_t x : want) common += std::binary_search(have.begin(), have.end(), x) ? 1 : 0;
        const size_t extra = have.size() - common;
        if (common > bestCommon || (common == bestCommon && common && extra < bestExtra)) best = look, bestCommon = common, bestExtra = extra;
    }
    if (best < 0 || bestCommon * 2 < want.size()) return -1;
    *exact = bestCommon == want.size();
    *shared = int(bestCommon);
    return best;
}
// Worker fiber: the pieces of each look of the model whose files are in (a ped near you wears one of them), learned on
// a hidden ped of the model: invisible (the game's async create makes it so), without collision, frozen, 25 m under
// you, deleted again. Each look takes a few frames: it goes on at once when its files are in.
void learnLooks(const Ped& like) {
    const uint64_t model = game::modelOf(like);
    if (g_looksLearned.count(model)) return;
    std::vector<int> todo;
    std::string why;
    if (!looks::loaded(like, &todo, &why)) { util::log("saved npc: the looks of %s can't be read: %s", pedLabel(like).c_str(), why.c_str()); return; }
    auto& known = g_lookItems[model];
    todo.erase(std::remove_if(todo.begin(), todo.end(), [&](int i) { return known.count(i) > 0; }), todo.end());
    g_looksLearned.insert(model);
    if (todo.empty()) return;
    const Ped me = game::me();
    Vector3 pos = game::coords(me);
    game::loadModel(model, 6000);
    Ped h;
    const bool ok = game::createHelperPed(model, pos, game::heading(me), &h);
    game::releaseModel(model);
    if (!ok || !game::exists(h)) { util::log("saved npc: no ped of %s could be made to learn its looks", pedLabel(like).c_str()); return; }
    ENTITY::SET_ENTITY_AS_MISSION_ENTITY(h, TRUE, TRUE);
    ENTITY::SET_ENTITY_VISIBLE(h, FALSE);
    ENTITY::SET_ENTITY_COLLISION(h, FALSE, FALSE, FALSE);
    ENTITY::SET_ENTITY_INVINCIBLE(h, TRUE);
    pos.z -= 25.f;
    game::teleport(h, pos);
    ENTITY::FREEZE_ENTITY_POSITION(h, TRUE);
    const double t0 = util::now();
    std::vector<uint32_t> prev = itemsOn(h);
    int learned = 0;
    for (int i : todo) {
        if (!game::exists(h) || util::now() - t0 > 30.0) break;
        std::string w;
        if (looks::wear(h, i, &w) != looks::Result::Done) continue;
        ENTITY::SET_ENTITY_VISIBLE(h, FALSE);
        // the look lands a frame or two later: wait for the pieces to change (at most 0.5 s: two looks can be alike)
        std::vector<uint32_t> now = prev;
        for (const double until = util::now() + 0.5; now == prev && util::now() < until;) { WAIT(0); now = itemsOn(h); }
        if (now == prev) continue;  // nothing changed in time: not recorded, rather than filed with the last look's pieces
        WAIT(50);
        now = itemsOn(h);
        if (!now.empty()) known[i] = now, ++learned;
        prev = now;
    }
    Ped gone = h;
    game::deleteEntity(gone);
    writeLookFile(model);
    util::log("saved npc: learned %d of %zu loaded looks of %s in %.1f s", learned, todo.size(), pedLabel(like).c_str(), util::now() - t0);
}

SavedNpc readSavedNpc(int slot) {
    SavedNpc s;
    util::Ini ini;
    ini.load(savedNpcsPath());
    const std::string v = ini.get(util::fmt("npc.%d", slot));
    const size_t bar = v.find('|');
    const std::string id = util::trim(bar == std::string::npos ? v : v.substr(0, bar));
    s.model = id.empty() ? 0 : modelOfId(id);
    if (s.model && bar != std::string::npos) s.o = decode(v.substr(bar + 1));
    return s;
}
}  // namespace

// What p wears, as an outfit that can be put on another ped of its model (Saved NPCs, Copy Nearest NPC). Clothes with no
// key of their own (a model with looks) only come back as the look they belong to: which one, from the pieces
// (learnLooks, bestLook). The first time for a model its looks are learned, once. exact/shared: how well the look fits.
static Outfit npcOutfit(const Ped& p, const char* tag, bool* exactOut, int* sharedOut) {
    Outfit o = capture(p);
    bool exact = false;
    int shared = 0;
    if (o.look < 0 && !o.kept.empty() && looks::count(p) > 0) {
        const size_t pieces = itemSet(o.kept).size();
        readLookFile();
        const uint64_t model = game::modelOf(p);
        int look = bestLook(model, o.kept, &exact, &shared);
        if (!exact && !g_looksLearned.count(model)) {
            util::notify(i18n::tr("%s: learning its model's looks (once, a few seconds)...").c_str(), pedLabel(p).c_str());
            learnLooks(p);
            look = bestLook(model, o.kept, &exact, &shared);
        }
        if (look >= 0 && alive(p)) {
            if (exact) {
                o = capture(p);  // knows the look now: what of it was taken off, and the keyed pieces on top
                if (o.look < 0) o.look = look;
            } else {
                o.look = look;   // the closest look: the pieces it doesn't have can't be put back
                o.kept.clear();
            }
            util::log("%s: %s wears %s look %d (%d of %zu pieces)", tag, pedLabel(p).c_str(), exact ? "" : "about", look, shared, pieces);
        }
    }
    if (exactOut) *exactOut = exact;
    if (sharedOut) *sharedOut = shared;
    return o;
}

bool saveNpc(const Ped& p, int slot, std::string* what) {
    std::string w;
    if (!what) what = &w;
    if (slot < 1 || slot > savedNpcSlots()) { *what = "No such slot"; return false; }
    if (!alive(p)) { *what = i18n::tr("That ped is gone"); return false; }
    bool exact = false;
    int shared = 0;
    const std::string tag = util::fmt("saved npc %d", slot);
    {
        std::string items;
        for (const Piece& q : piecesOn(p)) items += util::fmt(" %08X", q.item);
        util::log("%s: ped %llX:%llX wears%s", tag.c_str(), (unsigned long long)p.a, (unsigned long long)p.b, items.c_str());
    }
    Outfit o = npcOutfit(p, tag.c_str(), &exact, &shared);
    o.exact = everyPiece(p);  // 0.11.0: every piece, put back 1:1 after the look and keys
    util::log("%s: 1:1: %s", tag.c_str(), pieceList(o.exact).c_str());
    util::Ini ini;
    ini.load(savedNpcsPath());
    ini.set(util::fmt("npc.%d", slot), modelId(p) + "|" + encode(o));
    if (!ini.save(savedNpcsPath(), "# Kerosene saved NPCs (Model Changer > Saved NPCs): npc.N = model|outfit, the outfit written as in outfits.ini\n")) {
        *what = i18n::tr("Couldn't write saved_npcs.ini");
        return false;
    }
    util::log("saved npc %d: %s (%s): look %d, %zu pieces, %zu look pieces off, %zu that can't be saved", slot, pedLabel(p).c_str(),
              modelId(p).c_str(), o.look, o.keys.size(), o.minus.size(), o.kept.size());
    if (o.empty()) *what = util::fmt(i18n::tr("%s, in its own look (its clothes can't be saved piece by piece)").c_str(), pedLabel(p).c_str());
    else if (o.look >= 0 && !exact && shared) *what = util::fmt(i18n::tr("%s in look %d, the closest of its looks").c_str(), pedLabel(p).c_str(), o.look);
    else if (o.look >= 0) *what = util::fmt(i18n::tr("%s in look %d").c_str(), pedLabel(p).c_str(), o.look);
    else *what = util::fmt(i18n::tr("%s with %d pieces").c_str(), pedLabel(p).c_str(), o.pieces());
    return true;
}
uint64_t savedNpcModel(int slot) { return readSavedNpc(slot).model; }
int g_npcSlots = 0;  // read once (the Peds page shows it every frame)
int savedNpcSlots() {
    if (!g_npcSlots) {
        util::Ini ini;
        ini.load(savedNpcsPath());
        g_npcSlots = std::max(kSavedNpcs, std::min(200, ini.geti("count", kSavedNpcs)));
    }
    return g_npcSlots;
}
void addSavedNpcSlots() {
    util::Ini ini;
    ini.load(savedNpcsPath());
    const int n = g_npcSlots = std::min(200, savedNpcSlots() + 10);
    ini.seti("count", n);
    ini.save(savedNpcsPath(), "# Kerosene saved NPCs (Model Changer > Saved NPCs): npc.N = model|outfit, the outfit written as in outfits.ini\n");
    util::notify(i18n::tr("%d Saved NPC slots").c_str(), n);
}
bool clearSavedNpc(int slot) {
    if (slot < 1 || slot > savedNpcSlots()) return false;
    util::Ini ini;
    ini.load(savedNpcsPath());
    ini.set(util::fmt("npc.%d", slot), "");
    return ini.save(savedNpcsPath(), "# Kerosene saved NPCs (Model Changer > Saved NPCs): npc.N = model|outfit, the outfit written as in outfits.ini\n");
}
std::string savedNpcLabel(int slot) {
    const SavedNpc s = readSavedNpc(slot);
    if (!s.model) return "";
    const std::string who = models::prettyName(peds::nameOf(s.model));
    return s.o.look >= 0 ? util::fmt(i18n::tr("%s, look %d").c_str(), who.c_str(), s.o.look) : who;
}
std::string savedNpcSummary(int slot) {
    const SavedNpc s = readSavedNpc(slot);
    if (!s.model) return "";
    const std::string who = models::prettyName(peds::nameOf(s.model));
    if (s.o.empty()) return util::fmt(i18n::tr("%s, in its own look").c_str(), who.c_str());
    if (!s.o.exact.empty()) return util::fmt(i18n::tr("%s: %d pieces, saved 1:1").c_str(), who.c_str(), int(s.o.exact.size()));
    return s.o.look >= 0 ? util::fmt(i18n::tr("%s: look %d and %d more").c_str(), who.c_str(), s.o.look, int(s.o.keys.size()))
                         : util::fmt(i18n::tr("%s: %d pieces").c_str(), who.c_str(), int(s.o.keys.size()));
}
// You become the saved person: their model (the Model Changer's way, so Restore Original Character brings you back),
// then their outfit, as wearing an Outfits slot of another model does (becomeIn).
void becomeSavedNpc(int slot) {
    const SavedNpc s = readSavedNpc(slot);
    if (!s.model) return util::notify(i18n::tr("Saved NPC %d is empty").c_str(), slot);
    keepOff("you became a saved NPC");
    if (!s.o.empty()) return becomeIn(s.model, s.o, util::fmt(i18n::tr("saved NPC %d").c_str(), slot));
    const std::string label = models::prettyName(peds::nameOf(s.model));  // saved in its model's own look
    if (!game::modelIsPed(s.model)) return util::notify("%s is not a ped model in this game build", label.c_str());
    if (game::modelOf(game::me()) == s.model)
        return util::notify(i18n::tr("You're already %s, and this slot has no look of its own: save it again (Right) to keep its look").c_str(), label.c_str());
    if (!game::setPlayerModel(s.model)) return util::notify("The game didn't switch to %s (ViceHook.log)", label.c_str());
    if (animals::controlling()) animals::becameAnimal(game::me());
    util::notify("You are now %s", label.c_str());
}
// Copy Nearest NPC (Peds): you become a copy of p, its model in what it wears, the way Become Them does it. p itself is
// left alone, so this works on a story mission's own cast too, which can't be taken over (game::npcRefused).
void becomeCopyOf(const Ped p) {
    if (!alive(p)) return util::notify("%s", i18n::tr("That ped is gone").c_str());
    const uint64_t model = game::modelOf(p);
    const std::string label = models::prettyName(peds::nameOf(model));
    if (!game::modelIsPed(model)) return util::notify("%s is not a ped model in this game build", label.c_str());
    const Outfit o = npcOutfit(p, "copy npc", nullptr, nullptr);
    keepOff("you became a copy of an NPC");
    util::log("copy npc: %s (%s): look %d, %zu pieces", pedLabel(p).c_str(), modelId(p).c_str(), o.look, o.keys.size());
    if (!o.empty()) {
        becomeIn(model, o, util::fmt(i18n::tr("a copy of %s").c_str(), label.c_str()));
    } else {
        if (!game::setPlayerModel(model)) return util::notify("The game didn't switch to %s (ViceHook.log)", label.c_str());
        if (animals::controlling()) animals::becameAnimal(game::me());
    }
    util::notify(i18n::tr("You are now a copy of %s: Restore Original Character brings you back").c_str(), label.c_str());
}
void dressSavedNpc(const Ped& p, int slot) {
    const SavedNpc s = readSavedNpc(slot);
    if (!alive(p) || game::modelOf(p) != s.model) return;
    if (s.o.empty()) {  // only its model was saved (before 0.10.1's looks, or clothes no look holds): its own look
        if (!s.o.kept.empty()) util::notify(i18n::tr("%s: this slot has no look of its own: save it again (Right) to keep its look").c_str(), pedLabel(p).c_str());
        return;
    }
    pedClothingFor(p, "");  // NPC Inspector > Clothing shows this ped, as after any spawn
    dressPedIn(p, pedLabel(p), s.o, util::fmt(i18n::tr("saved NPC %d").c_str(), slot));
}

void testWear(uint32_t id) {
    const CatItem* c = catalog(id);
    setPiece(id, c ? label(*c) : util::fmt("%08X", id), true);
}
// Player > Armour Vest (0.11.0): whether p is Jason or Lucia (the Wardrobe's own test, by the controlled character's
// name), and one catalog piece onto any ped's live look (the NPC pages' path), without moving those pages' target.
bool isStoryCharacter(const Ped& p) { return game::exists(p) && storyPedNow(p); }
void wearOn(const Ped& p, uint32_t id) {
    if (!alive(p)) return;
    const CatItem* c = catalog(id);
    const std::string name = c ? label(*c) : util::fmt("%08X", id);
    const std::string who = pedLabel(p);
    jobs::post((i18n::tr("Dressing") + " " + who).c_str(), [p, who, id, name] { wearOnPed(p, who, id, name); });
}
void testRemove(uint32_t id) {
    const CatItem* c = catalog(id);
    setPiece(id, c ? label(*c) : util::fmt("%08X", id), false);
}
// The simulator (#76 / #89): whether the story character's lists show a piece, with Both Genders on or off, and the
// row's name; whether a ped's lists (NPC Inspector, a model) show it for a body; whose wardrobe the menu works on.
bool testListed(uint32_t id, bool both) {
    reload();
    const bool keep = g_allGenders;
    g_allGenders = both;
    const CatItem* c = catalog(id);
    const bool r = c && fits(*c);
    g_allGenders = keep;
    return r;
}
std::string testRowName(uint32_t id, bool both) { const CatItem* c = catalog(id); return c ? label(*c) + genderTag(*c, both) : std::string(); }
bool testPedListed(uint32_t id, bool male, int key) { const CatItem* c = catalog(id); return c && genderFits(*c, male, key); }
int testWhoMale() { return whoMale(); }
// The simulator (0.11.0): extra pieces by kind, one put on Jason's or Lucia's live look by key, and a phone case.
int testExtraCount(int kind) { int n = 0; for (int i = 0; i < kExtraCount; ++i) n += kExtras[i].kind == kind; return n; }
uint32_t testExtraPick(int kind, int gender, uint32_t* pack) {
    for (int i = 0; i < kExtraCount; ++i)
        if (kExtras[i].kind == kind && kExtras[i].gender == gender) { if (pack) *pack = kExtras[i].pack; return kExtras[i].item; }
    return 0;
}
void testWearExtraStory(uint32_t item, uint32_t pack) {
    const Ped p = persPed();
    const std::string who = whoLabel(), l = itemName(item);
    jobs::post("Dressing", [p, who, item, l, pack] { wearOnPed(p, who, item, l, false, pack); });
}
void testPhoneCase(uint32_t id) { phoneCase(id, itemName(id)); }
std::string testCatTitle(uint32_t id, bool male) { const CatItem* c = catalog(id); return c ? catTitle(c->cat, male) : std::string(); }
int testBehaviourCat(uint32_t id) { const CatItem* c = catalog(id); return c ? int(c->parts) - int(c->cat) : 0; }  // != 0: listed elsewhere than its type
void testTakeAll() { takeAll(); }
// The simulator (#40): a Character Look on Jason's or Lucia's own ped from their Wardrobe page, and the look Kerosene last put on it.
void testStoryLook(int index) { g_liveMode = Live::Story; liveLook(index); }
int testStoryLastLook() { return game::exists(persPed()) ? lastLook(persPed()) : -1; }

}  // namespace wardrobe
