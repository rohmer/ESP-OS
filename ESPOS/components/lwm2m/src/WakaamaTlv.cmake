# Checked build-local TLV parser fixes. Preserve the upstream source snapshot.
set(lwm2m_tlv_source "${CMAKE_CURRENT_LIST_DIR}/../vendor/wakaama/data/tlv.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${lwm2m_tlv_source}")
file(READ "${lwm2m_tlv_source}" lwm2m_tlv_text)
set(lwm2m_tlv_before [=[int tlv_parse(const uint8_t * buffer,
              size_t bufferLen,
              lwm2m_data_t ** dataP)
{
    lwm2m_data_type_t type;
    uint16_t id;
    size_t dataIndex;
    size_t dataLen;
    int index = 0;
    int result;
    int size = 0;

    LOG_ARG_DBG("bufferLen: %zd", bufferLen);

    *dataP = NULL;

    while (0 != (result = lwm2m_decode_TLV((uint8_t*)buffer + index, bufferLen - index, &type, &id, &dataIndex, &dataLen)))
    {
        lwm2m_data_t * newTlvP;

        newTlvP = lwm2m_data_new(size + 1);
        if (size >= 1)
        {
            if (newTlvP == NULL)
            {
                lwm2m_data_free(size, *dataP);
                return 0;
            }
            else
            {
                memcpy(newTlvP, *dataP, size * sizeof(lwm2m_data_t));
                lwm2m_free(*dataP);
            }
        }
        *dataP = newTlvP;

        (*dataP)[size].type = type;
        (*dataP)[size].id = id;
        if (type == LWM2M_TYPE_OBJECT_INSTANCE || type == LWM2M_TYPE_MULTIPLE_RESOURCE)
        {
            (*dataP)[size].value.asChildren.count = tlv_parse(buffer + index + dataIndex,
                                                          dataLen,
                                                          &((*dataP)[size].value.asChildren.array));
            if ((*dataP)[size].value.asChildren.count == 0)
            {
                lwm2m_data_free(size + 1, *dataP);
                return 0;
            }
        }
        else
        {
            lwm2m_data_encode_opaque(buffer + index + dataIndex, dataLen, (*dataP) + size);
        }
        size++;
        index += result;
    }

    return size;
}]=])
set(lwm2m_tlv_after [=[/* The 1.0 TLV hierarchy is instance -> multiple resource -> resource
 * instance. Enforce that structure, exact consumption, and bounded recursion.
 * All failure paths return a null output after releasing partial ownership. */
static int prv_tlv_parse_bounded(const uint8_t *buffer, size_t bufferLen,
                                 lwm2m_data_t **dataP, unsigned depth, uint8_t parent)
{
    size_t index = 0;
    int size = 0;
    if (dataP == NULL) return 0;
    *dataP = NULL;
    if (buffer == NULL || bufferLen == 0 || depth >= 3) return 0;
    while (index < bufferLen)
    {
        lwm2m_data_type_t type;
        uint16_t id;
        size_t dataIndex, dataLen;
        int result = lwm2m_decode_TLV(buffer + index, bufferLen - index,
                                      &type, &id, &dataIndex, &dataLen);
        lwm2m_data_t *replacement;
        lwm2m_data_t *node;
        uint8_t kind;
        if (result <= 0 || (size_t)result > bufferLen - index) goto failed;
        kind = buffer[index] & _PRV_TLV_TYPE_MASK;
        if (parent == _PRV_TLV_TYPE_OBJECT_INSTANCE &&
            kind != _PRV_TLV_TYPE_RESOURCE && kind != _PRV_TLV_TYPE_MULTIPLE_RESOURCE) goto failed;
        if (parent == _PRV_TLV_TYPE_MULTIPLE_RESOURCE &&
            kind != _PRV_TLV_TYPE_RESOURCE_INSTANCE) goto failed;
        replacement = lwm2m_data_new(size + 1);
        if (replacement == NULL) goto failed;
        if (size) memcpy(replacement, *dataP, (size_t)size * sizeof(lwm2m_data_t));
        lwm2m_free(*dataP);
        *dataP = replacement;
        node = replacement + size++;
        node->type = type;
        node->id = id;
        if (type == LWM2M_TYPE_OBJECT_INSTANCE || type == LWM2M_TYPE_MULTIPLE_RESOURCE)
        {
            node->value.asChildren.count = (size_t)prv_tlv_parse_bounded(
                buffer + index + dataIndex, dataLen, &node->value.asChildren.array, depth + 1, kind);
            if (node->value.asChildren.count == 0) goto failed;
        }
        else
        {
            lwm2m_data_encode_opaque(buffer + index + dataIndex, dataLen, node);
            if (node->type != LWM2M_TYPE_OPAQUE) goto failed;
        }
        index += (size_t)result;
    }
    return size;
failed:
    lwm2m_data_free(size, *dataP);
    *dataP = NULL;
    return 0;
}

int tlv_parse(const uint8_t *buffer, size_t bufferLen, lwm2m_data_t **dataP)
{
    return prv_tlv_parse_bounded(buffer, bufferLen, dataP, 0, _PRV_TLV_TYPE_UNKNOWN);
}]=])
lwm2m_replace_exact(lwm2m_tlv_text "${lwm2m_tlv_before}" "${lwm2m_tlv_after}" 1)
set(lwm2m_hardened_tlv "${CMAKE_CURRENT_BINARY_DIR}/wakaama-hardened/tlv.c")
file(WRITE "${lwm2m_hardened_tlv}" "${lwm2m_tlv_text}")
list(REMOVE_ITEM lwm2m_vendor_sources vendor/wakaama/data/tlv.c)
list(APPEND lwm2m_vendor_sources "${lwm2m_hardened_tlv}")
