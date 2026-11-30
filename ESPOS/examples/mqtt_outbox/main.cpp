#include <mqtt_outbox/Outbox.h>
static espos::mqtt_outbox::Outbox outbox;
static void existingCompletion(void*,const mqtt_agent::Completion& completion) noexcept {
    outbox.observeCompletion(completion); // Copy only, no filesystem work here.
    // Preserve the application's other completion observers here.
}
void initializeAfterFilesystemMount() {
    const auto opened=outbox.open({.directory="/fat/mqtt-outbox"});
    if(!opened)return;
    const std::uint8_t payload[]={1,2,3};
    const auto accepted=outbox.enqueue("device/events",payload);
    if(!accepted){/* Full/I/O must be handled; success means durable. */}
}
void workerIteration(mqtt_agent::Agent& agent) {
    const auto result=outbox.pump(agent);
    if(!result){/* Retry/reconnect policy belongs to the application manager. */}
}
// Configure Agent::Config::completion=existingCompletion before Agent.start().
// After its stop/join, outbox.resetAgent() permits the reconnected Agent.
