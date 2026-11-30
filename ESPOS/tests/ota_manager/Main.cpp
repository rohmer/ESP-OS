#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <espos/OtaManager.h>
#include <thread>
using namespace espos::ota;
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x)) {                                                                                \
            std::fprintf(stderr, "line %d: %s\n", __LINE__, #x);                                   \
            std::exit(1);                                                                          \
        }                                                                                          \
    } while (0)
struct Fake {
    int opens{}, steps{}, finishes{}, aborts{}, healthy{};
    bool pending{};
    Result stepResult = Result::Ok;
    std::atomic<bool> block{}, entered{}, release{};
} fake;
Result open(void *p, const Config &, const Request &) {
    auto &f = *static_cast<Fake *>(p);
    ++f.opens;
    f.entered = true;
    while (f.block && !f.release)
        std::this_thread::yield();
    return Result::Ok;
}
Result step(void *p, std::size_t &n, std::size_t &size, bool &complete) {
    auto &f = *static_cast<Fake *>(p);
    ++f.steps;
    n = std::size_t(f.steps) * 512;
    size = 1024;
    complete = f.steps >= 2;
    return f.stepResult;
}
Result finish(void *p) {
    ++static_cast<Fake *>(p)->finishes;
    return Result::Ok;
}
void abort(void *p) { ++static_cast<Fake *>(p)->aborts; }
Result healthy(void *p) {
    auto &f = *static_cast<Fake *>(p);
    ++f.healthy;
    f.pending = false;
    return Result::Ok;
}
bool pending(void *p) { return static_cast<Fake *>(p)->pending; }
int main() {
    Backend b{&fake, true, true, open, step, finish, abort, healthy, pending};
    Config c{};
    b.signatureVerification = false;
    CHECK(begin(c, &b) == Result::Ok);
    CHECK(request({"https://example.test/fw.bin"}) == Result::SecurityPolicy && fake.opens == 0);
    CHECK(stop() == Result::Ok);
    b.signatureVerification = true;
    b.validPartitions = false;
    CHECK(begin(c, &b) == Result::InvalidPartitions);
    b.validPartitions = true;
    CHECK(!validHttpsUrl("http://example.test/fw.bin") &&
          !validHttpsUrl("https://user:secret@example.test/fw.bin") && !validHttpsUrl("https://") &&
          !validHttpsUrl("https://example.test/a\n"));
    CHECK(validHttpsUrl("https://example.test/fw.bin"));
    CHECK(!validVersion("1", "1", nullptr, false) && !validVersion("2", "1", "3", false) &&
          validVersion("2", "1", "2", false));
    fake.pending = true;
    CHECK(begin(c, &b) == Result::Ok);
    CHECK(fake.opens == 0 && status().pendingValidation);
    CHECK(request({"https://example.test/fw.bin", "2"}) == Result::ImageRejected);
    CHECK(markApplicationHealthy() == Result::Ok && !status().pendingValidation);
    CHECK(request({"https://example.test/fw.bin", "2"}) == Result::Ok);
    CHECK(request({"https://example.test/other"}) == Result::Busy);
    for (int i = 0; i < 4; ++i)
        poll();
    CHECK(status().state == State::ReadyToReboot && fake.finishes == 1 &&
          status().bytesRead == 1024);
    CHECK(request({"https://example.test/fw.bin"}) == Result::Ok);
    poll();
    cancel();
    poll();
    CHECK(status().state == State::Cancelled && fake.aborts == 1);
    CHECK(stop() == Result::Ok);
    fake.block = true;
    fake.entered = false;
    fake.release = false;
    CHECK(begin(c, &b) == Result::Ok);
    CHECK(request({"https://example.test/fw.bin"}) == Result::Ok);
    std::thread worker([] { poll(); });
    while (!fake.entered)
        std::this_thread::yield();
    CHECK(stop(0) == Result::Timeout);
    CHECK(begin(c, &b) == Result::Busy);
    fake.release = true;
    worker.join();
    CHECK(stop() == Result::Ok && fake.aborts == 2);
    fake.block = false;
    fake.stepResult = Result::ImageRejected;
    CHECK(begin(c, &b) == Result::Ok);
    CHECK(request({"https://example.test/fw.bin"}) == Result::Ok);
    poll();
    poll();
    CHECK(status().state == State::Failed && fake.finishes == 1 && fake.aborts == 3);
    CHECK(stop() == Result::Ok);
    std::puts("OTA: TLS/signature/partition policies, health gate, streaming, cancel, retained "
              "timeout and failure cleanup passed");
}
