#include "Test.h"
#include <array>
#include <atomic>
#include <thread>
#include <string>

int main() {
    Vault owner;CHECK(owner.init(test::config()));
    std::atomic<bool> valid{true};std::array<std::thread,8> threads;
    for (unsigned id=0;id<threads.size();++id)threads[id]=std::thread([&,id] {
        for (unsigned cycle=0;cycle<100;++cycle) {
            auto match=owner.compare("password",test::hash);
            auto wrong=owner.compare("wrong",test::hash);
            if (!match || !match.match || !wrong || wrong.match)valid=false;
            VaultCompareOperation operation;
            if (!owner.beginCompare(operation,"password",test::hash)) { valid=false;continue; }
            auto step=operation.step(17+id);
            while (step.inProgress())step=operation.step(17+id);
            if (!step.completed() || !step.match)valid=false;
            const auto cost=owner.getCost(test::hash);
            if (!cost || cost.value!=4)valid=false;
        }
    });
    for (auto& thread:threads)thread.join();
    CHECK(valid);
    std::puts("VAULT_THREAD_OK threads=8 shared_owner_comparisons=1600 independent_operations=800");
    return test::done("threaded-owner-independent-operations");
}
