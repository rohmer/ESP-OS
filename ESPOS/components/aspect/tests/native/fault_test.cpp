#include "Test.h"
#include <esp_heap_caps.h>
#include <new>
void cleanHeap(){test::clean();CHECK(fake_heap_caps_allocations.empty());CHECK(fake_heap_caps_sizes.empty());}
int main(){
    for(std::size_t failure=1;failure<=8;++failure){
        cleanHeap();fake_heap_caps_reset();fake_heap_caps_fail_at_attempt=failure;
        {
            Aspect owner;bool threw=false;AspectResult result;
            try{result=owner.init();}catch(const std::bad_alloc&){threw=true;}
            CHECK(threw || !result);
            if(failure<=2)CHECK(!threw && result.status==AspectStatus::OutOfMemory);
            if(failure>=3&&failure<=6)CHECK(threw);
            if(failure>=7)CHECK(!threw && result.status==AspectStatus::TaskCreateFailed);
        }
        cleanHeap();
    }
    fake_heap_caps_reset();
    {
        Aspect owner;CHECK(owner.init());
        fake_heap_caps_fail_at_attempt=fake_heap_caps_attempts+1;bool threw=false;
        try{(void)owner.add("registration",[]{});}catch(const std::bad_alloc&){threw=true;}
        CHECK(threw);CHECK(owner.getDiagnostics().nodeCount==0);
        fake_heap_caps_fail_at_attempt=0;CHECK(owner.add("retry",[]{}));
        CHECK(owner.start());CHECK(test::state(owner,AspectState::Ready));CHECK(owner.end());
    }
    cleanHeap();fake_heap_caps_reset();
    {
        Aspect owner;CHECK(owner.init());std::atomic<unsigned> original{0},replacement{0};
        owner.onReady([&]{++original;});fake_heap_caps_fail_at_attempt=fake_heap_caps_attempts+1;bool threw=false;
        try{owner.onReady([&]{++replacement;});}catch(const std::bad_alloc&){threw=true;}
        CHECK(threw);fake_heap_caps_fail_at_attempt=0;CHECK(owner.add("app",[]{}));
        CHECK(owner.start());CHECK(test::state(owner,AspectState::Ready));CHECK(test::wait([&]{return original==1;}));
        CHECK(replacement==0);CHECK(owner.end());
    }
    cleanHeap();return test::done("checked-OOM-throwing-STL-retry-observer-guarantees");
}
