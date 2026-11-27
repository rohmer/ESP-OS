#include <Grasp.h>
#include <grasp/pmr/MemoryResource.h>

#include <cassert>
#include <cstdio>
#include <cstring>
#include <limits>
#ifdef _MSC_VER
#include <crtdbg.h>
#include <cstdlib>
#endif

int main(int argc, char** argv) {
    auto vector = grasp::makeVector<int>(grasp::Placement::Internal);
    assert(vector.empty());
    assert(vector.get_allocator().placement() == grasp::Placement::Internal);
    vector.push_back(42);
    assert(vector.front() == 42);
#ifdef _MSC_VER
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
    if (argc != 2) return 2;
    std::fputs("GRASP_EXPECTED_OOM_BEGIN\n", stderr);
    std::fflush(stderr);
    if (std::strcmp(argv[1], "pmr-unavailable") == 0) {
        grasp::MemoryResource resource{grasp::Placement::RequireExternal};
        (void)resource.allocate(1);
    } else if (std::strcmp(argv[1], "pmr-overflow") == 0) {
        grasp::MemoryResource resource{grasp::Placement::Internal};
        // Runtime input tests the overflow contract without a compile-time
        // alloc_size diagnostic from newer standard-library declarations.
        const volatile auto requested = std::numeric_limits<std::size_t>::max();
        (void)resource.allocate(requested, 64);
    } else if (std::strcmp(argv[1], "overflow") == 0) {
        grasp::Allocator<int> allocator{grasp::Placement::Internal};
        (void)allocator.allocate(std::numeric_limits<std::size_t>::max());
    } else {
        grasp::Allocator<int> allocator{grasp::Placement::RequireExternal};
        (void)allocator.allocate(1);
    }
    std::fputs("GRASP_OOM_RETURNED\n", stderr);
    return 0;
}
