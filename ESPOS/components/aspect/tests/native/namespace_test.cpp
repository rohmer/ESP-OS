#define ASPECT_DISABLE_GLOBAL_ALIASES
#include <aspect/Aspect.h>
#include "FakeRtos.h"
#include <type_traits>
static_assert(!std::is_copy_constructible_v<aspect::Aspect>);
int main(){
    {aspect::Aspect instance;if(!instance.init() || !instance.end())return 1;}
    return fake::liveTasks==0 && fake::liveSemaphores==0 && fake::taskCreates==fake::taskJoins?0:2;
}
