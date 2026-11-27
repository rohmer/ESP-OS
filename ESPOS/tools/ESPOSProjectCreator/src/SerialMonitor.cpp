#include "SerialMonitor.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <limits>
#include <stdexcept>
#include <system_error>
#include <thread>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#endif

namespace espos::creator {
namespace {
void validate(const SerialMonitorOptions& options)
{
    if (options.device.empty() || options.device.find_first_of(std::string("\0\r\n", 3)) != std::string::npos)
        throw std::invalid_argument("Select a valid serial port before connecting.");
    const auto& rates = serial_baud_rates();
    if (std::find(rates.begin(), rates.end(), options.baud) == rates.end())
        throw std::invalid_argument("Select a supported serial baud rate.");
}

#ifdef _WIN32
std::wstring port_name(std::string device)
{
    if (device.rfind("\\\\.\\", 0) == 0) device.erase(0, 4);
    if (device.size() <= 3 || std::toupper(static_cast<unsigned char>(device[0])) != 'C' ||
        std::toupper(static_cast<unsigned char>(device[1])) != 'O' ||
        std::toupper(static_cast<unsigned char>(device[2])) != 'M')
        throw std::invalid_argument("Select a Windows COM serial port.");
    unsigned number = 0;
    for (std::size_t index = 3; index < device.size(); ++index) {
        const auto character = static_cast<unsigned char>(device[index]);
        if (character < '0' || character > '9' ||
            number > (std::numeric_limits<unsigned>::max() - (character - '0')) / 10)
            throw std::invalid_argument("Select a valid Windows COM serial port.");
        number = number * 10 + character - '0';
    }
    if (!number) throw std::invalid_argument("Select a valid Windows COM serial port.");
    return L"\\\\.\\COM" + std::to_wstring(number);
}

[[noreturn]] void port_error(const char* operation, DWORD error = GetLastError())
{
    throw std::system_error(static_cast<int>(error), std::system_category(), operation);
}

struct SerialPort {
    HANDLE handle = INVALID_HANDLE_VALUE;
    explicit SerialPort(const std::wstring& name)
    {
        handle = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                             OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE) port_error("Open serial port");
    }
    ~SerialPort() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
    SerialPort(const SerialPort&) = delete;
    SerialPort& operator=(const SerialPort&) = delete;

    void configure(unsigned baud)
    {
        DCB state{};
        state.DCBlength = sizeof state;
        if (!GetCommState(handle, &state)) port_error("Read serial configuration");
        state.BaudRate = baud;
        state.ByteSize = 8;
        state.Parity = NOPARITY;
        state.StopBits = ONESTOPBIT;
        state.fBinary = TRUE;
        state.fParity = FALSE;
        state.fOutxCtsFlow = FALSE;
        state.fOutxDsrFlow = FALSE;
        state.fDsrSensitivity = FALSE;
        state.fDtrControl = DTR_CONTROL_DISABLE;
        state.fRtsControl = RTS_CONTROL_DISABLE;
        state.fOutX = FALSE;
        state.fInX = FALSE;
        state.fTXContinueOnXoff = TRUE;
        state.fErrorChar = FALSE;
        state.fNull = FALSE;
        state.fAbortOnError = FALSE;
        if (!SetCommState(handle, &state)) port_error("Configure serial baud rate and 8N1");
        COMMTIMEOUTS timeouts{};
        // This documented combination makes ReadFile return immediately with
        // any buffered bytes, including zero. There is no outstanding read to
        // strand when Disconnect is requested or the USB adapter disappears.
        timeouts.ReadIntervalTimeout = MAXDWORD;
        if (!SetCommTimeouts(handle, &timeouts)) port_error("Configure serial read timeouts");
        // An adapter can ignore the queue-size suggestion. Do not purge the
        // receive queue: it may already contain ESP-OS startup output.
        SetupComm(handle, 65536, 1024);
    }

    std::ptrdiff_t read(char* buffer, std::size_t capacity, const std::atomic_bool& stop)
    {
        DWORD errors = 0;
        COMSTAT status{};
        if (!ClearCommError(handle, &errors, &status)) {
            if (stop.load()) return 0;
            port_error("Read serial device status");
        }
        DWORD bytes = 0;
        if (!ReadFile(handle, buffer, static_cast<DWORD>(capacity), &bytes, nullptr)) {
            if (stop.load()) return 0;
            port_error("Read serial port");
        }
        return static_cast<std::ptrdiff_t>(bytes);
    }
};
#else
speed_t native_baud(unsigned baud)
{
    switch (baud) {
    case 1200: return B1200;
    case 2400: return B2400;
    case 4800: return B4800;
    case 9600: return B9600;
    case 19200: return B19200;
    case 38400: return B38400;
    case 57600: return B57600;
    case 115200: return B115200;
#ifdef B230400
    case 230400: return B230400;
#endif
#ifdef B460800
    case 460800: return B460800;
#endif
#ifdef B921600
    case 921600: return B921600;
#endif
    default: throw std::invalid_argument("This platform does not support the selected serial baud rate.");
    }
}

[[noreturn]] void port_error(const char* operation, int error = errno)
{
    throw std::system_error(error, std::generic_category(), operation);
}

struct SerialPort {
    int handle = -1;
    termios previous{};
    bool configured = false;
    bool exclusive = false;
    explicit SerialPort(const std::string& name)
    {
        int flags = O_RDWR | O_NOCTTY | O_NONBLOCK;
#ifdef O_CLOEXEC
        // A Build can launch child processes while the monitor is connected.
        // Set close-on-exec atomically so those tools cannot retain this port.
        flags |= O_CLOEXEC;
#endif
        handle = ::open(name.c_str(), flags);
        if (handle < 0) port_error("Open serial port");
#ifndef O_CLOEXEC
        const auto descriptor_flags = ::fcntl(handle, F_GETFD);
        if (descriptor_flags < 0 || ::fcntl(handle, F_SETFD, descriptor_flags | FD_CLOEXEC) < 0) {
            const auto error = errno;
            ::close(handle);
            handle = -1;
            port_error("Protect serial descriptor from child processes", error);
        }
#endif
    }
    ~SerialPort()
    {
        if (handle < 0) return;
        if (configured) {
            // Restore the prior terminal settings except hangup-on-close,
            // which could deliberately change modem lines/reset the board.
            auto restore = previous;
            restore.c_cflag &= ~HUPCL;
            ::tcsetattr(handle, TCSANOW, &restore);
        }
#ifdef TIOCNXCL
        if (exclusive) ::ioctl(handle, TIOCNXCL);
#endif
        ::close(handle);
    }
    SerialPort(const SerialPort&) = delete;
    SerialPort& operator=(const SerialPort&) = delete;

    void configure(unsigned baud)
    {
        if (::tcgetattr(handle, &previous) != 0) port_error("Read serial terminal configuration");
#ifdef TIOCEXCL
        if (::ioctl(handle, TIOCEXCL) == 0) exclusive = true;
        else if (errno != ENOTTY && errno != EINVAL) port_error("Acquire serial port exclusively");
#endif
        auto state = previous;
        state.c_iflag &= ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL | IXON | IXOFF);
#ifdef IXANY
        state.c_iflag &= ~IXANY;
#endif
        state.c_oflag &= ~OPOST;
        state.c_lflag &= ~(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
        state.c_cflag &= ~(CSIZE | PARENB | CSTOPB | HUPCL);
#ifdef CRTSCTS
        state.c_cflag &= ~CRTSCTS;
#endif
#ifdef CDTR_IFLOW
        state.c_cflag &= ~CDTR_IFLOW;
#endif
#ifdef CDSR_OFLOW
        state.c_cflag &= ~CDSR_OFLOW;
#endif
#ifdef CCAR_OFLOW
        state.c_cflag &= ~CCAR_OFLOW;
#endif
        state.c_cflag |= CS8 | CLOCAL | CREAD;
        state.c_cc[VMIN] = 0;
        state.c_cc[VTIME] = 0;
        const auto speed = native_baud(baud);
        if (::cfsetispeed(&state, speed) != 0 || ::cfsetospeed(&state, speed) != 0)
            port_error("Select serial baud rate");
        configured = true;
        if (::tcsetattr(handle, TCSANOW, &state) != 0) port_error("Configure serial baud rate and 8N1");
    }

    std::ptrdiff_t read(char* buffer, std::size_t capacity, const std::atomic_bool& stop)
    {
        pollfd event{handle, POLLIN, 0};
        const auto ready = ::poll(&event, 1, 50);
        if (ready < 0) {
            if (errno == EINTR || stop.load()) return 0;
            port_error("Wait for serial input");
        }
        if (!ready || stop.load()) return 0;
        if (event.revents & POLLNVAL) return -1;
        const auto bytes = ::read(handle, buffer, capacity);
        if (bytes > 0) return bytes;
        if (bytes < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
            if (event.revents & (POLLHUP | POLLERR) || errno == EIO) return -1;
            if (stop.load()) return 0;
            port_error("Read serial port");
        }
        return event.revents & (POLLHUP | POLLERR) ? -1 : 0;
    }
};
#endif
} // namespace

const std::vector<unsigned>& serial_baud_rates()
{
    static const std::vector<unsigned> rates{
        1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200,
#if defined(_WIN32) || defined(B230400)
        230400,
#endif
#if defined(_WIN32) || defined(B460800)
        460800,
#endif
#if defined(_WIN32) || defined(B921600)
        921600,
#endif
    };
    return rates;
}

namespace detail {
void receive_serial(std::function<std::ptrdiff_t(char*, std::size_t)> reader,
                    std::function<void(const std::string&)> received,
                    std::function<void()> connected,
                    const std::atomic_bool& stop)
{
    if (stop.load()) return;
    if (connected) connected();
    std::array<char, 4096> buffer{};
    while (!stop.load()) {
        const auto bytes = reader(buffer.data(), buffer.size());
        if (bytes < 0) {
            if (stop.load()) return;
            throw std::runtime_error("Serial port disconnected.");
        }
        if (static_cast<std::size_t>(bytes) > buffer.size())
            throw std::runtime_error("Serial reader returned an invalid byte count.");
        if (bytes > 0) {
            if (received) received(std::string(buffer.data(), static_cast<std::size_t>(bytes)));
        } else if (!stop.load()) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
}
} // namespace detail

void monitor_serial(const SerialMonitorOptions& options,
                    std::function<void(const std::string&)> received,
                    std::function<void()> connected,
                    const std::atomic_bool& stop)
{
    validate(options);
#ifdef _WIN32
    const auto name = port_name(options.device);
#else
    const auto& name = options.device;
#endif
    if (stop.load()) return;
    SerialPort port(name);
    port.configure(options.baud);
    detail::receive_serial([&](char* buffer, std::size_t capacity) { return port.read(buffer, capacity, stop); },
                           std::move(received), std::move(connected), stop);
}

} // namespace espos::creator
