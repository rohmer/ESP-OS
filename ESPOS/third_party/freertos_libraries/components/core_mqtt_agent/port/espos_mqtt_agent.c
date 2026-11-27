#include "espos_mqtt_agent.h"
#include <stdint.h>
#include <string.h>

/* Initialization is performed by the application before producer tasks start.
 * FreeRTOS queues provide blocking, thread-safe allocation and message passing. */
static MQTTAgentCommand_t commands[ESPOS_MQTT_AGENT_COMMAND_POOL_SIZE];
static QueueHandle_t free_commands;
static bool command_in_use[ESPOS_MQTT_AGENT_COMMAND_POOL_SIZE];
static portMUX_TYPE command_lock = portMUX_INITIALIZER_UNLOCKED;

static TickType_t ticks(uint32_t milliseconds)
{
    if (milliseconds == UINT32_MAX) return portMAX_DELAY;
    if (!milliseconds) return 0;
    const uint64_t value = ((uint64_t)milliseconds * configTICK_RATE_HZ + 999U) / 1000U;
    return value >= portMAX_DELAY ? portMAX_DELAY : (TickType_t)value;
}

static bool send_command(MQTTAgentMessageContext_t *context,
                         MQTTAgentCommand_t *const *command, uint32_t block_ms)
{
    return context && context->queue && command && *command &&
        xQueueSend(context->queue, command, ticks(block_ms)) == pdTRUE;
}

static bool receive_command(MQTTAgentMessageContext_t *context,
                            MQTTAgentCommand_t **command, uint32_t block_ms)
{
    return context && context->queue && command &&
        xQueueReceive(context->queue, command, ticks(block_ms)) == pdTRUE;
}

static MQTTAgentCommand_t *get_command(uint32_t block_ms)
{
    MQTTAgentCommand_t *command = NULL;
    if (free_commands && xQueueReceive(free_commands, &command, ticks(block_ms)) == pdTRUE) {
        portENTER_CRITICAL(&command_lock);
        command_in_use[command - commands] = true;
        portEXIT_CRITICAL(&command_lock);
        memset(command, 0, sizeof(*command));
    }
    return command;
}

static bool release_command(MQTTAgentCommand_t *command)
{
    /* Validate without relational comparison between unrelated C pointers. */
    const uintptr_t address = (uintptr_t)command;
    const uintptr_t begin = (uintptr_t)commands;
    if (!free_commands || address < begin || address - begin >= sizeof(commands) ||
        (address - begin) % sizeof(commands[0])) return false;
    const size_t index = (address - begin) / sizeof(commands[0]);
    portENTER_CRITICAL(&command_lock);
    const bool owned = command_in_use[index];
    command_in_use[index] = false;
    portEXIT_CRITICAL(&command_lock);
    if (!owned) return false;
    if (xQueueSend(free_commands, &command, 0) == pdTRUE) return true;
    portENTER_CRITICAL(&command_lock);
    command_in_use[index] = true;
    portEXIT_CRITICAL(&command_lock);
    return false;
}

bool ESPOS_MQTTAgentMessageInterfaceInit(MQTTAgentMessageContext_t *context,
                                       MQTTAgentMessageInterface_t *interface)
{
    if (!context || !interface || context->queue) return false;
    if (!free_commands) {
        QueueHandle_t pool = xQueueCreate(ESPOS_MQTT_AGENT_COMMAND_POOL_SIZE,
                                         sizeof(MQTTAgentCommand_t *));
        if (!pool) return false;
        for (size_t i = 0; i < ESPOS_MQTT_AGENT_COMMAND_POOL_SIZE; ++i) {
            MQTTAgentCommand_t *command = &commands[i];
            xQueueSend(pool, &command, 0);
        }
        free_commands = pool;
    }
    context->queue = xQueueCreate(ESPOS_MQTT_AGENT_COMMAND_POOL_SIZE,
                                  sizeof(MQTTAgentCommand_t *));
    if (!context->queue) return false;
    *interface = (MQTTAgentMessageInterface_t){context, send_command, receive_command,
                                              get_command, release_command};
    return true;
}

void ESPOS_MQTTAgentMessageInterfaceDeinit(MQTTAgentMessageContext_t *context)
{
    if (context && context->queue) {
        vQueueDelete(context->queue);
        context->queue = NULL;
    }
}
