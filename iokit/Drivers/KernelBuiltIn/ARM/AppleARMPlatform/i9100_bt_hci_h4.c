#include "i9100_bt_hci_h4.h"

static uint8_t ring_peek_at(const i9100_hci_ring_t *ring, uint32_t offset)
{
    return ring->buf[(ring->head + offset) & I9100_HCI_RING_MASK];
}

static void ring_consume(i9100_hci_ring_t *ring, uint32_t n)
{
    ring->head = (ring->head + n) & I9100_HCI_RING_MASK;
    ring->count -= n;
}

void i9100_hci_ring_init(i9100_hci_ring_t *ring)
{
    if (ring == NULL) {
        return;
    }
    ring->head = 0U;
    ring->tail = 0U;
    ring->count = 0U;
}

uint32_t i9100_hci_ring_used(const i9100_hci_ring_t *ring)
{
    if (ring == NULL) {
        return 0U;
    }
    return ring->count;
}

uint32_t i9100_hci_ring_free(const i9100_hci_ring_t *ring)
{
    if (ring == NULL) {
        return 0U;
    }
    return I9100_HCI_RING_SIZE - ring->count;
}

i9100_hci_status_t i9100_hci_ring_push(i9100_hci_ring_t *ring,
                                       const uint8_t *data,
                                       size_t len)
{
    size_t i;

    if (ring == NULL || (data == NULL && len > 0U)) {
        return I9100_HCI_ERR_INVAL;
    }
    if (len > (size_t)(I9100_HCI_RING_SIZE - ring->count)) {
        return I9100_HCI_ERR_OVERFLOW;
    }
    for (i = 0U; i < len; i++) {
        ring->buf[ring->tail] = data[i];
        ring->tail = (ring->tail + 1U) & I9100_HCI_RING_MASK;
    }
    ring->count += (uint32_t)len;
    return I9100_HCI_OK;
}

i9100_hci_status_t i9100_hci_ring_pop_frame(i9100_hci_ring_t *ring,
                                            i9100_hci_frame_t *out_frame)
{
    uint8_t pkt_type;
    uint8_t hdr_len;
    uint16_t payload_len;
    uint32_t total_len;
    uint32_t i;

    if (ring == NULL || out_frame == NULL) {
        return I9100_HCI_ERR_INVAL;
    }
    if (ring->count == 0U) {
        return I9100_HCI_ERR_INCOMPLETE;
    }

    pkt_type = ring_peek_at(ring, 0U);
    if (pkt_type == I9100_HCI_H4_CMD) {
        hdr_len = 3U;
    } else if (pkt_type == I9100_HCI_H4_ACL) {
        hdr_len = 4U;
    } else if (pkt_type == I9100_HCI_H4_EVT) {
        hdr_len = 2U;
    } else {
        return I9100_HCI_ERR_BAD_PKT_TYPE;
    }

    if (ring->count < (uint32_t)(1U + hdr_len)) {
        return I9100_HCI_ERR_INCOMPLETE;
    }

    if (pkt_type == I9100_HCI_H4_CMD) {
        payload_len = (uint16_t)ring_peek_at(ring, 3U);
    } else if (pkt_type == I9100_HCI_H4_ACL) {
        uint16_t lo = (uint16_t)ring_peek_at(ring, 3U);
        uint16_t hi = (uint16_t)ring_peek_at(ring, 4U);
        payload_len = (uint16_t)(lo | (hi << 8U));
    } else {
        payload_len = (uint16_t)ring_peek_at(ring, 2U);
    }

    if (payload_len > I9100_HCI_MAX_PAYLOAD) {
        return I9100_HCI_ERR_OVERFLOW;
    }

    total_len = 1U + (uint32_t)hdr_len + (uint32_t)payload_len;
    if (ring->count < total_len) {
        return I9100_HCI_ERR_INCOMPLETE;
    }

    out_frame->pkt_type = pkt_type;
    out_frame->header_len = hdr_len;
    out_frame->payload_len = payload_len;
    for (i = 0U; i < (uint32_t)hdr_len; i++) {
        out_frame->header[i] = ring_peek_at(ring, 1U + i);
    }
    for (i = 0U; i < (uint32_t)payload_len; i++) {
        out_frame->payload[i] = ring_peek_at(ring, 1U + (uint32_t)hdr_len + i);
    }

    ring_consume(ring, total_len);
    return I9100_HCI_OK;
}

i9100_hci_status_t i9100_hci_build_cmd(uint16_t opcode,
                                       const uint8_t *params,
                                       uint8_t param_len,
                                       uint8_t *out_buf,
                                       size_t out_cap,
                                       size_t *out_len)
{
    size_t needed = 4U + (size_t)param_len;
    size_t i;

    if (out_buf == NULL || out_len == NULL || (params == NULL && param_len > 0U)) {
        return I9100_HCI_ERR_INVAL;
    }
    if (out_cap < needed) {
        return I9100_HCI_ERR_OVERFLOW;
    }

    out_buf[0] = I9100_HCI_H4_CMD;
    out_buf[1] = (uint8_t)(opcode & 0xFFU);
    out_buf[2] = (uint8_t)((opcode >> 8U) & 0xFFU);
    out_buf[3] = param_len;
    for (i = 0U; i < (size_t)param_len; i++) {
        out_buf[4U + i] = params[i];
    }

    *out_len = needed;
    return I9100_HCI_OK;
}

i9100_hci_status_t i9100_hci_build_acl(uint16_t handle_flags,
                                       const uint8_t *data,
                                       uint16_t data_len,
                                       uint8_t *out_buf,
                                       size_t out_cap,
                                       size_t *out_len)
{
    size_t needed = 5U + (size_t)data_len;
    size_t i;

    if (out_buf == NULL || out_len == NULL || (data == NULL && data_len > 0U)) {
        return I9100_HCI_ERR_INVAL;
    }
    if (out_cap < needed) {
        return I9100_HCI_ERR_OVERFLOW;
    }

    out_buf[0] = I9100_HCI_H4_ACL;
    out_buf[1] = (uint8_t)(handle_flags & 0xFFU);
    out_buf[2] = (uint8_t)((handle_flags >> 8U) & 0xFFU);
    out_buf[3] = (uint8_t)(data_len & 0xFFU);
    out_buf[4] = (uint8_t)((data_len >> 8U) & 0xFFU);
    for (i = 0U; i < (size_t)data_len; i++) {
        out_buf[5U + i] = data[i];
    }

    *out_len = needed;
    return I9100_HCI_OK;
}

i9100_hci_status_t i9100_hci_build_reset(uint8_t *out_buf,
                                         size_t out_cap,
                                         size_t *out_len)
{
    return i9100_hci_build_cmd(I9100_HCI_OP_RESET, NULL, 0U, out_buf, out_cap, out_len);
}

i9100_hci_status_t i9100_hci_build_download_minidriver(uint8_t *out_buf,
                                                       size_t out_cap,
                                                       size_t *out_len)
{
    return i9100_hci_build_cmd(I9100_BCM_OP_DOWNLOAD_MINIDRIVER, NULL, 0U, out_buf, out_cap, out_len);
}

i9100_hci_status_t i9100_hci_build_update_baudrate(uint32_t baudrate,
                                                   uint8_t *out_buf,
                                                   size_t out_cap,
                                                   size_t *out_len)
{
    uint8_t params[6];

    if (baudrate == 0U) {
        return I9100_HCI_ERR_INVAL;
    }
    params[0] = 0x00U;
    params[1] = 0x00U;
    params[2] = (uint8_t)(baudrate & 0xFFU);
    params[3] = (uint8_t)((baudrate >> 8U) & 0xFFU);
    params[4] = (uint8_t)((baudrate >> 16U) & 0xFFU);
    params[5] = (uint8_t)((baudrate >> 24U) & 0xFFU);
    return i9100_hci_build_cmd(I9100_BCM_OP_UPDATE_BAUDRATE, params, 6U, out_buf, out_cap, out_len);
}

i9100_hci_status_t i9100_hci_decode_cmd_complete(const i9100_hci_frame_t *frame,
                                                 i9100_hci_cmd_complete_t *out_cc)
{
    if (frame == NULL || out_cc == NULL) {
        return I9100_HCI_ERR_INVAL;
    }
    if (frame->pkt_type != I9100_HCI_H4_EVT || frame->header_len < 2U) {
        return I9100_HCI_ERR_MALFORMED;
    }
    if (frame->header[0] != I9100_HCI_EVT_CMD_COMPLETE) {
        return I9100_HCI_ERR_MALFORMED;
    }
    if (frame->payload_len < 4U) {
        return I9100_HCI_ERR_MALFORMED;
    }

    out_cc->num_hci_cmd_pkts = frame->payload[0];
    out_cc->opcode = (uint16_t)((uint16_t)frame->payload[1] |
                                ((uint16_t)frame->payload[2] << 8U));
    out_cc->status = frame->payload[3];
    if (frame->payload_len > 4U) {
        out_cc->return_params = frame->payload + 4U;
        out_cc->return_params_len = (uint8_t)(frame->payload_len - 4U);
    } else {
        out_cc->return_params = NULL;
        out_cc->return_params_len = 0U;
    }
    return I9100_HCI_OK;
}

i9100_hci_status_t i9100_hcd_stream_init(i9100_hcd_stream_t *stream,
                                         const uint8_t *hcd_data,
                                         size_t hcd_len)
{
    if (stream == NULL || (hcd_data == NULL && hcd_len > 0U)) {
        return I9100_HCI_ERR_INVAL;
    }
    stream->data = hcd_data;
    stream->len = hcd_len;
    stream->offset = 0U;
    stream->record_index = 0U;
    return I9100_HCI_OK;
}

i9100_hci_status_t i9100_hcd_stream_next(i9100_hcd_stream_t *stream,
                                         uint8_t *out_h4_buf,
                                         size_t out_cap,
                                         size_t *out_h4_len,
                                         uint16_t *out_opcode)
{
    uint16_t opcode;
    uint8_t param_len;
    size_t rem;
    i9100_hci_status_t st;

    if (stream == NULL || out_h4_buf == NULL || out_h4_len == NULL) {
        return I9100_HCI_ERR_INVAL;
    }
    if (stream->offset == stream->len) {
        return I9100_HCI_ERR_EOF;
    }
    rem = stream->len - stream->offset;
    if (rem < 3U) {
        return I9100_HCI_ERR_MALFORMED;
    }

    opcode = (uint16_t)((uint16_t)stream->data[stream->offset] |
                        ((uint16_t)stream->data[stream->offset + 1U] << 8U));
    param_len = stream->data[stream->offset + 2U];
    if ((size_t)param_len > (rem - 3U)) {
        return I9100_HCI_ERR_MALFORMED;
    }

    st = i9100_hci_build_cmd(opcode,
                             stream->data + stream->offset + 3U,
                             param_len,
                             out_h4_buf,
                             out_cap,
                             out_h4_len);
    if (st != I9100_HCI_OK) {
        return st;
    }

    if (out_opcode != NULL) {
        *out_opcode = opcode;
    }
    stream->offset += 3U + (size_t)param_len;
    stream->record_index += 1U;
    return I9100_HCI_OK;
}
