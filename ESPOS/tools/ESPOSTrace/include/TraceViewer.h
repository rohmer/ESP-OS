#pragma once
#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>

namespace espos::trace {
class TraceViewer {
public:
    TraceViewer(std::string serial_port = {}, unsigned baud = 115200);
    ~TraceViewer();
    TraceViewer(const TraceViewer&) = delete;
    TraceViewer& operator=(const TraceViewer&) = delete;
    bool load(const std::filesystem::path& path);
    void demo();
    void poll();
    void connect_qemu(unsigned port);
    void prefill_qemu_port(unsigned port);
    void disconnect();
    std::string capture_error() const;
    void verify_interactions();
    std::size_t event_count() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
