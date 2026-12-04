#pragma once
#include <stdint.h>

#include "content/api/backend.h"

namespace content::host {

void set_install_task_result(int32_t task_id, store::InstallTaskState state, bool releasable, int percent = -1);

}
