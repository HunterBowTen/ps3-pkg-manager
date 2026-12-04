#pragma once
#include <functional>
#include <memory>
#include <string>

#include "content/api/backend.h"

namespace content::desktop {

struct Desktop {
    std::string downloads;
    std::function<bool(const std::string& path, std::string& problem)> show_in_folder;
};

std::unique_ptr<Backend> make_backend(Desktop desktop);

}
