#include "Test.h"
#include <algorithm>
#include <array>
#include <mutex>
#include <numeric>
#include <string>
#include <vector>

namespace {
std::uint32_t next(std::uint32_t& seed) {seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;}
void graph(std::uint32_t& seed,unsigned count) {
    struct Event {unsigned stage,node;};
    std::vector<std::vector<unsigned>> dependencies(count);
    for(unsigned node=1;node<count;++node) {
        for(unsigned previous=0;previous<node;++previous) {
            if(next(seed)%4==0)dependencies[node].push_back(previous);
        }
        if(dependencies[node].empty() && next(seed)%2)dependencies[node].push_back(next(seed)%node);
    }
    std::vector<unsigned> order(count);std::iota(order.begin(),order.end(),0);
    for(unsigned i=count;i>1;--i)std::swap(order[i-1],order[next(seed)%i]);
    std::vector<std::string> names;for(unsigned i=0;i<count;++i)names.push_back("node-"+std::to_string(i));
    std::vector<Event> events;events.reserve(count*8);std::mutex eventMutex;
    auto record=[&](unsigned stage,unsigned node){std::lock_guard<std::mutex> lock(eventMutex);events.push_back({stage,node});};
    Aspect owner;AspectConfig config;config.maxNodes=count;config.maxDependenciesPerNode=count;
    CHECK(owner.init(config));
    for(auto node:order) {
        auto builder=owner.add(names[node].c_str(),[&,node]{record(0,node);},[&,node]{record(3,node);});
        builder.start([&,node]{record(1,node);},[&,node]{record(2,node);});
        for(auto dependency:dependencies[node])builder.depends(names[dependency].c_str());
        CHECK(builder);
    }
    const auto before=grasp::allocationDiagnostics().attempts;
    for(unsigned cycle=0;cycle<2;++cycle) {
        CHECK(owner.start());CHECK(test::state(owner,AspectState::Ready));
        CHECK(owner.getDiagnostics().readyCount==count);
        CHECK(owner.stop());CHECK(test::state(owner,AspectState::Stopped));
    }
    CHECK(grasp::allocationDiagnostics().attempts==before);
    CHECK(owner.end());CHECK(events.size()==count*8);
    for(unsigned cycle=0;cycle<2;++cycle) {
        std::array<std::vector<unsigned>,4> positions;
        for(auto& values:positions)values.resize(count);
        for(unsigned at=0;at<count*4;++at) {
            const auto event=events[cycle*count*4+at];CHECK(event.stage==at/count);
            positions[event.stage][event.node]=at;
        }
        for(unsigned node=0;node<count;++node) {
            CHECK(positions[0][node]<positions[1][node]);
            CHECK(positions[1][node]<positions[2][node]);
            CHECK(positions[2][node]<positions[3][node]);
            CHECK(positions[1][node]+positions[2][node]==count*4-1);
            CHECK(positions[0][node]+positions[3][node]==count*4-1);
            for(auto dependency:dependencies[node]) {
                CHECK(positions[0][dependency]<positions[0][node]);
                CHECK(positions[1][dependency]<positions[1][node]);
                CHECK(positions[2][dependency]>positions[2][node]);
                CHECK(positions[3][dependency]>positions[3][node]);
            }
        }
    }
}
}
int main() {
    std::uint32_t seed=0xA5C7E291u;
    for(unsigned trial=0;trial<48;++trial){graph(seed,1+next(seed)%32);test::clean();}
    for(unsigned length:{1u,2u,32u,256u}) {
        Aspect owner;AspectConfig config;config.maxNodes=length;CHECK(owner.init(config));
        std::vector<std::string> names;for(unsigned i=0;i<length;++i)names.push_back(std::to_string(i));
        for(unsigned i=0;i<length;++i) {
            auto builder=owner.add(names[i].c_str(),[]{});builder.depends(names[(i+1)%length].c_str());CHECK(builder);
        }
        CHECK(owner.start().status==AspectStatus::CircularDependency);CHECK(owner.end());
    }
    {
        Aspect owner;CHECK(owner.init());owner.add("child",[]{}).depends("missing");
        CHECK(owner.start().status==AspectStatus::MissingDependency);
        CHECK(owner.add("missing",[]{}));CHECK(owner.start());CHECK(test::state(owner,AspectState::Ready));CHECK(owner.end());
    }
    return test::done("48-seeded-DAGs-two-cycles-order-rollback-noalloc");
}
