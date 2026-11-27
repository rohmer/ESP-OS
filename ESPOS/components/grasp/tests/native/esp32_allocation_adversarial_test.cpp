#include <Grasp.h>
#include <esp_heap_caps.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

namespace {
unsigned checks = 0;
#define CHECK(test) do { ++checks; if (!(test)) throw std::runtime_error("line " + std::to_string(__LINE__) + ": " #test); } while (false)
using grasp::Capability;
using grasp::Placement;
#ifdef MALLOC_CAP_EXEC
constexpr bool executable_heap = true;
#else
constexpr bool executable_heap = false;
#endif

void reset() {
    CHECK(fake_heap_caps_allocations.empty());
    CHECK(fake_heap_caps_sizes.empty());
    fake_heap_caps_reset();
}

void pattern(unsigned char* data, std::size_t size) {
    for (std::size_t i=0;i<size;++i) data[i]=static_cast<unsigned char>((i*37+19)%256);
}
void preserved(const unsigned char* data, std::size_t size) {
    for (std::size_t i=0;i<size;++i) CHECK(data[i]==static_cast<unsigned char>((i*37+19)%256));
}

void exhaustive_enums() {
    for(unsigned p=0;p<256;++p) for(unsigned c=0;c<256;++c) {
        reset();
        const auto placement=static_cast<Placement>(p);
        const auto capability=static_cast<Capability>(c);
        auto* ptr=grasp::allocate({64,placement,grasp::DefaultAlignment,capability});
        const bool valid=p<4&&c<4;
        // The fake models internal DMA/executable heaps, no external DMA/exec,
        // and no heap that supports DMA+executable simultaneously.
        const bool expected=valid&&c!=3&&!(p==3&&c!=0)&&(executable_heap||!(c&2));
        CHECK((ptr!=nullptr)==expected);
        if(!valid) CHECK(fake_heap_caps_attempts==0);
        if(ptr) {
            const auto caps=fake_heap_caps_allocations.at(ptr);
            if(p==1) CHECK((caps&MALLOC_CAP_INTERNAL)!=0&&(caps&MALLOC_CAP_SPIRAM)==0);
            if(p==3) CHECK((caps&MALLOC_CAP_SPIRAM)!=0);
            if(c&1) CHECK((caps&MALLOC_CAP_DMA)!=0);
#ifdef MALLOC_CAP_EXEC
            if(c&2) CHECK((caps&MALLOC_CAP_EXEC)!=0&&(caps&MALLOC_CAP_8BIT)==0);
#endif
            grasp::free(ptr);
        }
        CHECK(fake_heap_caps_allocations.empty());
        CHECK(fake_heap_caps_sizes.empty());
    }
}

void alignment_and_sizes() {
    for(unsigned p=0;p<4;++p) for(std::size_t alignment=1;alignment<=4096;alignment*=2) {
        for(std::size_t size=1;size<=257;++size) {
            reset();
            auto* ptr=static_cast<unsigned char*>(grasp::allocate({size,static_cast<Placement>(p),alignment,Capability::None}));
            CHECK(ptr!=nullptr);
            CHECK(reinterpret_cast<std::uintptr_t>(ptr)%alignment==0);
            CHECK(heap_caps_get_allocated_size(ptr)>=size);
            pattern(ptr,size);preserved(ptr,size);
            grasp::free(ptr);
        }
    }
    reset();
    for(std::size_t alignment : {0u,3u,5u,6u,7u,9u,15u,17u,63u,65u}) {
        CHECK(grasp::allocate({64,Placement::Internal,alignment,Capability::None})==nullptr);
    }
    CHECK(fake_heap_caps_attempts==0);
    CHECK(grasp::allocate(0)==nullptr);
    CHECK(grasp::calloc(0,10)==nullptr);
    CHECK(grasp::calloc(10,0)==nullptr);
    CHECK(grasp::calloc(std::numeric_limits<std::size_t>::max(),2)==nullptr);
    CHECK(grasp::calloc(2,std::numeric_limits<std::size_t>::max())==nullptr);
    CHECK(fake_heap_caps_attempts==0);
    CHECK(grasp::allocate(std::numeric_limits<std::size_t>::max())==nullptr);
    CHECK(fake_heap_caps_allocations.empty());
}

void zero_fill_and_resize() {
    for(unsigned p=0;p<4;++p) for(std::size_t count=1;count<=33;++count) {
        reset();
        auto* ptr=static_cast<unsigned char*>(grasp::calloc(count,7,static_cast<Placement>(p)));
        CHECK(ptr!=nullptr&&reinterpret_cast<std::uintptr_t>(ptr)%grasp::DefaultAlignment==0);
        for(std::size_t i=0;i<count*7;++i) CHECK(ptr[i]==0);
        grasp::free(ptr);
    }
    for(std::size_t old_size=1;old_size<=129;old_size+=7) {
        for(std::size_t new_size=1;new_size<=257;new_size+=17) for(unsigned p=0;p<4;++p) {
            reset();
            auto* old=static_cast<unsigned char*>(grasp::allocate(old_size,Placement::Internal));
            CHECK(old!=nullptr);pattern(old,old_size);
            auto* resized=static_cast<unsigned char*>(grasp::reallocate(old,new_size,static_cast<Placement>(p)));
            CHECK(resized!=nullptr&&reinterpret_cast<std::uintptr_t>(resized)%grasp::DefaultAlignment==0);
            preserved(resized,std::min(old_size,new_size));
            CHECK(fake_heap_caps_allocations.size()==1);
            if(p==3) CHECK(grasp::regionOf(resized)==grasp::Region::External);
            if(p==1) CHECK(grasp::regionOf(resized)==grasp::Region::Internal);
            grasp::free(resized);
        }
    }
}

void deterministic_failures() {
    for(unsigned p=0;p<4;++p) {
        reset();
        fake_heap_caps_fail_at_attempt=1;
        auto* ptr=grasp::allocate(64,static_cast<Placement>(p));
        CHECK((ptr!=nullptr)==(p==2));
        CHECK(fake_heap_caps_attempts==(p==2?2u:1u));
        if(ptr) {CHECK(grasp::regionOf(ptr)==grasp::Region::Internal);grasp::free(ptr);}
    }
    reset();
    fake_heap_caps_fail_external=true;fake_heap_caps_fail_internal=true;
    CHECK(grasp::allocate(64,Placement::PreferExternal)==nullptr);
    CHECK(fake_heap_caps_attempts==2);
    CHECK((fake_heap_caps_last_caps&MALLOC_CAP_INTERNAL)!=0);
    reset();
    fake_heap_caps_fail_at_attempt=2;
    CHECK(grasp::allocate({64,Placement::PreferExternal,128,Capability::Dma})==nullptr);
    CHECK(fake_heap_caps_attempts==2);
    CHECK((fake_heap_caps_last_caps&MALLOC_CAP_DMA)!=0);

    for(unsigned p=0;p<4;++p) {
        reset();
        auto* old=static_cast<unsigned char*>(grasp::allocate(53,Placement::Internal));
        CHECK(old!=nullptr);pattern(old,53);
        fake_heap_caps_fail_external=true;fake_heap_caps_fail_internal=true;
        // Default caps have no explicit INTERNAL flag in the fake, so inject
        // a failure on its next attempt as well as denying named heaps.
        fake_heap_caps_fail_at_attempt=fake_heap_caps_attempts+1;
        CHECK(grasp::reallocate(old,512,static_cast<Placement>(p))==nullptr);
        preserved(old,53);
        CHECK(fake_heap_caps_allocations.size()==1&&fake_heap_caps_sizes.at(old)>=53);
        grasp::free(old);
    }
    reset();
    auto* old=static_cast<unsigned char*>(grasp::allocate(19,Placement::Internal));
    CHECK(old!=nullptr);pattern(old,19);
    CHECK(grasp::reallocate(old,37,static_cast<Placement>(255))==nullptr);
    preserved(old,19);
    CHECK(grasp::reallocate(old,0,static_cast<Placement>(255))==nullptr);
    CHECK(fake_heap_caps_allocations.empty());
    grasp::free(nullptr);
}
}

int main() {
    try {
        exhaustive_enums();alignment_and_sizes();zero_fill_and_resize();deterministic_failures();reset();
        std::cout<<"Grasp raw allocation adversarial: "<<checks<<" checks passed\n";
        return 0;
    } catch(const std::exception& e) {
        std::cerr<<"Grasp adversarial allocation failure: "<<e.what()<<'\n';return 1;
    }
}
