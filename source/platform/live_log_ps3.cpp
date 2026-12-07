#include "platform/live_log.h"

#include <stdio.h>
#include <string.h>

#include <mutex>

#include <net/net.h>
#include <net/socket.h>
#include <netinet/in.h>

#include "core/fs.h"
#include "core/log.h"

namespace platform {

namespace {

constexpr const char* kLiveLogFile = "live_log";

int g_socket = -1;
sockaddr_in g_target{};
std::mutex g_send_lock;

void send_line(const char* line, size_t length) {
    std::lock_guard<std::mutex> hold(g_send_lock);
    if (g_socket < 0) return;
    sendto(g_socket, line, length, 0, (const sockaddr*)&g_target, sizeof g_target);
}

}

bool parse_live_log_target(const std::string& text, unsigned char address[4], unsigned short* port) {
    unsigned parts[4], number;
    char rest = 0;
    if (sscanf(text.c_str(), "%u.%u.%u.%u:%u%c", &parts[0], &parts[1], &parts[2], &parts[3], &number, &rest) < 5)
        return false;
    if (rest && rest != '\n' && rest != '\r' && rest != ' ') return false;
    for (int i = 0; i < 4; ++i) {
        if (parts[i] > 255) return false;
        address[i] = (unsigned char)parts[i];
    }
    if (number == 0 || number > 65535) return false;
    *port = (unsigned short)number;
    return true;
}

void start_live_log(const std::string& data_root) {
#if PKGM_DEBUG_LOG_DEFAULT
    const std::string path = lib::join_path(data_root, kLiveLogFile);
    if (!lib::file_exists(path)) return;
    std::string text;
    if (!lib::read_file(path, text)) return;
    unsigned char address[4];
    unsigned short port = 0;
    if (!parse_live_log_target(text, address, &port)) {
        LOG("live log: data/%s should hold IP:port, for example 192.168.1.20:4545", kLiveLogFile);
        return;
    }
    const int sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0) {
        LOG("live log: no UDP socket (%d)", sock);
        return;
    }
    g_target.sin_family = AF_INET;
    g_target.sin_port = htons(port);
    memcpy(&g_target.sin_addr.s_addr, address, 4);
    g_socket = sock;
    lib::log_set_sink(send_line);
    LOG("live log: sending every line to %u.%u.%u.%u:%u over UDP", address[0], address[1], address[2], address[3],
        (unsigned)port);
#else
    (void)data_root;
#endif
}

}
