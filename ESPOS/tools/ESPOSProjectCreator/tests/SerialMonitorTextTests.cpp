#include "SerialMonitorText.h"

#include <iostream>
#include <stdexcept>
#include <string>

using espos::creator::SerialMonitorText;
namespace {
void check(bool condition, const char* message) { if (!condition) throw std::runtime_error(message); }

void test_esp_os_output()
{
    SerialMonitorText output;
    const std::string bytes = "\x1b[0;32mI (1123) ESP-OS: ESP_OS_READY\x1b[0m\r\n";
    for (char byte : bytes) output.append(std::string(1, byte));
    check(output.text() == "I (1123) ESP-OS: ESP_OS_READY\n", "ESP-OS colors/CRLF were not removed across byte reads");
    output.append("10%\r20%\r100%\n\tready\n");
    check(output.text().find("10%\n20%\n100%\n\tready\n") != std::string::npos,
          "Carriage-return progress did not remain a readable transcript");
}

void test_unicode_chunks()
{
    const std::string expected = u8"Straße Ελληνικά café 😀\n";
    for (std::size_t split = 0; split <= expected.size(); ++split) {
        SerialMonitorText output;
        output.append(expected.substr(0, split));
        output.append(expected.substr(split));
        check(output.text() == expected, "UTF-8 changed when a read split a code point");
    }
    SerialMonitorText output;
    for (char byte : expected) output.append(std::string(1, byte));
    check(output.text() == expected, "One-byte reads changed UTF-8");
    output.clear();
    output.append("\xf0\x9f");
    check(output.text().empty(), "An incomplete UTF-8 code point was displayed early");
    output.append("\x98\x80");
    check(output.text() == u8"😀", "A partial UTF-8 code point was not completed");
}

void test_invalid_and_control_bytes()
{
    SerialMonitorText output;
    output.append(std::string("a\0b\x01\x08\x7f", 7));
    output.append("\xc2\x85"); // Encoded C1 control is not display text.
    check(output.text() == "ab", "Non-display controls reached the transcript");
    output.append("\xff\xc0\xaf");
    check(output.text() == std::string("ab") + u8"���", "Invalid UTF-8 bytes were not replaced");
    output.append("\xe2");
    output.append("X");
    check(output.text() == std::string("ab") + u8"����X", "A broken UTF-8 prefix consumed the next ASCII character");
    output.append("\xed\xa0\x80\xf4\x90\x80\x80\xe0\x80\x80");
    check(output.text() == std::string("ab") + u8"����X���", "Surrogate/out-of-range/overlong UTF-8 was accepted");
}

void test_crlf_and_escapes()
{
    SerialMonitorText output;
    output.append("first\r");
    output.append("\nsecond\r\x1b[32m");
    output.append("\nthird\n");
    check(output.text() == "first\nsecond\nthird\n", "Split CRLF or zero-width ANSI caused extra lines");
    output.append("\x1b]0;private window title\x07visible");
    output.append("\x1b]8;;https://example.invalid\x1b");
    output.append("\\link\x1b]8;;\x1b\\");
    output.append("\x1bPdiscarded DCS\x1b\\end\x1b(B!");
    check(output.text() == "first\nsecond\nthird\nvisiblelinkend!", "OSC/DCS/charset escapes leaked into text");
    output.append("\x1b[?25l\x1b[2K\x1b[Hdone");
    check(output.text().find("!done") != std::string::npos, "CSI cursor commands leaked into text");
}

void test_bounds_and_clear()
{
    SerialMonitorText lines(12);
    lines.append("first\nsecond\nthird");
    check(lines.text() == "second\nthird", "Trimming discarded an intact line that fits");
    lines.append("\nfourth");
    check(lines.text() == "third\nfourth", "Trimming did not keep the latest whole lines");

    SerialMonitorText unicode(5);
    unicode.append(u8"a😀é");
    check(unicode.text() == u8"é", "Trimming cut through a UTF-8 code point");
    SerialMonitorText tiny(1);
    tiny.append(u8"😀");
    check(tiny.text().empty(), "A code point larger than the view limit escaped the bound");
    tiny.append("OK");
    check(tiny.text() == "K", "Tiny bound did not keep the latest text");

    SerialMonitorText output(32);
    output.append(std::string(1024 * 1024, 'x'));
    check(output.text() == std::string(32, 'x'), "A long line exceeded the transcript bound");
    output.append("\x1b]");
    output.append(std::string(1024 * 1024, 'z'));
    check(output.text() == std::string(32, 'x'), "An endless OSC payload was accumulated or displayed");
    output.append("\x1b\\\nready");
    check(output.text() == "ready", "OSC termination did not recover or trim complete lines");
    output.append("\xf0\x9f\x1b[");
    output.clear();
    output.append("plain\r");
    output.clear();
    output.append("\ntext");
    check(output.text() == "\ntext", "Clear did not reset pending UTF-8/ANSI/CR state");
    SerialMonitorText disabled(0);
    disabled.append(u8"text 😀\x1b[31mtext");
    check(disabled.text().empty(), "A zero-sized transcript retained data");

    SerialMonitorText gap;
    gap.append("history\n\xf0\x9f");
    gap.reset_stream();
    gap.append("after gap\n\x1b]unfinished title");
    gap.reset_stream();
    gap.append("visible\r");
    gap.reset_stream();
    gap.append("\nnew stream");
    check(gap.text() == "history\nafter gap\nvisible\n\nnew stream",
          "Stream reset did not retain history or reset UTF-8/ANSI/CR parsing");
}
}

int main()
{
    try {
        test_esp_os_output();
        test_unicode_chunks();
        test_invalid_and_control_bytes();
        test_crlf_and_escapes();
        test_bounds_and_clear();
        std::cout << "Serial monitor UTF-8, ANSI, controls, line endings and bounded-view tests passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Serial monitor text test failed: " << error.what() << '\n';
        return 1;
    }
}
