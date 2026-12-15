#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include <functional>
#include <string>
#include <vector>

#include "store/catalog.h"

namespace store {

enum class LinkKind { Package, Iso, Zip, OtherArchive };
LinkKind link_kind(const std::string& url);
bool disc_images_allowed(Category c);
bool valid_disc_key(const std::string& hex);
void sort_out_disc_images(std::vector<Item>& items, size_t from, Category c, std::string& problem);

constexpr uint64_t kImagePartSize = 4227858432ull;
constexpr size_t kMaxImageParts = 32;
constexpr uint64_t kSectorSize = 2048;

const char* image_folder(Category c);
std::string image_root(const std::string& download_folder);
std::string image_dir(const Item& item, const std::string& download_folder);
std::string image_file_name(const Item& item, const std::string& folder);
std::string image_path(const Item& item);
std::vector<std::string> image_places(const Item& item, const std::vector<std::string>& drives);
std::string located_image(const Item& item);
std::string image_base(const std::string& path);
std::string image_zip_path(const std::string& path);
std::string image_key_path(const std::string& path);
std::string image_cover_path(const std::string& path, const std::string& extension);
std::string part_name(const std::string& path, size_t index);

std::vector<std::string> image_parts(const std::string& path);
uint64_t image_size(const std::string& path);
bool image_exists(const std::string& path);
std::vector<std::string> image_files(const std::string& path);
bool image_partial(const std::string& path);

using ImageReader = std::function<bool(uint64_t offset, size_t size, uint8_t* out)>;
ImageReader read_image_parts(const std::vector<std::string>& parts);

class ImageWriter {
public:
    ~ImageWriter();
    bool open(const std::string& path, uint64_t total, uint64_t split);
    bool write(const uint8_t* data, size_t size);
    bool finish();
    void abandon();
    uint64_t written() const { return at_; }

private:
    std::string temp(size_t index) const;
    bool next();
    std::string path_;
    uint64_t total_ = 0, split_ = 0, at_ = 0;
    size_t index_ = 0;
    FILE* file_ = nullptr;
};
void remove_unpacked(const std::string& path);

struct ImageHeader {
    bool iso9660 = false;
    bool ps3 = false;
    std::string title_id;
};
ImageHeader read_image_header(const ImageReader& read);
std::string image_header_problem(const ImageHeader& header, const Item& item);

}
