#include <Aspect.h>
#include <esp_heap_caps.h>
#include <cstdio>
#include <cstring>
int main(int argc,char** argv){
    const bool registration=argc>1 && std::strcmp(argv[1],"registration")==0;
    Aspect owner;
    if(registration && !owner.init())return 2;
    fake_heap_caps_fail_at_attempt=fake_heap_caps_attempts+1;
    std::puts("ASPECT_EXPECTED_OOM_BEGIN");std::fflush(stdout);
    if(registration)(void)owner.add("oom",[]{});else(void)owner.init();
    std::puts("ASPECT_OOM_RETURNED");std::fflush(stdout);return 3;
}
