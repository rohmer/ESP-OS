#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <espos/Diagnostics.h>
using namespace espos::diagnostics;
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x)) {                                                                                \
            std::fprintf(stderr, "line %d: %s\n", __LINE__, #x);                                   \
            std::exit(1);                                                                          \
        }                                                                                          \
    } while (0)
struct Fake {
    int samples{}, subscribes{}, feeds{}, unsubscribes{}, erases{};
    bool fail{};
} fake;
Result sample(void *p, Snapshot &s) {
    auto &f = *static_cast<Fake *>(p);
    ++f.samples;
    s.freeHeap = 1234;
    s.minimumFreeHeap = 900;
    s.freePsram = 8000;
    s.resetReason = 4;
    return Result::Ok;
}
Result subscribe(void *p) {
    ++static_cast<Fake *>(p)->subscribes;
    return Result::Ok;
}
Result feed(void *p) {
    ++static_cast<Fake *>(p)->feeds;
    return Result::Ok;
}
Result unsubscribe(void *p) {
    auto &f = *static_cast<Fake *>(p);
    if (f.fail)
        return Result::SdkError;
    ++f.unsubscribes;
    return Result::Ok;
}
Result size(void *, std::size_t &n) {
    n = 32;
    return Result::Ok;
}
Result read(void *, std::size_t offset, void *out, std::size_t n) {
    std::memset(out, static_cast<int>(offset), n);
    return Result::Ok;
}
Result erase(void *p) {
    ++static_cast<Fake *>(p)->erases;
    return Result::Ok;
}
int main() {
    Backend backend{&fake, sample, subscribe, feed, unsubscribe, size, read, erase};
    CHECK(begin({}, &backend) == Result::Ok);
    poll();
    CHECK(fake.samples == 2 && fake.feeds == 0 && fake.subscribes == 0);
    CHECK(snapshot().freeHeap == 1234 && snapshot().minimumFreeHeap == 900);
    CHECK(feedWatchdog() == Result::Unsupported);
    char out[64]{};
    CHECK(readCoreDump(1, out, 16) == Result::Ok && out[0] == 1);
    CHECK(readCoreDump(30, out, 3) == Result::InvalidArgument);
    CHECK(readCoreDump(0, out, 1025) == Result::TooLarge);
    CHECK(fake.erases == 0);
    stop();
    Config c{};
    c.watchdog = WatchdogPolicy::User;
    CHECK(begin(c, &backend) == Result::Ok);
    poll();
    CHECK(fake.subscribes == 1 && fake.feeds == 0);
    CHECK(feedWatchdog() == Result::Ok && fake.feeds == 1);
    fake.fail = true;
    stop();
    CHECK(feedWatchdog() == Result::Ok);
    fake.fail = false;
    stop();
    CHECK(fake.unsubscribes == 1);
    CHECK(feedWatchdog() == Result::NotStarted);
    CHECK(begin({}, &backend) == Result::Ok);
    CHECK(eraseCoreDump() == Result::Ok && fake.erases == 1);
    stop();
    std::puts("diagnostics: heap sample, explicit watchdog policy, retained failed stop and "
              "bounded crash reads passed");
}
