#include "StartupProgress.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <utility>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr,"PROGRESS_FAIL %d: %s\n",__LINE__,#x); std::exit(1); } } while (0)
namespace {
aspect::AspectChange starting(const char* node, const char* message = "starting step") {
    aspect::AspectChange change;
    change.state = aspect::AspectState::Starting;
    change.nodeType = aspect::AspectNodeType::Step;
    change.nodeName = node;
    change.isStarting = true;
    change.message = message;
    return change;
}
}
void progress_contract() {
    espos::startup::StartupProgress progress;
    progress.reset(9);
    auto status = progress.snapshot();
    CHECK(status.percent == 0 && !status.failed && std::strstr(status.text.data(),"Preparing"));
    const auto revision = status.revision;
    aspect::AspectChange initializing;
    initializing.state = aspect::AspectState::Booting;
    initializing.isBooting = true;
    initializing.nodeName = "wifi";
    progress.observe(initializing,0);
    CHECK(progress.snapshot().revision == revision); // Init callbacks are inert.
    progress.observe(starting("storage"),3);
    status = progress.snapshot();
    CHECK(status.percent == 33 && std::strstr(status.text.data(),"Starting Filesystem"));
    progress.observe(starting("storage.settled","waiting for group"),4);
    status = progress.snapshot();
    CHECK(status.percent == 44 && std::strstr(status.text.data(),"Waiting for Filesystem"));
    char borrowed_name[] = "wifi.ready";
    char borrowed_message[] = "ESP_ERR_NOT_SUPPORTED";
    auto error = starting(borrowed_name);
    error.hasError = true;
    error.result = {false,aspect::AspectStatus::CallbackFailed,borrowed_message};
    progress.observe(error,4);
    borrowed_name[0]='X'; borrowed_message[0]='X';
    status = progress.snapshot();
    CHECK(status.failed && std::strstr(status.text.data(),"Wi-Fi failed: ESP_ERR_NOT_SUPPORTED"));
    aspect::AspectChange rollback;
    rollback.state = aspect::AspectState::Stopping;
    rollback.isStopping = true;
    progress.observe(rollback,1);
    CHECK(progress.snapshot().text == status.text && progress.snapshot().percent == 44);
    // Optional failures may be accepted; a forward-start event resumes progress.
    progress.observe(starting("application"),6);
    CHECK(!progress.snapshot().failed && progress.snapshot().percent == 66);
    progress.observe(starting("my custom service"),2);
    CHECK(progress.snapshot().percent == 66 && std::strstr(progress.snapshot().text.data(),"my custom service"));
    aspect::AspectChange paused;
    paused.state=aspect::AspectState::Paused; paused.isPaused=true;
    progress.observe(paused,2);
    CHECK(progress.snapshot().percent == 66 && std::strstr(progress.snapshot().text.data(),"paused"));
    progress.observe(starting("application.ready","service ready"),std::numeric_limits<std::size_t>::max());
    CHECK(progress.snapshot().percent == 99); // Only global readiness can show100.
    progress.complete();
    CHECK(progress.snapshot().percent == 100 && !progress.snapshot().failed);
    progress.reset(0);
    progress.observe(starting("x"),999);
    CHECK(progress.snapshot().percent == 0);
    progress.fail(nullptr);
    CHECK(progress.snapshot().failed && std::strstr(progress.snapshot().text.data(),"failed"));
    progress.reset(std::numeric_limits<std::size_t>::max());
    progress.observe(starting("x"),std::numeric_limits<std::size_t>::max());
    CHECK(progress.snapshot().percent == 99);
    char long_text[500]; std::memset(long_text,'a',sizeof(long_text)-1);long_text[sizeof(long_text)-1]=0;
    progress.fail(long_text);
    CHECK(progress.snapshot().failed && progress.snapshot().text.back() == 0);
    CHECK(std::strlen(progress.snapshot().text.data()) == progress.snapshot().text.size()-1);
    progress.complete();
    CHECK(!progress.snapshot().failed && progress.snapshot().percent == 100);
    progress.reset(3);
    progress.observe(starting("sntp"),1);
    CHECK(progress.snapshot().percent == 33 && std::strstr(progress.snapshot().text.data(),"Starting Time synchronization"));
    progress.observe(starting("network.services"),2);
    CHECK(progress.snapshot().percent == 66 && std::strstr(progress.snapshot().text.data(),"Starting Network services"));
    progress.observe(starting("mqtt"),2);
    CHECK(std::strstr(progress.snapshot().text.data(),"Starting MQTT Agent"));
    for(const auto& item:std::array<std::pair<const char*,const char*>,7>{{
        {"settings","Runtime settings"},{"diagnostics","Diagnostics"},{"state","Application state"},
        {"http","Admin API"},{"mdns","Local discovery"},{"ota","Update manager"},{"outbox","MQTT outbox"}}}) {
        progress.observe(starting(item.first),1);
        CHECK(std::strstr(progress.snapshot().text.data(),item.second));
    }
    std::puts("BOOT_PROGRESS_OK");
}
