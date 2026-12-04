#include <sys/process.h>

#include "apps/common/run.h"
#include "content/api/backend.h"
#include "platform/services.h"

SYS_PROCESS_PARAM(1001, 0x100000);

int main(int argc, char** argv) {
    const pal::Services services = platform::services();
    apps::Options options;
    options.check_for_update = false;
    apps::run(services, content::platform_backend(), options);
}
