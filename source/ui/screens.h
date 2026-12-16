#pragma once
#include <memory>

#include "store/catalog.h"
#include "ui/context.h"
#include "ui/screen.h"

namespace ui {

void apply_saved_settings(const Context& ctx);
void reload_catalog(const Context& ctx, bool refresh = false);
void refresh_lists(const Context& ctx);

std::unique_ptr<Screen> make_details_screen(const Context& ctx, const store::Item& item);
void open_options_menu(const Context& ctx, store::Category category = store::Category::Games);

}
