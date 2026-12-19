#include "platform/live_log.h"

#include <stdio.h>
#include <string.h>

#include <atomic>
#include <mutex>

#include <pthread.h>

#include <net/net.h>
#include <net/socket.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <netinet/in.h>

#include "core/fs.h"
#include "core/log.h"

namespace platform {

namespace {

constexpr const char* kLiveLogFile = "live_log";

int g_socket = -1;
sockaddr_in g_target{};
std::mutex g_send_lock;
int g_command_socket = -1;
unsigned short g_command_port = 0;
std::atomic<bool> g_stop{false};
std::atomic<bool> g_listener_running{false};

void send_line(const char* line, size_t length) {
    std::lock_guard<std::mutex> hold(g_send_lock);
    if (g_socket < 0) return;
    sendto(g_socket, line, length, 0, (const sockaddr*)&g_target, sizeof g_target);
}

void* listen_for_commands(void*) {
    for (;;) {
        char text[64];
        sockaddr_in from{};
        socklen_t from_size = sizeof from;
        if (g_stop) break;
        const int got = recvfrom(g_command_socket, text, sizeof text - 1, 0, (sockaddr*)&from, &from_size);
        if (g_stop) break;
        if (got < 0) {
            usleep(20 * 1000);
            continue;
        }
        text[got] = 0;
        const unsigned char* a = (const unsigned char*)&from.sin_addr.s_addr;
        const bool trusted = from.sin_addr.s_addr == g_target.sin_addr.s_addr || a[0] == 127;
        const LiveCommand command = parse_live_command(text);
        if (!trusted || command == LiveCommand::None) {
            LOG("live log: ignored a command packet from %u.%u.%u.%u", a[0], a[1], a[2], a[3]);
            continue;
        }
        LOG("live log: quit requested from %u.%u.%u.%u", a[0], a[1], a[2], a[3]);
        request_remote_exit();
    }
    g_listener_running = false;
    return nullptr;
}

void start_command_listener(unsigned short port) {
    const int sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0) {
        LOG("live log: no UDP socket for commands (%d)", sock);
        return;
    }
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_port = htons(port);
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(sock, (const sockaddr*)&local, sizeof local) != 0) {
        LOG("live log: commands: UDP port %u is taken", (unsigned)port);
        return;
    }
    timeval wait{};
    wait.tv_usec = 250 * 1000;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof wait);
    g_command_socket = sock;
    g_command_port = port;
    g_listener_running = true;
    pthread_t thread;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 32 * 1024);
    if (pthread_create(&thread, &attr, listen_for_commands, nullptr) != 0) g_listener_running = false;
    else {
        pthread_detach(thread);
        LOG("live log: listening for quit on UDP port %u", (unsigned)port);
    }
    pthread_attr_destroy(&attr);
}

}

LiveCommand parse_live_command(const std::string& text) {
    std::string word = text;
    while (!word.empty() && (word.back() == '\n' || word.back() == '\r' || word.back() == ' ')) word.pop_back();
    if (word == "pkgm quit") return LiveCommand::Quit;
    return LiveCommand::None;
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
    start_command_listener(port < 65535 ? (unsigned short)(port + 1) : (unsigned short)(port - 1));
#else
    (void)data_root;
#endif
}

void stop_live_log() {
    g_stop = true;
    if (g_command_socket >= 0) {
        shutdown(g_command_socket, SHUT_RDWR);
        for (int i = 0; i < 40 && g_listener_running; ++i) usleep(25 * 1000);
        socketclose(g_command_socket);
        g_command_socket = -1;
    }
    if (g_socket >= 0) {
        LOG("live log: stopped%s", g_listener_running ? "; the command listener did not stop" : "");
        lib::log_set_sink(nullptr);
        std::lock_guard<std::mutex> hold(g_send_lock);
        socketclose(g_socket);
        g_socket = -1;
    }
}

}
