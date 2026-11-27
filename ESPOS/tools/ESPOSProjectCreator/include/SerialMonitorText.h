#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace espos::creator {

// Converts a byte stream into a bounded, plain UTF-8 transcript. Parser state
// survives append calls so reads may split Unicode or ANSI sequences anywhere.
// Use from one thread; the serial worker should queue bytes for the UI thread.
class SerialMonitorText {
public:
    explicit SerialMonitorText(std::size_t limit = 131072);
    void append(const std::string& bytes);
    void clear();
    // Recover after dropped input without discarding the displayed transcript.
    void reset_stream();
    const std::string& text() const;

private:
    enum class Escape { None, Start, Intermediate, Csi, Osc, OscEnd, String, StringEnd };
    void consume(unsigned char byte);
    void escape_byte(unsigned char byte);
    void emit(const char* data, std::size_t size);
    void replacement();
    void trim();
    void reset_utf8();

    std::size_t limit_;
    std::string text_, utf8_;
    std::uint32_t codepoint_ = 0, minimum_ = 0;
    unsigned expected_ = 0;
    Escape escape_ = Escape::None;
    bool last_cr_ = false;
};

} // namespace espos::creator
