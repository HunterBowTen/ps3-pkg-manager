#include "ui/screens/common.h"

#include "core/i18n.h"

namespace ui {
using namespace detail;

std::vector<TabInfo> tab_list(const Context& ctx) {
    std::vector<TabInfo> tabs;
    for (Category c : visible_categories(ctx)) tabs.push_back({store::category_name(c), store::category_key(c), true});
    if (tabs.empty()) tabs.push_back({N_("Store"), "store", true});
    tabs.push_back({"Downloads", "downloads", false});
    tabs.push_back({"Settings", "settings", false});
    return tabs;
}

std::vector<std::string> tab_names(const Context& ctx) {
    std::vector<std::string> names;
    for (const TabInfo& tab : tab_list(ctx)) names.push_back(tab.name);
    return names;
}

std::unique_ptr<Screen> make_tab_screen(const Context& ctx, int tab) {
    const auto cats = visible_categories(ctx);
    const int n = std::max(1, (int)cats.size());
    if (tab == n + 1) return make_settings_screen(ctx, tab);
    if (tab >= n) return make_downloads_screen(ctx, tab);
    return make_store_screen(ctx, tab, cats.empty() ? Category::Games : cats[tab]);
}

}
