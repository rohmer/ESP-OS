#ifndef ESPOS_MQTT_AGENT_H
#define ESPOS_MQTT_AGENT_H
#include "core_mqtt_agent.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ESPOS_MQTT_AGENT_COMMAND_POOL_SIZE 16U

/* Each agent has its own command queue. The allocation pool is shared by all
 * agents; every callback is thread safe after initialization. Initialize before
 * starting producer/agent tasks. Do not initialize/delete a live interface. */
struct MQTTAgentMessageContext {
    QueueHandle_t queue;
};

/* The context must initially be zeroed. Returns false on allocation failure,
 * invalid arguments, or an already initialized context. Creates no tasks and
 * starts no MQTT/network connections. */
bool ESPOS_MQTTAgentMessageInterfaceInit(MQTTAgentMessageContext_t *context,
                                       MQTTAgentMessageInterface_t *interface);

/* Call only after the agent and all producers have stopped and all outstanding
 * commands have completed/released. The shared pool is retained for reuse. */
void ESPOS_MQTTAgentMessageInterfaceDeinit(MQTTAgentMessageContext_t *context);

#ifdef __cplusplus
}
#endif
#endif
