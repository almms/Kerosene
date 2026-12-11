// Prints the whole menu tree, from the main menu through every link (KEROSENE_SIM_DUMP=1): pages, rows, their kind,
// EXP / N/A / NEW, and where links lead. For reviewing the menu's layout.
#include <cstdlib>
#include "kerosene.h"

#include <cstdio>
#include <functional>
#include <set>

void menuDump() {
    std::set<int> seen;
    const char* types[] = {"action", "toggle", "int", "real", "list", "link", "info"};
    std::function<void(int, int)> walk = [&](int id, int depth) {
        if (seen.count(id) || depth > 8) return;
        seen.insert(id);
        ui::rebuildMenu(id);
        const size_t n = ui::get(id).items.size();
        for (size_t i = 0; i < n && i < 60; ++i) {
            const ui::Item it = ui::get(id).items[i];
            const int t = int(it.type);
            std::string to;
            if (it.type == ui::Type::Link && it.target >= 0) to = " -> " + ui::get(it.target).title;
            printf("%*s- %s [%s%s%s]%s\n", depth * 2, "", it.label.c_str(), t >= 0 && t < 7 ? types[t] : "?",
                   it.badge == ui::Badge::Exp ? ",EXP" : it.badge == ui::Badge::NA ? ",N/A" : "", it.newIn ? ",NEW" : "", to.c_str());
            if (const char* d = getenv("KEROSENE_SIM_DUMP"); d && std::string(d) == "desc" && !it.desc.empty())
                printf("DESC\t%s\t%s\t%s\n", ui::get(id).title.c_str(), it.label.c_str(), it.desc.c_str());
            if (it.type == ui::Type::Link && it.target >= 0) {
                if (seen.count(it.target)) printf("%*s  (already listed)\n", depth * 2 + 2, "");
                else walk(it.target, depth + 1);
            }
        }
        if (n > 60) printf("%*s  ... %zu rows in all\n", depth * 2, "", n);
    };
    printf("MAIN MENU\n");
    walk(0, 0);
    printf("pages reached: %zu of %d\n", seen.size(), ui::menuCount());
    for (int i = 0; i < ui::menuCount(); ++i)
        if (!seen.count(i)) printf("  unreached: %s (%zu rows)\n", ui::get(i).title.c_str(), ui::get(i).items.size());
    // Remember Options keys of every row reached (KEROSENE_SIM_DUMP=keys): a reorganization must keep them.
    if (const char* d = getenv("KEROSENE_SIM_DUMP"); d && std::string(d) == "keys")
        remember::eachKey([](const std::string& k) { printf("KEY %s\n", k.c_str()); });
}
