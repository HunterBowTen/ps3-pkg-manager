#pragma once
#include <functional>
#include <string>
#include <vector>

#include "gfx/image.h"

namespace gfx {

enum class Fit { Contain, Cover, Smart };
enum class ImageState { Loading, Ready, Failed };

const Image* image_get(const std::string& source, int w, int h, Fit fit = Fit::Contain);
const Image* image_get_texture(const std::string& source, int w, int h, Fit fit = Fit::Contain);
const Image* image_peek(const std::string& source, int w, int h, Fit fit = Fit::Contain);
void image_prefetch(const std::string& source, int w, int h, Fit fit, int distance);
constexpr int kMaxPrefetch = 160;
ImageState image_state(const std::string& source);
void image_natural_size(const std::string& source, int& w, int& h);

void image_register_prefix_loader(const std::string& prefix,
                                  std::function<bool(const std::string& source, std::string& bytes)> loader);
enum class LocalResult { Found, NotLocal, Missing };
using LocalLoader = std::function<LocalResult(const std::string& source, std::string& bytes)>;
void image_register_local_loader(const std::string& prefix, LocalLoader loader);
void image_register_sized_cache(const std::string& prefix, std::function<std::string(const std::string&)> base);
void images_forget(const std::string& prefix);
size_t images_memory();
size_t images_count();
void image_set_limits(size_t budget_bytes, size_t max_entries);
void image_set_decode_limits(int64_t max_pixels, uint64_t max_file_bytes);
void image_set_load_limits(int net_loads, int disk_jobs);
size_t images_decoding();
using ImageFetcher = std::function<bool(const std::string& url, std::string& bytes)>;
void image_set_fetcher(ImageFetcher fetch);
int images_waiting();
void image_urgent(const std::string& source);
void image_timing_enable(bool on);
std::vector<std::string> image_timing_take();
void image_note_from_cache();

}
