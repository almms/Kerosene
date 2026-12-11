// Kerosene - simulator test for Body Shape (bodyshape.cpp): the menu, each character's own settings and bodyshape.ini.
// The game-side part (body controls, size, the pose hook) only runs in the game itself (MSVC build, game 1.0.2.1);
// here bodyshape::simSet makes the menu act as if the game were there.
#include "kerosene.h"

#include <cstdio>
#include <string>

void bodyshapeTest(int& pass, int& fail, void (*frames)(int)) {
#define CHECK(cond, ...) do { if (cond) { ++pass; printf("  PASS  "); } else { ++fail; printf("  FAIL  "); } printf(__VA_ARGS__); printf("\n"); } while (0)
    auto row = [](int menu, const char* label) -> int {
        auto& it = ui::get(menu).items;
        for (size_t i = 0; i < it.size(); ++i) if (it[i].label == label) return int(i);
        return -1;
    };
    // Player > Wardrobe > Body Shape
    const int playerRow = row(0, "Player");
    const int player = playerRow >= 0 ? ui::get(0).items[playerRow].target : -1;
    const int home = player >= 0 ? row(player, "Wardrobe") : -1;
    CHECK(home >= 0, "Player links to the Wardrobe");
    if (home < 0) return;
    const int wardrobe = ui::get(player).items[home].target;
    ui::push(wardrobe);
    int link = row(wardrobe, "Body Shape");
    CHECK(link >= 0 && ui::get(wardrobe).items[link].type == ui::Type::Link && ui::get(wardrobe).items[link].badge == ui::Badge::Exp,
          "the Wardrobe has a Body Shape page (EXP)");
    if (link < 0) { ui::pop(); return; }
    const int root = ui::get(wardrobe).items[link].target;

    // Without the game: the page says why and offers nothing to change.
    bodyshape::simSet(false, 1);
    ui::push(root);
    CHECK(row(root, "Not Available") >= 0 && row(root, "Body Fat") < 0, "without game build 1.0.2.1 the page says it isn't available");
    ui::pop();

    // Lucia
    bodyshape::simSet(true, 1);
    ui::push(root);
    CHECK(ui::get(root).items[row(root, "Character")].value() == "Lucia", "the page names the character played (Lucia)");
    const char* rows[] = {"Body Fat", "Body Muscle", "Body Size", "Stand Straight When Taller", "Chest", "Belly & Waist", "Hips & Butt", "Legs",
                          "Arms & Shoulders", "Back & Neck", "Face Shape", "Clothes Fit", "Bounce", "Random Body", "Reset Body", "Reset Everything"};
    bool all = true;
    for (const char* r : rows) all = all && row(root, r) >= 0;
    CHECK(all, "Body Shape has the whole-body rows, the six body pages, face, fit, bounce and the resets");
    { auto& size = ui::get(root).items[row(root, "Body Size")];
      CHECK(size.fmin == 100.f && size.fmax == 125.f && *size.f == 100.f, "Body Size starts at the character's own size and never goes below it (%.0f..%.0f)", size.fmin, size.fmax); }
    { auto& fat = ui::get(root).items[row(root, "Body Fat")];
      *fat.f = 50.f; fat.fn(); }
    const int chest = ui::get(root).items[row(root, "Chest")].target;
    ui::push(chest);
    CHECK(row(chest, "Chest Fat") >= 0 && *ui::get(chest).items[row(chest, "Chest Fat")].f == 50.f && *ui::get(chest).items[row(chest, "Chest Muscle")].f == 0.f,
          "Body Fat moves every fat slider (chest fat 50%%) and leaves the muscle alone");
    CHECK(ui::get(chest).items[row(chest, "Breast Size")].fmin == -100.f && ui::get(chest).items[row(chest, "Chest Muscle")].fmin == -50.f,
          "a slider with a less input goes left to -100%%, one without to -50%%");
    { auto& bs = ui::get(chest).items[row(chest, "Breast Size")]; *bs.f = 35.f; bs.fn(); }
    ui::pop();
    { auto& sz = ui::get(root).items[row(root, "Body Size")]; *sz.f = 110.f; sz.fn(); }
    const int face = ui::get(root).items[row(root, "Face Shape")].target;
    ui::push(face);
    CHECK(row(face, "Head") >= 0 && row(face, "Eyes") >= 0 && row(face, "Random Face") >= 0 && row(face, "Reset Face") >= 0, "Face Shape lists its sections");
    const int eyes = ui::get(face).items[row(face, "Eyes")].target;
    ui::push(eyes);
    CHECK(row(eyes, "Eye Size") >= 0 && ui::get(eyes).items[row(eyes, "Eye Size")].fmax == 100.f, "the face sliders run -100..100%% of their (capped) range");
    { auto& es = ui::get(eyes).items[row(eyes, "Eye Size")]; *es.f = 40.f; es.fn(); }
    ui::pop(); ui::pop();
    const int fit = ui::get(root).items[row(root, "Clothes Fit")].target;
    ui::push(fit);
    CHECK(ui::get(fit).items[row(fit, "Shoulder Width")].fmin == 0.f && ui::get(fit).items[row(fit, "Clothes at the Chest")].fmin == -6.f,
          "clothes fit: the clothes go in or out, shoulders and arms only longer");
    ui::pop();
    const int bounce = ui::get(root).items[row(root, "Bounce")].target;
    ui::push(bounce);
    CHECK(*ui::get(bounce).items[row(bounce, "Breast Bounce")].f == 0.f && *ui::get(bounce).items[row(bounce, "Bounce Softness")].f == 50.f, "bounce starts off");
    ui::pop();
    frames(150);  // the file is written a moment after the last change

    // Jason has his own settings.
    bodyshape::simSet(true, 0);
    ui::refresh();
    CHECK(ui::get(root).items[row(root, "Character")].value() == "Jason", "switching character: the page names Jason");
    ui::push(chest);
    CHECK(*ui::get(chest).items[row(chest, "Chest Fat")].f == 0.f && *ui::get(chest).items[row(chest, "Breast Size")].f == 0.f, "Jason has his own sliders (nothing of Lucia's)");
    ui::pop();
    bodyshape::simSet(true, 1);
    ui::refresh();
    ui::push(chest);
    CHECK(*ui::get(chest).items[row(chest, "Breast Size")].f == 35.f, "and Lucia's are kept");
    ui::pop();

    // bodyshape.ini
    std::string file;
    { std::string path = util::toUtf8(util::dataDir()) + "bodyshape.ini";
      for (char& c : path) if (c == '\\') c = '/';
      if (FILE* f = fopen(path.c_str(), "rb")) { char buf[4000]; size_t n = fread(buf, 1, sizeof buf - 1, f); buf[n] = 0; file = buf; fclose(f); } }
    CHECK(file.find("lucia.body.chest_fat=50") != std::string::npos && file.find("lucia.body.breast_size=35") != std::string::npos &&
          file.find("lucia.size=110") != std::string::npos && file.find("lucia.face.eye_s=40") != std::string::npos && file.find("jason.body") == std::string::npos,
          "Lucia's settings are written to bodyshape.ini, under her name only");

    // Reset Everything
    ui::get(root).items[row(root, "Reset Everything")].fn();
    ui::push(chest);
    CHECK(*ui::get(chest).items[row(chest, "Chest Fat")].f == 0.f && *ui::get(chest).items[row(chest, "Breast Size")].f == 0.f, "Reset Everything puts every slider back");
    ui::pop();
    CHECK(*ui::get(root).items[row(root, "Body Size")].f == 100.f, "and the size");
    ui::get(root).items[row(root, "Random Body")].fn();
    { int moved = 0; ui::push(chest); for (auto& it : ui::get(chest).items) if (it.f && *it.f != 0.f) ++moved; ui::pop();
      CHECK(moved >= 3, "Random Body moves the sliders (%d on the chest page)", moved); }
    ui::get(root).items[row(root, "Reset Everything")].fn();
    frames(150);
    bodyshape::simSet(false, 1);
    ui::pop(); ui::pop();
#undef CHECK
}
