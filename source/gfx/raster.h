#pragma once
#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <vector>

#include "gfx/draw_list.h"

namespace gfx {

class SoftwareBackend : public Backend {
public:
    void set_target(uint32_t* pixels, int pw, int ph);
    uint32_t* pixels() const { return px_; }
    int pixel_width() const { return pw_; }
    int pixel_height() const { return ph_; }

    TextureId upload(const Image& image) override;
    void release(TextureId id) override;
    const Image* texture(TextureId id) const;

    void render(const DrawList& list) override;
    void render(const DrawList& list, size_t first, size_t end);
    void render_region(const DrawList& list, size_t first, size_t end, const Rect& region, uint32_t* pixels);

private:
    uint32_t* px_ = nullptr;
    int pw_ = 0, ph_ = 0;
    Rect region_;
    std::vector<std::unique_ptr<Image>> textures_;
    std::vector<TextureId> free_;
};

}
