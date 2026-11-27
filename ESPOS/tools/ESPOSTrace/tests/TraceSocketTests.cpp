#include "TraceSocket.h"
#include "TraceModel.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <thread>
#ifdef _WIN32
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
using Socket = SOCKET;
constexpr Socket invalid_socket = INVALID_SOCKET;
void close_socket(Socket s) { closesocket(s); }
#else
#include <arpa/inet.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
using Socket = int;
constexpr Socket invalid_socket = -1;
void close_socket(Socket s) { close(s); }
#endif

namespace {
void check(bool condition, const char* message) { if (!condition) throw std::runtime_error(message); }
struct Listener {
    Socket socket;
    unsigned short port = 0;
    Listener() : socket(::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)) {
        check(socket != invalid_socket, "Test socket failed");
        sockaddr_in address{}; address.sin_family = AF_INET; address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        check(bind(socket, reinterpret_cast<sockaddr*>(&address), sizeof address) == 0, "Test bind failed");
#ifdef _WIN32
        int length = sizeof address;
#else
        socklen_t length = sizeof address;
#endif
        check(getsockname(socket, reinterpret_cast<sockaddr*>(&address), &length) == 0, "Test port failed");
        port = ntohs(address.sin_port); check(listen(socket, 2) == 0, "Test listen failed");
    }
    ~Listener() { if (socket != invalid_socket) close_socket(socket); }
    Socket accept() {
        fd_set ready; FD_ZERO(&ready); FD_SET(socket, &ready); timeval timeout{3, 0};
        if (select(static_cast<int>(socket + 1), &ready, nullptr, nullptr, &timeout) <= 0) return invalid_socket;
        return ::accept(socket, nullptr, nullptr);
    }
};
void streaming_and_reconnect() {
    Listener listener;
    std::exception_ptr server_error;
    const std::string wire = "ESP-OS running\n@ETR,1,H,77,1000000,1,128\n"
        "@ETR,1,E,77,0,0,0,1,2,0,3,776f726b6572\n"
        "@ETR,1,E,77,1,100,0,3,2,0,0,\n@ETR,1,E,77,2,110,0,9,2,0,9,7469636b\n"
        "@ETR,1,E,77,3,200,0,4,2,0,0,\n";
    std::thread server([&] {
        try {
            for (int session = 0; session < 2; ++session) {
                auto peer = listener.accept(); check(peer != invalid_socket, "Test accept failed");
                for (std::size_t at = 0; at < wire.size();) {
                    const int n = static_cast<int>(std::min<std::size_t>(7, wire.size() - at));
                    const int sent = static_cast<int>(send(peer, wire.data() + at, n, 0));
                    check(sent > 0, "Test send failed"); at += static_cast<std::size_t>(sent);
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
                close_socket(peer);
            }
        } catch (...) { server_error = std::current_exception(); }
    });
    std::exception_ptr client_error;
    try {
        for (int session = 0; session < 2; ++session) {
            espos::trace::TraceModel model; std::atomic_bool stop{false}; bool connected = false; std::string bytes; unsigned chunks = 0;
            espos::trace::monitor_qemu(listener.port, [&](const std::string& chunk) { ++chunks; bytes += chunk; model.feed(chunk); },
                [&] { connected = true; }, stop);
            model.finish(); check(connected && bytes == wire, "Live stream did not preserve bytes through EOF/reconnect");
            check(chunks > 1, "Live stream test must exercise partial records");
            check(model.events().size() == 3 && model.diagnostics().malformed_lines == 0, "Chunked live events did not parse");
            check(model.analyze().cores.at(0).busy_us == 100, "Live scheduling duration is wrong");
        }
    } catch (...) { client_error = std::current_exception(); }
    server.join(); if (server_error) std::rethrow_exception(server_error); if (client_error) std::rethrow_exception(client_error);
}
void cancel_silent_connection() {
    Listener listener; std::atomic_bool stop{false}, release{false};
    std::thread server([&] { auto peer = listener.accept(); while (!release) std::this_thread::sleep_for(std::chrono::milliseconds(5)); if (peer != invalid_socket) close_socket(peer); });
    std::thread cancel([&] { std::this_thread::sleep_for(std::chrono::milliseconds(80)); stop = true; });
    const auto start = std::chrono::steady_clock::now();
    std::exception_ptr error;
    try { espos::trace::monitor_qemu(listener.port, [](const std::string&) {}, [] {}, stop); } catch (...) { error = std::current_exception(); }
    const auto elapsed = std::chrono::steady_clock::now() - start;
    release = true; cancel.join(); server.join(); if (error) std::rethrow_exception(error);
    check(elapsed < std::chrono::milliseconds(600), "Disconnect stalled on a quiet QEMU connection");
}
void connection_error() {
    Listener reserved; const auto port = reserved.port; close_socket(reserved.socket); reserved.socket = invalid_socket;
    std::atomic_bool stop{false}; bool failed = false;
    try { espos::trace::monitor_qemu(port, [](const std::string&) {}, [] {}, stop); } catch (const std::exception&) { failed = true; }
    check(failed, "An unavailable QEMU port must report an error");
    stop = true; espos::trace::monitor_qemu(port, [](const std::string&) {}, [] {}, stop);
}
}
int main() {
#ifdef _WIN32
    WSADATA data{}; if (WSAStartup(MAKEWORD(2, 2), &data)) return 1;
#endif
    int result = 0;
    try { streaming_and_reconnect(); cancel_silent_connection(); connection_error(); std::cout << "QEMU live TCP: bytes, parsing, EOF, reconnect, cancellation and connection errors passed\n"; }
    catch (const std::exception& error) { std::cerr << error.what() << '\n'; result = 1; }
#ifdef _WIN32
    WSACleanup();
#endif
    return result;
}
