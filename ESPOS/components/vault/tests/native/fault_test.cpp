#include "Test.h"
#include "FaultCrypto.h"
#include <esp_heap_caps.h>
#include <grasp/freertos/Mutex.h>
#include <freertos/semphr.h>

namespace {
constexpr unsigned char secret[]="Vault!sensitive-test-key-927";
const char* password=reinterpret_cast<const char*>(secret);
const char* zeroHash="$vault$v1$c4$AAECAwQFBgcICQoLDA0ODw$AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA";
void reset() {
    CHECK(fake_heap_caps_allocations.empty());CHECK(fake_heap_caps_sizes.empty());CHECK(fault::liveContexts==0);
    fake_heap_caps_reset();fake_semaphore_reset();fault::reset();
    vault_test_secret=secret;vault_test_secret_size=sizeof(secret)-1;vault_test_secret_released_unwiped=false;
}
void clean() {
    CHECK(fake_heap_caps_allocations.empty());CHECK(fake_heap_caps_sizes.empty());CHECK(fault::liveContexts==0);
    CHECK(!vault_test_secret_released_unwiped);
}
}
int main() {
    for (std::size_t failure=1;failure<=4;++failure) {
        reset();fake_heap_caps_fail_at_attempt=failure;
        {
            Vault owner;auto init=owner.init(test::config());
            VaultCompareOperation operation;VaultResult begin;
            if (init)begin=owner.beginCompare(operation,password,zeroHash);
            CHECK(!init || !begin);
            CHECK(!operation.active());CHECK(!vault_test_live_contains_secret());
        }
        clean();
    }
    reset();fake_semaphore_fail_create=true;
    { Vault owner; CHECK(owner.init(test::config()).code==VaultCode::AllocationFailed); }
    clean();
    for (auto mode:{fault::Mode::Random,fault::Mode::Pbkdf2,fault::Mode::HmacCreate,fault::Mode::HmacDigest}) {
        reset();
        {
            Vault owner;CHECK(owner.init(test::config()));
            char output[VAULT_MAX_HASH_LENGTH+1];std::memset(output,'x',sizeof(output));
            fault::mode=mode;
            if (mode==fault::Mode::Random) {
                CHECK(owner.hashTo(password,output,sizeof(output)).code==VaultCode::EntropyFailed);
                CHECK(output[0]=='\0');
            } else if (mode==fault::Mode::Pbkdf2) {
                CHECK(owner.hashTo(password,test::salt,output,sizeof(output)).code==VaultCode::HashFailed);
                CHECK(output[0]=='\0');CHECK(!owner.compare(password,zeroHash));
            } else {
                VaultCompareOperation operation;
                auto begin=owner.beginCompare(operation,password,zeroHash);
                if (mode==fault::Mode::HmacCreate)CHECK(!begin);
                else {CHECK(begin);CHECK(vault_test_live_contains_secret());CHECK(!operation.step(1));}
                CHECK(!operation.active());CHECK(fault::liveContexts==0);CHECK(!vault_test_live_contains_secret());
                fault::mode=fault::Mode::None;
                CHECK(owner.beginCompare(operation,password,zeroHash));
                CHECK(operation.step(1000).match);
                CHECK(!vault_test_live_contains_secret());
            }
        }
        clean();
    }
    for (unsigned cycle=0;cycle<1000;++cycle) {
        reset();
        {
            Vault owner;CHECK(owner.init(test::config()));VaultCompareOperation operation;
            CHECK(owner.beginCompare(operation,password,zeroHash));
            CHECK(vault_test_live_contains_secret());
            if (cycle%3==0) {CHECK(operation.step(17).inProgress());CHECK(operation.cancel());CHECK(!vault_test_live_contains_secret());}
            if (cycle%3==1) {CHECK(operation.step(1000).match);CHECK(!vault_test_live_contains_secret());}
            // The third route destroys an active operation and must wipe it.
        }
        clean();
    }
    return test::done("allocation-crypto-failure-secret-wipe-1000-lifecycles");
}
