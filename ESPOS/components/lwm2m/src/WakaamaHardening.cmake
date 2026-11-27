# Allocation-failure fixes applied only to a build-local copy. The original
# Wakaama snapshot and its upstream hashes remain byte-for-byte unchanged.
function(lwm2m_replace_exact variable before after expected)
    set(text "${${variable}}")
    string(REPLACE "${before}" "" removed "${text}")
    string(LENGTH "${text}" length_before)
    string(LENGTH "${removed}" length_after)
    string(LENGTH "${before}" pattern_length)
    math(EXPR actual_length "${length_before} - ${length_after}")
    math(EXPR expected_length "${pattern_length} * ${expected}")
    if(NOT actual_length EQUAL expected_length)
        message(FATAL_ERROR "Wakaama hardening pattern count changed; refusing an unverified patch")
    endif()
    string(REPLACE "${before}" "${after}" text "${text}")
    set(${variable} "${text}" PARENT_SCOPE)
endfunction()

set(lwm2m_block_source "${CMAKE_CURRENT_LIST_DIR}/../vendor/wakaama/coap/block.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${lwm2m_block_source}")
file(READ "${lwm2m_block_source}" lwm2m_block_text)
lwm2m_replace_exact(lwm2m_block_text
    "    if (NULL == blockData) return NULL;"
    "    if (NULL == blockData) return NULL;\n    memset(blockData, 0, sizeof(*blockData));" 1)
lwm2m_replace_exact(lwm2m_block_text
    "        blockData->identifier.uri = lwm2m_strdup(identifier.uri);"
    "        blockData->identifier.uri = lwm2m_strdup(identifier.uri);\n        if (blockData->identifier.uri == NULL)\n        {\n            lwm2m_free(blockData);\n            return NULL;\n        }" 1)
lwm2m_replace_exact(lwm2m_block_text
    "            blockData = prv_block_insert(pBlockDataHead, identifier, blockType);"
    "            blockData = prv_block_insert(pBlockDataHead, identifier, blockType);\n            if (blockData == NULL) return COAP_500_INTERNAL_SERVER_ERROR;" 2)
lwm2m_replace_exact(lwm2m_block_text
    [=[    lwm2m_block_data_t * blockData = find_block_data(*pBlockDataHead, identifier, blockType);
    
    // manage new block transfer
    if (blockNum == 0)
    {
        if (blockData == NULL)
        {
            blockData = prv_block_insert(pBlockDataHead, identifier, blockType);
            if (blockData == NULL) return COAP_500_INTERNAL_SERVER_ERROR;
        }
        else
        {
            // there is already existing block for this resource, clear buffer
            lwm2m_free(blockData->blockBuffer);
            blockData->blockBuffer = NULL;
            blockData->blockBufferSize = 0;
        }

        uint8_t * buf = (uint8_t *) lwm2m_malloc(length);
        if(buf == NULL){
            return COAP_500_INTERNAL_SERVER_ERROR;
        }
        blockData->blockBuffer = buf;
        blockData->blockBufferSize = length;

        // write new block in buffer
        memcpy(blockData->blockBuffer, buffer, length);
        blockData->blockNum = blockNum;
    }]=]
    [=[    lwm2m_block_data_t * blockData = find_block_data(*pBlockDataHead, identifier, blockType);
    if (length > LWM2M_COAP_MAX_MESSAGE_SIZE) return COAP_413_ENTITY_TOO_LARGE;
    // Prepare replacements before releasing retained data. This keeps an
    // existing transfer intact if either metadata or payload allocation fails.
    if (blockNum == 0)
    {
        bool created = false;
        if (blockData == NULL)
        {
            blockData = prv_block_insert(pBlockDataHead, identifier, blockType);
            if (blockData == NULL) return COAP_500_INTERNAL_SERVER_ERROR;
            created = true;
        }
        uint8_t *buf = (uint8_t *)lwm2m_malloc(length ? length : 1);
        if (buf == NULL)
        {
            if (created) prv_block_data_delete(pBlockDataHead, identifier, blockType);
            return COAP_500_INTERNAL_SERVER_ERROR;
        }
        if (length) memcpy(buf, buffer, length);
        lwm2m_free(blockData->blockBuffer);
        blockData->blockBuffer = buf;
        blockData->blockBufferSize = length;
        blockData->blockNum = blockNum;
    }]=] 1)
lwm2m_replace_exact(lwm2m_block_text
    [=[          const size_t new_size = oldSize + length;
          if (LWM2M_COAP_MAX_MESSAGE_SIZE < new_size) {
              return COAP_413_ENTITY_TOO_LARGE;
          }

          blockData->blockBufferSize = new_size;
          blockData->blockBuffer = (uint8_t *) lwm2m_malloc(blockData->blockBufferSize);
          if (NULL == blockData->blockBuffer) return COAP_500_INTERNAL_SERVER_ERROR; //TODO: should we clean up
          memcpy(blockData->blockBuffer, oldBuffer, oldSize);
          lwm2m_free(oldBuffer);

          // write new block in buffer
          memcpy(blockData->blockBuffer + oldSize, buffer, length);
          blockData->blockNum = blockNum;]=]
    [=[          if (oldSize > LWM2M_COAP_MAX_MESSAGE_SIZE ||
              length > LWM2M_COAP_MAX_MESSAGE_SIZE - oldSize) {
              return COAP_413_ENTITY_TOO_LARGE;
          }
          const size_t new_size = oldSize + length;
          uint8_t *replacement = (uint8_t *)lwm2m_malloc(new_size ? new_size : 1);
          if (replacement == NULL) return COAP_500_INTERNAL_SERVER_ERROR;
          if (oldSize) memcpy(replacement, oldBuffer, oldSize);
          if (length) memcpy(replacement + oldSize, buffer, length);
          lwm2m_free(oldBuffer);
          blockData->blockBuffer = replacement;
          blockData->blockBufferSize = new_size;
          blockData->blockNum = blockNum;]=] 1)
lwm2m_replace_exact(lwm2m_block_text
    [=[          blockData->blockNum = blockNum;
       }
    }

    if (blockMore)]=]
    [=[          blockData->blockNum = blockNum;
       }
       else
       {
           return COAP_408_REQ_ENTITY_INCOMPLETE;
       }
    }

    if (blockMore)]=] 1)
set(lwm2m_hardened_block "${CMAKE_CURRENT_BINARY_DIR}/wakaama-hardened/block.c")
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/wakaama-hardened")
file(WRITE "${lwm2m_hardened_block}" "${lwm2m_block_text}")
list(REMOVE_ITEM lwm2m_vendor_sources vendor/wakaama/coap/block.c)
list(APPEND lwm2m_vendor_sources "${lwm2m_hardened_block}")

# Registration callback data is shared across block-wise clones. Release its
# original query/payload only when the last transaction relinquishes ownership,
# including cancellation, timeout, and failed creation of the next block.
set(lwm2m_registration_source "${CMAKE_CURRENT_LIST_DIR}/../vendor/wakaama/core/registration.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${lwm2m_registration_source}")
file(READ "${lwm2m_registration_source}" lwm2m_registration_text)
lwm2m_replace_exact(lwm2m_registration_text
    "} registration_data_t;"
    [=[} registration_data_t;

static void prv_releaseRegistrationData(lwm2m_context_t *contextP, lwm2m_transaction_t *transacP)
{
    registration_data_t *dataP = (registration_data_t *)transacP->userData;
    if (dataP == NULL) return;
    char *query = dataP->query;
    uint8_t *payload = dataP->payload;
    if (transaction_free_userData(contextP, transacP))
    {
        lwm2m_free(query);
        lwm2m_free(payload);
    }
}]=] 1)
lwm2m_replace_exact(lwm2m_registration_text
    [=[            transaction_free_userData(contextP, transacP);
            return;]=]
    [=[            prv_releaseRegistrationData(contextP, transacP);
            return;]=] 2)
lwm2m_replace_exact(lwm2m_registration_text
    [=[    char * query = dataP->query;
    uint8_t * payload = dataP->payload;
    if (transaction_free_userData(contextP, transacP))
    {
            lwm2m_free(query);
            lwm2m_free(payload);
    }]=]
    "    prv_releaseRegistrationData(contextP, transacP);" 1)
lwm2m_replace_exact(lwm2m_registration_text
    [=[    if (packet != NULL && packet->code != COAP_231_CONTINUE)
    {
        lwm2m_free(dataP->payload);
        transaction_free_userData(contextP, transacP);
    }]=]
    "    prv_releaseRegistrationData(contextP, transacP);" 1)
lwm2m_replace_exact(lwm2m_registration_text
    "    dataP->payload = payload;"
    "    dataP->query = NULL;\n    dataP->payload = payload;" 2)
set(lwm2m_hardened_registration "${CMAKE_CURRENT_BINARY_DIR}/wakaama-hardened/registration.c")
file(WRITE "${lwm2m_hardened_registration}" "${lwm2m_registration_text}")
list(REMOVE_ITEM lwm2m_vendor_sources vendor/wakaama/core/registration.c)
list(APPEND lwm2m_vendor_sources "${lwm2m_hardened_registration}")

# Fatal serialization/allocation failure previously removed a transaction
# without notifying its callback, stranding registration-owned nested buffers.
set(lwm2m_transaction_source "${CMAKE_CURRENT_LIST_DIR}/../vendor/wakaama/coap/transaction.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${lwm2m_transaction_source}")
file(READ "${lwm2m_transaction_source}" lwm2m_transaction_text)
lwm2m_replace_exact(lwm2m_transaction_text
    [=[           transaction_remove(contextP, transacP);
           return COAP_500_INTERNAL_SERVER_ERROR;]=]
    [=[           if (transacP->callback) transacP->callback(contextP, transacP, NULL);
           transaction_remove(contextP, transacP);
           return COAP_500_INTERNAL_SERVER_ERROR;]=] 2)
lwm2m_replace_exact(lwm2m_transaction_text
    [=[            transaction_remove(contextP, transacP);
            return COAP_500_INTERNAL_SERVER_ERROR;]=]
    [=[            if (transacP->callback) transacP->callback(contextP, transacP, NULL);
            transaction_remove(contextP, transacP);
            return COAP_500_INTERNAL_SERVER_ERROR;]=] 1)
set(lwm2m_hardened_transaction "${CMAKE_CURRENT_BINARY_DIR}/wakaama-hardened/transaction.c")
file(WRITE "${lwm2m_hardened_transaction}" "${lwm2m_transaction_text}")
list(REMOVE_ITEM lwm2m_vendor_sources vendor/wakaama/coap/transaction.c)
list(APPEND lwm2m_vendor_sources "${lwm2m_hardened_transaction}")

include("${CMAKE_CURRENT_LIST_DIR}/WakaamaTlv.cmake")
