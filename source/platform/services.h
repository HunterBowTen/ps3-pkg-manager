#pragma once
#include "core/fs.h"
#include "core/log.h"
#include "pal/services.h"

namespace platform {

pal::Services services();

lib::LogPolicy log_policy();
lib::FsPolicy fs_policy();

}
