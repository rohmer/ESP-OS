#include "Test.h"
#include <limits>
#include <string>
#include <vector>
int main() {
    {
        Aspect owner;CHECK(owner.start().status==AspectStatus::NotInitialized);CHECK(owner.stop().status==AspectStatus::NotInitialized);
        CHECK(owner.pause().status==AspectStatus::NotInitialized);CHECK(owner.resume().status==AspectStatus::NotInitialized);
        CHECK(!owner.add("bad",[]{}));CHECK(owner.end());
    }
    for(auto capacity:{std::size_t{0},std::size_t{1},std::size_t{256},std::size_t{257},std::numeric_limits<std::size_t>::max()}) {
        {Aspect owner;AspectConfig config;config.maxNodes=capacity;CHECK(static_cast<bool>(owner.init(config))==(capacity>=1&&capacity<=256));CHECK(owner.end());}
        {Aspect owner;AspectConfig config;config.maxDependenciesPerNode=capacity;CHECK(static_cast<bool>(owner.init(config))==(capacity>=1&&capacity<=256));CHECK(owner.end());}
    }
    for(auto bytes:{0u,1u,1023u,1024u,1025u,4096u}) {
        Aspect owner;AspectConfig config;config.stackSizeBytes=bytes;
        CHECK(static_cast<bool>(owner.init(config))==(bytes>=1024&&bytes%sizeof(StackType_t)==0));CHECK(owner.end());
    }
    for(auto bytes:{aspect::MaxStackSizeBytes,aspect::MaxStackSizeBytes+4,std::numeric_limits<std::uint32_t>::max()}) {
        Aspect owner;AspectConfig config;config.stackSizeBytes=bytes;
        CHECK(static_cast<bool>(owner.init(config))==(bytes<=aspect::MaxStackSizeBytes));CHECK(owner.end());
    }
    for(unsigned priority=0;priority<27;++priority) {
        Aspect owner;AspectConfig config;config.priority=priority;
        CHECK(static_cast<bool>(owner.init(config))==(priority<configMAX_PRIORITIES));CHECK(owner.end());
    }
    {
        Aspect owner;AspectConfig config;config.maxNodes=3;config.maxDependenciesPerNode=1;CHECK(owner.init(config));
        CHECK(owner.init().status==AspectStatus::AlreadyInitialized);
        CHECK(!owner.add(nullptr,[]{}));CHECK(!owner.add("",[]{}));
        AspectCallback empty;CHECK(owner.add("empty",empty).result().status==AspectStatus::InvalidCallback);
        CHECK(owner.add("root",[]{}));CHECK(owner.add("root",[]{}).result().status==AspectStatus::DuplicateName);
        auto child=owner.add("child",[]{}).depends("root");CHECK(child);CHECK(child.depends("root"));
        CHECK(child.depends("other").result().status==AspectStatus::TooManyDependencies);
        CHECK(owner.add("third",[]{}));CHECK(owner.addGroup("extra").result().status==AspectStatus::TooManyNodes);
        CHECK(owner.start());CHECK(test::state(owner,AspectState::Ready));
        CHECK(owner.add("late",[]{}).result().status==AspectStatus::RegistrationClosed);
        CHECK(owner.stop());CHECK(test::state(owner,AspectState::Stopped));
        CHECK(owner.addGroup("later").result().status==AspectStatus::RegistrationClosed);
        CHECK(owner.end());CHECK(owner.start().status!=AspectStatus::Ok);CHECK(owner.end());
    }
    {
        Aspect owner;CHECK(owner.init());CHECK(owner.start().status==AspectStatus::InvalidArgument);
        CHECK(!owner.addGroup("gate").condition({}));CHECK(owner.end());
    }
    {
        Aspect owner;AspectConfig config;config.maxNodes=256;CHECK(owner.init(config));
        for(unsigned i=0;i<256;++i)CHECK(owner.add(std::to_string(i).c_str(),[]{}));
        CHECK(owner.add("overflow",[]{}).result().status==AspectStatus::TooManyNodes);
        CHECK(owner.start());CHECK(test::state(owner,AspectState::Ready));CHECK(owner.end());
    }
    fake::failTaskCreate=true;
    {Aspect owner;CHECK(owner.init().status==AspectStatus::TaskCreateFailed);fake::failTaskCreate=false;CHECK(owner.init());CHECK(owner.end());}
    fake::failSemaphoreCreate=true;
    {Aspect owner;CHECK(owner.init().status==AspectStatus::OutOfMemory);}
    fake::failSemaphoreCreate=false;
    {
        Aspect owner;
        for(unsigned value=0;value<256;++value) {
            CHECK(owner.statusToString(static_cast<AspectStatus>(value))!=nullptr);
            CHECK(owner.stateToString(static_cast<AspectState>(value))!=nullptr);
            CHECK(owner.nodeTypeToString(static_cast<AspectNodeType>(value))!=nullptr);
        }
    }
    return test::done("configuration-limits-registration-errors-retries");
}
