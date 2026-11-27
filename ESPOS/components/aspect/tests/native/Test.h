#pragma once
#include <Aspect.h>
#include "FakeRtos.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>
namespace test {
inline std::atomic_size_t checks{0};
inline void require(bool condition,const char* expression,const char* file,int line) {
    checks.fetch_add(1,std::memory_order_relaxed);
    if (!condition) {std::fprintf(stderr,"ASPECT_TEST_FAILED %s:%d %s\n",file,line,expression);std::exit(1);}
}
template<class Predicate> bool wait(Predicate predicate,unsigned timeout=2000) {
    auto start=std::chrono::steady_clock::now();
    do {if (predicate())return true;std::this_thread::sleep_for(std::chrono::milliseconds(1));}
    while(std::chrono::steady_clock::now()-start<std::chrono::milliseconds(timeout));
    return predicate();
}
inline bool state(Aspect& owner,AspectState expected,unsigned timeout=2000) {return wait([&]{return owner.state()==expected;},timeout);}
inline void clean() {
    require(fake::liveTasks==0,"no unjoined test tasks",__FILE__,__LINE__);
    require(fake::liveSemaphores==0,"no live test mutexes",__FILE__,__LINE__);
    require(fake::taskCreates==fake::taskJoins,"all created tasks joined",__FILE__,__LINE__);
    require(fake::staleNotifications==0,"no notifications through retired handle",__FILE__,__LINE__);
}
inline int done(const char* area) {clean();std::printf("ASPECT_TEST_OK %s checks=%zu tasks=%zu joins=%zu\n",area,checks.load(),fake::taskCreates.load(),fake::taskJoins.load());return 0;}
}
#define CHECK(value) test::require(static_cast<bool>(value),#value,__FILE__,__LINE__)
