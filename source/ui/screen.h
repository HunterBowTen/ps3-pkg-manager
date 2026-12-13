#pragma once
#include <string>
#include <vector>

#include "core/worker.h"
#include "gfx/canvas.h"
#include "ui/input.h"

namespace ui {

struct Context;

struct FooterNote {
    std::string text;
    bool warn = false;
};

struct Hint {
    uint32_t button;
    std::string label;
    bool subject = false;
    bool primary = false;
};

class Screen {
public:
    explicit Screen(const Context& context) : ctx(context) {}
    virtual ~Screen() { *token_ = true; }
    virtual void update(const Input& in) = 0;
    virtual void draw(gfx::Canvas& c) = 0;
    virtual bool animating() const { return false; }
    virtual bool moving() const { return false; }
    virtual void resumed() {}
    virtual bool overlay() const { return false; }
    virtual bool own_background() const { return false; }
    virtual bool fullscreen() const { return false; }
    // Stays on top when the app replaces its screens with a tab (as when the catalog loads).
    virtual bool keep_on_root_change() const { return false; }
    virtual int tab() const { return -1; }
    virtual std::vector<Hint> hints() const { return {}; }
    virtual FooterNote footer_note() const { return {}; }
    virtual bool point_at(int id) {
        (void)id;
        return false;
    }
    virtual bool click(int id, int x, int y) {
        (void)id;
        (void)x;
        (void)y;
        return false;
    }
    virtual std::string subject() const { return ""; }

protected:
    const Context& ctx;
    lib::CancelToken token_ = lib::make_token();
};

}
