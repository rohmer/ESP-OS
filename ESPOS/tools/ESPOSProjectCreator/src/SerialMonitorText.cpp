#include "SerialMonitorText.h"

#include <algorithm>

namespace espos::creator {

SerialMonitorText::SerialMonitorText(std::size_t limit) : limit_(limit) {}

const std::string& SerialMonitorText::text() const { return text_; }

void SerialMonitorText::clear()
{
    text_.clear();
    reset_stream();
}

void SerialMonitorText::reset_stream()
{
    reset_utf8();
    escape_ = Escape::None;
    last_cr_ = false;
}

void SerialMonitorText::reset_utf8()
{
    utf8_.clear();
    expected_ = 0;
    codepoint_ = minimum_ = 0;
}

void SerialMonitorText::emit(const char* data, std::size_t size)
{
    if (!limit_) return;
    text_.append(data, size);
    // Avoid front-erasing the entire transcript for every incoming byte in a
    // large read. The temporary slack is capped regardless of input length.
    const auto slack = std::max<std::size_t>(64, std::min<std::size_t>(limit_ / 8, 16384));
    if (text_.size() > limit_ && text_.size() - limit_ > slack) trim();
}

void SerialMonitorText::replacement()
{
    emit("\xef\xbf\xbd", 3);
    last_cr_ = false;
}

void SerialMonitorText::trim()
{
    if (text_.size() <= limit_) return;
    std::size_t first = text_.size() - limit_;
    // Advancing over continuation bytes keeps the retained view valid UTF-8,
    // even if the byte limit is smaller than the newest code point.
    while (first < text_.size() && (static_cast<unsigned char>(text_[first]) & 0xc0) == 0x80) ++first;
    if (first && first < text_.size() && text_[first - 1] != '\n') {
        const auto line = text_.find('\n', first);
        if (line != std::string::npos && line + 1 < text_.size()) first = line + 1;
    }
    text_.erase(0, first);
}

void SerialMonitorText::escape_byte(unsigned char byte)
{
    // No payload is accumulated for control sequences: an unfinished or huge
    // OSC/DCS title uses the same constant parser state as a short one.
    switch (escape_) {
    case Escape::Start:
        if (byte == '[') escape_ = Escape::Csi;
        else if (byte == ']') escape_ = Escape::Osc;
        else if (byte == 'P' || byte == 'X' || byte == '^' || byte == '_') escape_ = Escape::String;
        else if (byte >= 0x20 && byte <= 0x2f) escape_ = Escape::Intermediate;
        else if (byte != 0x1b) escape_ = Escape::None;
        break;
    case Escape::Intermediate:
        if (byte == 0x1b) escape_ = Escape::Start;
        else if (byte < 0x20 || byte > 0x2f) escape_ = Escape::None;
        break;
    case Escape::Csi:
        if (byte == 0x1b) escape_ = Escape::Start;
        else if ((byte >= 0x40 && byte <= 0x7e) || byte == 0x18 || byte == 0x1a) escape_ = Escape::None;
        break;
    case Escape::Osc:
        if (byte == 0x07 || byte == 0x18 || byte == 0x1a) escape_ = Escape::None;
        else if (byte == 0x1b) escape_ = Escape::OscEnd;
        break;
    case Escape::String:
        if (byte == 0x18 || byte == 0x1a) escape_ = Escape::None;
        else if (byte == 0x1b) escape_ = Escape::StringEnd;
        break;
    case Escape::OscEnd:
        if (byte == '\\' || byte == 0x07 || byte == 0x18 || byte == 0x1a) escape_ = Escape::None;
        else if (byte != 0x1b) escape_ = Escape::Osc;
        break;
    case Escape::StringEnd:
        if (byte == '\\' || byte == 0x18 || byte == 0x1a) escape_ = Escape::None;
        else if (byte != 0x1b) escape_ = Escape::String;
        break;
    case Escape::None:
        break;
    }
}

void SerialMonitorText::consume(unsigned char byte)
{
    if (escape_ != Escape::None) { escape_byte(byte); return; }
    if (expected_) {
        if ((byte & 0xc0) == 0x80) {
            utf8_.push_back(static_cast<char>(byte));
            codepoint_ = (codepoint_ << 6) | (byte & 0x3f);
            if (utf8_.size() != expected_) return;
            if (codepoint_ < minimum_ || codepoint_ > 0x10ffff ||
                (codepoint_ >= 0xd800 && codepoint_ <= 0xdfff)) replacement();
            else if (!(codepoint_ >= 0x80 && codepoint_ <= 0x9f)) {
                emit(utf8_.data(), utf8_.size());
                last_cr_ = false;
            }
            reset_utf8();
            return;
        }
        // The non-continuation byte belongs to the next character. Report the
        // incomplete sequence once, then process the current byte normally.
        reset_utf8();
        replacement();
    }
    if (byte == 0x1b) { escape_ = Escape::Start; return; }
    if (byte == '\r') { emit("\n", 1); last_cr_ = true; return; }
    if (byte == '\n') {
        if (!last_cr_) emit("\n", 1);
        last_cr_ = false;
        return;
    }
    if (byte == '\t' || (byte >= 0x20 && byte < 0x7f)) {
        const char value = static_cast<char>(byte);
        emit(&value, 1);
        last_cr_ = false;
        return;
    }
    if (byte < 0x80) return; // NUL, DEL, and other non-display controls.
    if (byte >= 0xc2 && byte <= 0xdf) { expected_ = 2; minimum_ = 0x80; codepoint_ = byte & 0x1f; }
    else if (byte >= 0xe0 && byte <= 0xef) { expected_ = 3; minimum_ = 0x800; codepoint_ = byte & 0x0f; }
    else if (byte >= 0xf0 && byte <= 0xf4) { expected_ = 4; minimum_ = 0x10000; codepoint_ = byte & 0x07; }
    else { replacement(); return; }
    utf8_.assign(1, static_cast<char>(byte));
}

void SerialMonitorText::append(const std::string& bytes)
{
    for (unsigned char byte : bytes) consume(byte);
    trim();
}

} // namespace espos::creator
