#include "Test.h"
#include <array>
#include <memory>
#include <string>
using namespace std::chrono_literals;
int main(int argc,char** argv) {
    if(argc>1 && std::string(argv[1])=="self-destruct") {
        Aspect owner;CHECK(owner.init());CHECK(owner.add("self",[]{}));
        owner.onReady([&]{
            std::puts("ASPECT_EXPECTED_SELF_DESTRUCT_BEGIN");std::fflush(stdout);
            owner.~Aspect();
            std::puts("ASPECT_SELF_DESTRUCT_RETURNED");std::fflush(stdout);
        });
        CHECK(owner.start());std::this_thread::sleep_for(2s);return 2;
    }
    {
        Aspect owner;CHECK(owner.init());CHECK(owner.add("app",[]{}));std::atomic<bool> done{false};
        owner.onReady([&]{
            CHECK(owner.end(1).status==AspectStatus::Busy);
            CHECK(owner.getDiagnostics().state==AspectState::Ready);
            CHECK(owner.pause("callback"));CHECK(owner.isPaused());CHECK(owner.resume());done=true;
        });
        CHECK(owner.start());CHECK(test::wait([&]{return done.load();}));CHECK(owner.stop());
        CHECK(test::state(owner,AspectState::Stopped));CHECK(owner.end());
    }
    {
        Aspect owner;CHECK(owner.init());std::atomic<bool> entered{false},release{false};
        owner.add("blocked",[&]{entered=true;while(!release)std::this_thread::sleep_for(1ms);});
        CHECK(owner.start());CHECK(test::wait([&]{return entered.load();}));
        CHECK(owner.end(5).status==AspectStatus::Timeout);CHECK(owner.start().status==AspectStatus::Busy);
        release=true;CHECK(owner.end(2000));CHECK(owner.state()==AspectState::Ended);
    }
    {
        Aspect owner;CHECK(owner.init());std::atomic<bool> entered{false},release{false};
        owner.add("blocked",[&]{entered=true;while(!release)std::this_thread::sleep_for(1ms);});
        CHECK(owner.start());CHECK(test::wait([&]{return entered.load();}));
        AspectResult joined;std::thread joiner([&]{joined=owner.end(2000);});
        CHECK(test::wait([&]{return owner.pause().status==AspectStatus::Busy;}));
        CHECK(owner.end(1).status==AspectStatus::Busy);release=true;joiner.join();CHECK(joined);
    }
    {
        Aspect owner;CHECK(owner.init());std::atomic<unsigned> observed{0};
        auto token=std::make_shared<int>(42);std::weak_ptr<int> weak=token;
        owner.onChange([&,token](AspectChange change){
            CHECK(*token==42);
            if(change.state==AspectState::Booting){owner.onChange([&](AspectChange){++observed;});}
        });
        token.reset();owner.add("app",[]{});CHECK(owner.start());CHECK(test::state(owner,AspectState::Ready));
        CHECK(test::wait([&]{return weak.expired();}));CHECK(observed>0);CHECK(owner.end());
    }
    {
        Aspect owner;AspectConfig config;config.defaultGroupTimeoutMs=5;config.conditionPollIntervalMs=1;
        CHECK(owner.init(config));std::atomic<unsigned> polls{0},failures{0};
        owner.onFailed([&](AspectResult){++failures;});
        owner.addGroup("unlimited").condition([&]{++polls;return false;},0);
        CHECK(owner.start());CHECK(test::wait([&]{return polls>=12;}));CHECK(failures==0);
        CHECK(owner.stop());CHECK(test::state(owner,AspectState::Stopped));CHECK(owner.end());
    }
    for(unsigned trial=0;trial<40;++trial) {
        {
            Aspect owner;CHECK(owner.init());owner.add("app",[]{}).start([]{},[]{});
            CHECK(owner.start());CHECK(test::state(owner,AspectState::Ready));
            std::array<std::thread,4> controllers;
            for(auto& thread:controllers)thread=std::thread([&]{
                for(unsigned i=0;i<100;++i){(void)owner.pause("race");(void)owner.resume();(void)owner.stop();(void)owner.start();(void)owner.getDiagnostics();}
            });
            CHECK(owner.end(2000));for(auto& thread:controllers)thread.join();
            CHECK(owner.state()==AspectState::Ended);
        }
        test::clean();
    }
    return test::done("callbacks-timeout-retry-single-joiner-40-control-races");
}
