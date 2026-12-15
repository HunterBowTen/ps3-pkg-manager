#pragma once
#include <stdint.h>

#include <string>
#include <vector>

#include "content/api/backend.h"
#include "store/catalog.h"
#include "store/installer.h"

namespace store::ps3::discs {

struct DiscTypes {
    unsigned real = 0, effective = 0, iso = 0;
};

class Cobra {
public:
    virtual ~Cobra() = default;
    virtual bool present() = 0;
    virtual bool hen() = 0;
    virtual DiscTypes disc_types() = 0;
    virtual int fake_event(uint64_t event, uint64_t param) = 0;
    virtual int mount_ps3(const std::vector<std::string>& parts) = 0;
    virtual int umount() = 0;
    virtual int unmap(const std::string& path) = 0;
    virtual std::string emulated_file() = 0;
    virtual void sleep_ms(int ms) = 0;
};

class WebMan {
public:
    virtual ~WebMan() = default;
    virtual bool get(const std::string& command, int timeout_seconds) = 0;
    virtual std::vector<std::string> map_files() = 0;
};

Cobra& console_cobra();
WebMan& console_webman();

struct Places {
    std::string bdvd = "/dev_bdvd";
    std::string map_folder = "/dev_hdd0/tmp/wmtmp";
};

content::DiscState state(Cobra& cobra);
InstallResult play(Cobra& cobra, WebMan& webman, const std::string& path, const Item& item, bool external_drive,
                   const Places& places = Places());
InstallResult unmount(Cobra& cobra, const Places& places = Places());
void refresh(Cobra& cobra, WebMan& webman);

}
