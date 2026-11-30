#include <espos/Diagnostics.h>
// Application retains ownership of the dump destination and any authentication.
espos::diagnostics::Result copyCrashChunk(std::size_t offset, void *buffer, std::size_t length) {
    return espos::diagnostics::readCoreDump(offset, buffer, length);
}
void sampleAfterApplicationProgress() {
    espos::diagnostics::poll();
    // Feed only when configured with an explicit subscription and progress passed.
    (void)espos::diagnostics::feedWatchdog();
}
