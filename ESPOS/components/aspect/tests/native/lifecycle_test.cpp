#include "Test.h"
#include <array>
#include <mutex>
#include <string>
#include <vector>
using namespace std::chrono_literals;
int main() {
    for(unsigned stage=0;stage<2;++stage)for(bool optional:{false,true}) {
        Aspect owner;CHECK(owner.init());std::mutex mutex;std::vector<std::string> events;
        auto note=[&](const char* value){std::lock_guard<std::mutex> lock(mutex);events.emplace_back(value);};
        auto node=owner.add("slow",[&]{note("init");if(stage==0)std::this_thread::sleep_for(15ms);},[&]{note("deinit");});
        node.start([&]{note("start");if(stage==1)std::this_thread::sleep_for(15ms);},[&]{note("stop");});
        if(stage==0)node.initTimeout(1);else node.startTimeout(1);
        if(optional)node.optional();
        CHECK(owner.start());CHECK(test::state(owner,optional?AspectState::Ready:AspectState::Failed));
        CHECK(owner.getDiagnostics().failedCount==1);CHECK(owner.end());
        const std::vector<std::string> expected=stage==0?std::vector<std::string>{"init","deinit"}:std::vector<std::string>{"init","start","stop","deinit"};
        CHECK(events==expected); // Successful-but-late acquisition still needs cleanup.
    }
    {
        Aspect owner;CHECK(owner.init());std::atomic<unsigned> failures{0};std::atomic<AspectStatus> status{AspectStatus::Ok};
        owner.onFailed([&](AspectResult result){status=result.status;++failures;});
        owner.add("root",[]{return false;});owner.add("dependent",[]{}).depends("root");
        CHECK(owner.start());CHECK(test::state(owner,AspectState::Failed));CHECK(test::wait([&]{return failures==1;}));
        CHECK(status==AspectStatus::CallbackFailed);CHECK(owner.end());
    }
    for(bool optional:{false,true}) {
        Aspect owner;CHECK(owner.init());std::atomic<bool> childStarted{false};
        auto gate=owner.addGroup("gate").condition([]{return false;},10).conditionPollInterval(1);
        if(optional)gate.optional();
        auto child=owner.add("child",[]{}).depends("gate").start([&]{childStarted=true;});if(optional)child.optional();
        CHECK(owner.start());CHECK(test::state(owner,optional?AspectState::Ready:AspectState::Failed));
        CHECK(!childStarted);const auto diag=owner.getDiagnostics();CHECK(diag.failedCount>=1);
        if(optional) CHECK(diag.skippedCount==1);
        CHECK(owner.end());
    }
    {
        Aspect owner;CHECK(owner.init());std::atomic<unsigned> polls{0};std::atomic<bool> started{false};
        owner.addGroup("gate").condition([&]{return ++polls>=3;},1000).conditionPollInterval(1);
        owner.add("app",[]{}).depends("gate").start([&]{CHECK(polls>=3);started=true;});
        CHECK(owner.start());CHECK(test::state(owner,AspectState::Ready));CHECK(started);CHECK(owner.end());
    }
    return test::done("timeouts-postreturn-cleanup-optional-required-gates");
}
