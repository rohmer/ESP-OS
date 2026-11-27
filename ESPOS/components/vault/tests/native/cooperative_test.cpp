#include "Test.h"
#include <array>
#include <limits>
#include <memory>

VaultStepResult finish(VaultCompareOperation& operation,std::uint32_t budget) {
    std::uint32_t previous=0;
    for (unsigned steps=0;steps<=1001;++steps) {
        auto step=operation.step(budget);
        CHECK(step);
        CHECK(step.iterationsCompleted>=previous);
        CHECK(step.iterationsCompleted-previous<=budget);
        CHECK(step.iterationsCompleted<=step.iterationsTotal);
        previous=step.iterationsCompleted;
        if (!step.inProgress())return step;
    }
    CHECK(false);return {};
}
int main() {
    Vault vault;CHECK(vault.init(test::config()));
    VaultCompareOperation operation;
    CHECK(!operation.active());CHECK(!operation.getDiagnostics().storageAllocated);
    CHECK(operation.step(1).code==VaultCode::NotInitialized);
    CHECK(operation.cancel());CHECK(operation.cancel());
    for (std::uint32_t budget:{1u,2u,3u,17u,999u,1000u,1001u,std::numeric_limits<std::uint32_t>::max()}) {
        CHECK(vault.beginCompare(operation,"password",test::hash));
        CHECK(operation.active());
        CHECK(vault.beginCompare(operation,"password",test::hash).code==VaultCode::AlreadyInitialized);
        auto step=finish(operation,budget);
        CHECK(step.completed() && step.match && step.iterationsCompleted==1000 && step.iterationsTotal==1000);
        CHECK(!operation.active());
        const auto terminal=operation.step(1);
        CHECK(terminal.completed() && terminal.match && terminal.iterationsCompleted==1000);
        CHECK(vault.beginCompare(operation,"wrong",test::hash));
        step=finish(operation,budget);
        CHECK(step.completed() && !step.match);
    }
    for (unsigned cancelAt:{0u,1u,17u,999u}) {
        CHECK(vault.beginCompare(operation,"password",test::hash));
        if (cancelAt)CHECK(operation.step(cancelAt).inProgress());
        CHECK(operation.cancel());CHECK(!operation.active());
        const auto cancelled=operation.step(1);
        CHECK(cancelled.cancelled() && !cancelled.match);
        CHECK(vault.beginCompare(operation,"password",test::hash));
        CHECK(finish(operation,1000).match);
    }
    CHECK(vault.beginCompare(operation,"password",test::hash));
    auto bad=operation.step(0);
    CHECK(!bad && bad.status==VaultStepStatus::Failed && !operation.active());
    CHECK(vault.beginCompare(operation,"password",test::hash));
    CHECK(finish(operation,1000).match);
    CHECK(!vault.beginCompare(operation,"password","broken"));
    CHECK(!operation.active());
    CHECK(vault.beginCompare(operation,"password",test::hash));
    CHECK(vault.deinit());
    CHECK(finish(operation,1000).match);
    {
        Vault shortLived;CHECK(shortLived.init(test::config()));
        CHECK(shortLived.beginCompare(operation,"password",test::hash));
    }
    CHECK(finish(operation,1000).match);
    return test::done("cooperative-budgets-cancellation-lifetimes");
}
