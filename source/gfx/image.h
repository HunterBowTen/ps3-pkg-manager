#pragma once
#include <stdint.h>

#include <string>
#include <vector>

namespace gfx {

struct ImageTexture {
    uint32_t id = 0;
    const void* pixels = nullptr;
    size_t count = 0;
    ImageTexture() = default;
    ImageTexture(const ImageTexture&) {}
    ImageTexture(ImageTexture&& o) noexcept : id(o.id), pixels(o.pixels), count(o.count) { o.id = 0; }
    ImageTexture& operator=(const ImageTexture& o) {
        if (this != &o) reset();
        return *this;
    }
    ImageTexture& operator=(ImageTexture&& o) noexcept {
        if (this != &o) {
            reset();
            id = o.id;
            pixels = o.pixels;
            count = o.count;
            o.id = 0;
        }
        return *this;
    }
    ~ImageTexture() { reset(); }
    void reset();
};

struct ImageSerial {
    uint64_t value = 0;
    const void* pixels = nullptr;
    size_t count = 0;
    ImageSerial() = default;
    ImageSerial(const ImageSerial&) {}
    ImageSerial& operator=(const ImageSerial&) {
        value = 0;
        return *this;
    }
};

struct Image {
    int w = 0, h = 0;
    std::vector<uint32_t> px;
    bool opaque = true;
    float density = 1.f;
    int lw() const { return density == 1.f ? w : (int)(w / density + 0.5f); }
    int lh() const { return density == 1.f ? h : (int)(h / density + 0.5f); }

    bool empty() const { return px.empty(); }
    size_t bytes() const { return px.size() * 4; }
    bool drawable() const { return !px.empty() || lent_bytes; }
    mutable bool texture_only = false;
    mutable bool pixels_wanted = false;
    size_t lent_bytes = 0;
    mutable uint32_t edge[2] = {0, 0};
    mutable uint8_t edge_known = 0;
    mutable ImageTexture texture;
    mutable ImageSerial serial;
};

uint64_t image_serial(const Image& img);
bool image_texture_alive(const Image& img);
bool pictures_from_textures();
void set_pictures_from_textures(bool on);

bool decode_image(const std::string& data, Image& out, int max_w = 4096, int max_h = 4096);

class BigDecodeLock {
public:
    BigDecodeLock();
    ~BigDecodeLock();
    BigDecodeLock(const BigDecodeLock&) = delete;
    BigDecodeLock& operator=(const BigDecodeLock&) = delete;
};
bool image_dimensions(const std::string& data, int& w, int& h);
void set_max_decode_pixels(int64_t pixels);
int64_t max_decode_pixels();
Image scale_image(const Image& src, int w, int h);
Image cover_image(const Image& src, int w, int h);
Image fit_image(const Image& src, int w, int h);
constexpr double kSmartCrop = 1.22;
Image smart_image(const Image& src, int w, int h);
bool encode_jpeg(const Image& image, int quality, std::string& out, uint32_t matte = 0xFFFFFF);

}
