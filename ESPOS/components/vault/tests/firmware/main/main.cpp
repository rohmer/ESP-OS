#include <Vault.h>
#include <grasp/freertos/Queue.h>
#include <grasp/freertos/Task.h>
#include "PasswordVectors.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <array>
#include <cstdlib>
#include <cstring>

namespace {
unsigned checks=0;
void check(bool condition,const char* expression,unsigned line) {
    ++checks;
    if (!condition) { ESP_LOGE("vault_qa","VAULT_FIRMWARE_FAILED line=%u expression=%s",line,expression);std::abort(); }
}
#define CHECK(condition) check(static_cast<bool>(condition),#condition,__LINE__)
constexpr const char* salt="$vault$v1$c4$AAECAwQFBgcICQoLDA0ODw";
// TEST ONLY: deterministic bytes make vectors reproducible. This is not a
// production entropy source and must never be copied into authentication code.
bool fixtureRandom(std::uint8_t* output,std::size_t size,void*) noexcept {
    for (std::size_t i=0;i<size;++i)output[i]=static_cast<std::uint8_t>(i);
    return true;
}
std::size_t decode(const char* hex,std::uint8_t* output) {
    const auto digit=[](char c){return c<='9'?c-'0':c-'a'+10;};
    const auto size=std::strlen(hex)/2;
    for (std::size_t i=0;i<size;++i)output[i]=static_cast<std::uint8_t>((digit(hex[i*2])<<4)|digit(hex[i*2+1]));
    return size;
}
VaultStepResult finish(VaultCompareOperation& operation) {
    auto result=operation.step(37);
    while (result.inProgress()) { vTaskDelay(1);result=operation.step(37); }
    return result;
}
struct WorkerContext { grasp::FreeRTOS::Queue<bool>* result; };
void concurrentWorker(void* context) {
    auto& worker=*static_cast<WorkerContext*>(context);
    bool valid=true;
    {
        Vault owner;VaultConfig config;config.defaultCost=4;config.randomFill=fixtureRandom;
        valid=static_cast<bool>(owner.init(config));
        for (unsigned cycle=0;valid && cycle<8;++cycle) {
            const auto direct=owner.compare("password",passwordVectors[1].encodedHash);
            valid=direct && direct.match;
            VaultCompareOperation operation;
            if (!owner.beginCompare(operation,"password",passwordVectors[1].encodedHash)) {valid=false;break;}
            const auto result=finish(operation);valid=valid && result.completed() && result.match;
        }
    }
    (void)worker.result->send(valid,pdMS_TO_TICKS(10000));
    for (;;)vTaskDelay(1); // The owner stops and retires this task safely.
}
void concurrency() {
    auto results=grasp::FreeRTOS::Queue<bool>::create({.length=2});CHECK(results);
    WorkerContext first{&results},second{&results};
    auto one=grasp::FreeRTOS::Task::create(concurrentWorker,&first,{.name="vault_one",.stackBytes=4096,.priority=2});
    auto two=grasp::FreeRTOS::Task::create(concurrentWorker,&second,{.name="vault_two",.stackBytes=4096,.priority=2});
    CHECK(one && two);
    for (unsigned i=0;i<2;++i) {bool valid=false;CHECK(results.receive(valid,pdMS_TO_TICKS(20000)));CHECK(valid);}
    one.reset();two.reset();
    CHECK(heap_caps_check_integrity_all(true));
    ESP_LOGI("vault_qa","VAULT_CONCURRENCY_OK tasks=2 sync=16 cooperative=16");
}
void run() {
    Vault owner;VaultConfig config;config.defaultCost=4;config.randomFill=fixtureRandom;
    CHECK(owner.init(config));
    CHECK(owner.getDiagnostics().implementationRegion==grasp::Region::Internal);
    CHECK(owner.getDiagnostics().mutexControlRegion==grasp::Region::Internal);
    for (const auto& vector:passwordVectors) {
        std::array<std::uint8_t,73> password{};const auto size=decode(vector.passwordHex,password.data());
        const auto hash=owner.hash(password.data(),size,salt);CHECK(hash);
        CHECK(std::strcmp(hash.value,vector.encodedHash)==0);
        const auto match=owner.compare(password.data(),size,vector.encodedHash);CHECK(match && match.match);
        const auto wrong=owner.compare("definitely-wrong",vector.encodedHash);CHECK(wrong && !wrong.match);
        VaultCompareOperation operation;CHECK(owner.beginCompare(operation,password.data(),size,vector.encodedHash));
        const auto completed=finish(operation);CHECK(completed.completed() && completed.match);
        CHECK(completed.iterationsCompleted==1000 && completed.iterationsTotal==1000);
        CHECK(owner.beginCompare(operation,password.data(),size,vector.encodedHash));
        CHECK(operation.step(17).inProgress());CHECK(operation.cancel());CHECK(!operation.active());
    }
    auto generated=owner.genSalt();CHECK(generated && std::strcmp(generated.value,salt)==0);
    char boundary='X';CHECK(!owner.hashTo("password",salt,&boundary,0));CHECK(boundary=='X');
    std::array<std::uint8_t,73> tooLong{};
    CHECK(owner.hash(tooLong.data(),tooLong.size(),salt).code==VaultCode::PasswordTooLong);
    Vault noEntropy;auto secureConfig=config;secureConfig.randomFill=nullptr;CHECK(noEntropy.init(secureConfig));
    CHECK(noEntropy.genSalt().code==VaultCode::EntropyFailed);
    CHECK(noEntropy.compare("password",passwordVectors[1].encodedHash).match);
    {
        Vault limited;auto limitedConfig=config;limitedConfig.maxPasswordLength=4;
        CHECK(limited.init(limitedConfig));
        const char unterminated[5]={'a','b','c','d','e'};
        CHECK(limited.hash(unterminated).code==VaultCode::PasswordTooLong);
        CHECK(limited.hash(unterminated,std::uint8_t{4}).code==VaultCode::PasswordTooLong);
        CHECK(limited.hash(unterminated,salt).code==VaultCode::PasswordTooLong);
        char output[VAULT_MAX_HASH_LENGTH+1]{};
        CHECK(limited.hashTo(unterminated,output,sizeof(output)).code==VaultCode::PasswordTooLong);
        CHECK(output[0]=='\0');
        CHECK(limited.hashTo(unterminated,std::uint8_t{4},output,sizeof(output)).code==VaultCode::PasswordTooLong);
        CHECK(output[0]=='\0');
        CHECK(limited.hashTo(unterminated,salt,output,sizeof(output)).code==VaultCode::PasswordTooLong);
        CHECK(output[0]=='\0');
    }
    const auto heapBefore=heap_caps_get_free_size(MALLOC_CAP_8BIT);
    for (unsigned cycle=0;cycle<100;++cycle) {
        VaultCompareOperation operation;CHECK(owner.beginCompare(operation,"password",passwordVectors[1].encodedHash));
        CHECK(operation.step(7).inProgress());CHECK(operation.cancel());
    }
    const auto heapAfter=heap_caps_get_free_size(MALLOC_CAP_8BIT);
    CHECK(heapAfter+512>=heapBefore); // Allow bounded provider caching, catch per-cycle leaks.
    ESP_LOGI("vault_qa","VAULT_LIFECYCLE_OK cycles=100 free_before=%u free_after=%u",static_cast<unsigned>(heapBefore),static_cast<unsigned>(heapAfter));
    CHECK(heap_caps_check_integrity_all(true));concurrency();
    ESP_LOGI("vault_qa","VAULT_CRYPTO_OK backend=%s vectors=%u cycles=100",owner.cryptoBackendName(),static_cast<unsigned>(std::size(passwordVectors)));
}
}
extern "C" void app_main() {
    const auto started=esp_timer_get_time();run();
    ESP_LOGI("vault_qa","VAULT_FIRMWARE_DONE checks=%u duration_us=%lld",checks,esp_timer_get_time()-started);
}
