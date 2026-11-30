#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <espos/RuntimeSettings.h>
using namespace espos::settings;
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x)) {                                                                                \
            std::fprintf(stderr, "line %d: %s\n", __LINE__, #x);                                   \
            std::exit(1);                                                                          \
        }                                                                                          \
    } while (0)
static MemoryBackend memory;
static bool migration(const char *, std::uint16_t from, std::uint16_t to, Format, void *data,
                      std::size_t &n, std::size_t, void *) {
    CHECK(from == 1 && to == 2);
    const char *text = "{\"port\":8883}";
    n = std::strlen(text);
    std::memcpy(data, text, n);
    return true;
}
int main() {
    RecordInfo initial{};
    CHECK(read("mqtt", nullptr, 0, initial) == Result::NotStarted);
    auto backend = memory.backend();
    Config cfg{};
    cfg.backend = &backend;
    cfg.requireEncrypted = true;
    CHECK(begin(cfg) == Result::EncryptionRequired);
    cfg.requireEncrypted = false;
    CHECK(begin(cfg) == Result::Ok);
    CHECK(!validKey("../secrets") && !validKey("0123456789012345") && validKey("mqtt"));
    CHECK(write("mqtt", "{bad}", 5, 1) == Result::InvalidArgument);
    CHECK(write("mqtt", "{\"port\":1883}", 13, 1) == Result::Ok);
    CHECK(write("mqtt", "\"password\"", 10, 1, Format::Json, true) == Result::Ok);
    char output[128]{};
    RecordInfo info{};
    CHECK(read("mqtt", output, 1, info) == Result::TooLarge && info.length == 13);
    CHECK(read("mqtt", output, sizeof output, info) == Result::Ok && info.schemaVersion == 1 &&
          !std::memcmp(output, "{\"port\":1883}", 13));
    memory.failNextWrite();
    CHECK(write("mqtt", "{}", 2, 2) == Result::StorageError);
    CHECK(read("mqtt", output, sizeof output, info) == Result::Ok && info.schemaVersion == 1);
    CHECK(migrate("mqtt", 2, migration) == Result::Ok);
    CHECK(read("mqtt", output, sizeof output, info) == Result::Ok && info.schemaVersion == 2 &&
          !std::memcmp(output, "{\"port\":8883}", 13));
    CHECK(migrate("mqtt", 1, migration) == Result::Unsupported);
    CHECK(factoryReset() == Result::Ok);
    CHECK(read("mqtt", output, sizeof output, info) == Result::NotFound);
    CHECK(read("mqtt", output, sizeof output, info, true) == Result::Ok);
    CHECK(write("blob", "abc", 3, 7, Format::Binary) == Result::Ok);
    memory.corrupt("blob");
    CHECK(read("blob", output, sizeof output, info) == Result::Corrupt);
    CHECK(factoryReset(true) == Result::Ok);
    CHECK(read("mqtt", output, sizeof output, info, true) == Result::NotFound);
    stop();
    CHECK(begin(cfg) == Result::Ok);
    CHECK(write("mqtt", "{}", 2, 1) == Result::Ok);
    stop();
    CHECK(begin(cfg) == Result::Ok);
    CHECK(read("mqtt", output, sizeof output, info) == Result::Ok);
    stop();
    std::puts("runtime settings: validation, atomic replacement, migration, credential isolation, "
              "CRC and restart passed");
}
