#include "TraceSocket.h"
#include <chrono>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace espos::trace {
namespace {
#ifdef _WIN32
using Socket = SOCKET;
constexpr Socket invalid_socket = INVALID_SOCKET;
struct Network {
    Network() { WSADATA data{}; if (WSAStartup(MAKEWORD(2, 2), &data)) throw std::runtime_error("Unable to initialize QEMU network connection"); }
    ~Network() { WSACleanup(); }
};
int socket_error() { return WSAGetLastError(); }
bool pending_error(int error) { return error == WSAEWOULDBLOCK || error == WSAEINPROGRESS; }
bool interrupted(int error) { return error == WSAEINTR; }
void close_socket(Socket socket) { closesocket(socket); }
void nonblocking(Socket socket) { u_long mode = 1; if (ioctlsocket(socket, FIONBIO, &mode)) throw std::runtime_error("Unable to configure QEMU connection"); }
#else
using Socket = int;
constexpr Socket invalid_socket = -1;
struct Network {};
int socket_error() { return errno; }
bool pending_error(int error) { return error == EINPROGRESS || error == EAGAIN || error == EWOULDBLOCK; }
bool interrupted(int error) { return error == EINTR; }
void close_socket(Socket socket) { close(socket); }
void nonblocking(Socket socket) { if (fcntl(socket, F_SETFL, fcntl(socket, F_GETFL, 0) | O_NONBLOCK) < 0) throw std::runtime_error("Unable to configure QEMU connection"); }
#endif
struct Connection {
    Socket socket = invalid_socket;
    ~Connection() { if (socket != invalid_socket) close_socket(socket); }
};
int wait_socket(Socket socket, bool writing) {
    fd_set ready, failed; FD_ZERO(&ready); FD_ZERO(&failed);
    FD_SET(socket, &ready); FD_SET(socket, &failed);
    timeval timeout{0, 100000};
    const int result = select(static_cast<int>(socket + 1), writing ? nullptr : &ready,
                              writing ? &ready : nullptr, &failed, &timeout);
    if (result < 0) {
        if (interrupted(socket_error())) return 0;
        throw std::runtime_error("QEMU connection wait failed");
    }
    return result;
}
}

void monitor_qemu(std::uint16_t port, const std::function<void(const std::string&)>& received,
                  const std::function<void()>& connected, const std::atomic_bool& stop)
{
    if (!port) throw std::invalid_argument("Enter a QEMU trace port from 1 to 65535");
    if (stop) return;
    [[maybe_unused]] Network network;
    Connection connection{socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)};
    if (connection.socket == invalid_socket) throw std::runtime_error("Unable to open QEMU connection");
    nonblocking(connection.socket);
    sockaddr_in address{}; address.sin_family = AF_INET; address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(connection.socket, reinterpret_cast<sockaddr*>(&address), sizeof address) != 0) {
        if (!pending_error(socket_error())) throw std::runtime_error("Cannot connect to QEMU trace port " + std::to_string(port));
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (!stop) {
            if (std::chrono::steady_clock::now() >= deadline) throw std::runtime_error("QEMU trace connection timed out");
            if (!wait_socket(connection.socket, true)) continue;
            int error = 0;
#ifdef _WIN32
            int size = sizeof error;
#else
            socklen_t size = sizeof error;
#endif
            if (getsockopt(connection.socket, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &size) != 0 || error)
                throw std::runtime_error("Cannot connect to QEMU trace port " + std::to_string(port) + ". Start QEMU with live tracing enabled.");
            break;
        }
    }
    if (stop) return;
    connected();
    char bytes[16384];
    while (!stop) {
        if (!wait_socket(connection.socket, false)) continue;
        const auto count = recv(connection.socket, bytes, sizeof bytes, 0);
        if (!count) return;
        if (count < 0) {
            const int error = socket_error();
            if (pending_error(error) || interrupted(error)) continue;
            if (!stop) throw std::runtime_error("QEMU trace connection closed unexpectedly");
            return;
        }
        received(std::string(bytes, static_cast<std::size_t>(count)));
    }
}
}
