#ifndef I9100_BT_HCI_H4_H
#define I9100_BT_HCI_H4_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* HCI H4 Packet Indicators */
#define I9100_HCI_H4_CMD                    0x01U
#define I9100_HCI_H4_ACL                    0x02U
#define I9100_HCI_H4_EVT                    0x04U

/* HCI Event Codes */
#define I9100_HCI_EVT_CMD_COMPLETE          0x0EU

/* Standard & Broadcom BCM4330 HCI Opcodes */
#define I9100_HCI_OP_RESET                  0x0C03U
#define I9100_BCM_OP_UPDATE_BAUDRATE        0xFC18U
#define I9100_BCM_OP_DOWNLOAD_MINIDRIVER    0xFC2EU
#define I9100_BCM_OP_WRITE_RAM              0xFC4CU
#define I9100_BCM_OP_LAUNCH_RAM             0xFC4EU

/* Power-of-2 Ring Buffer Geometry (zero modulo arithmetic) */
#define I9100_HCI_RING_SIZE                 2048U
#define I9100_HCI_RING_MASK                 (I9100_HCI_RING_SIZE - 1U)

/* Maximum payload supported in parsed frame struct */
#define I9100_HCI_MAX_PAYLOAD               1024U
#define I9100_HCI_MAX_HEADER                4U

typedef enum {
    I9100_HCI_OK = 0,
    I9100_HCI_ERR_INVAL = -1,
    I9100_HCI_ERR_INCOMPLETE = -2,
    I9100_HCI_ERR_OVERFLOW = -3,
    I9100_HCI_ERR_BAD_PKT_TYPE = -4,
    I9100_HCI_ERR_MALFORMED = -5,
    I9100_HCI_ERR_EOF = -6
} i9100_hci_status_t;

typedef struct {
    uint8_t buf[I9100_HCI_RING_SIZE];
    uint32_t head; /* read index */
    uint32_t tail; /* write index */
    uint32_t count;
} i9100_hci_ring_t;

typedef struct {
    uint8_t pkt_type;
    uint8_t header_len;
    uint8_t header[I9100_HCI_MAX_HEADER];
    uint16_t payload_len;
    uint8_t payload[I9100_HCI_MAX_PAYLOAD];
} i9100_hci_frame_t;

typedef struct {
    uint8_t num_hci_cmd_pkts;
    uint16_t opcode;
    uint8_t status;
    const uint8_t *return_params;
    uint8_t return_params_len;
} i9100_hci_cmd_complete_t;

typedef struct {
    const uint8_t *data;
    size_t len;
    size_t offset;
    uint32_t record_index;
} i9100_hcd_stream_t;

/* Ring buffer operations */
void i9100_hci_ring_init(i9100_hci_ring_t *ring);
uint32_t i9100_hci_ring_used(const i9100_hci_ring_t *ring);
uint32_t i9100_hci_ring_free(const i9100_hci_ring_t *ring);
i9100_hci_status_t i9100_hci_ring_push(i9100_hci_ring_t *ring,
                                       const uint8_t *data,
                                       size_t len);
i9100_hci_status_t i9100_hci_ring_pop_frame(i9100_hci_ring_t *ring,
                                            i9100_hci_frame_t *out_frame);

/* HCI H4 frame builders */
i9100_hci_status_t i9100_hci_build_cmd(uint16_t opcode,
                                       const uint8_t *params,
                                       uint8_t param_len,
                                       uint8_t *out_buf,
                                       size_t out_cap,
                                       size_t *out_len);

i9100_hci_status_t i9100_hci_build_acl(uint16_t handle_flags,
                                       const uint8_t *data,
                                       uint16_t data_len,
                                       uint8_t *out_buf,
                                       size_t out_cap,
                                       size_t *out_len);

i9100_hci_status_t i9100_hci_build_reset(uint8_t *out_buf,
                                         size_t out_cap,
                                         size_t *out_len);

i9100_hci_status_t i9100_hci_build_download_minidriver(uint8_t *out_buf,
                                                       size_t out_cap,
                                                       size_t *out_len);

i9100_hci_status_t i9100_hci_build_update_baudrate(uint32_t baudrate,
                                                   uint8_t *out_buf,
                                                   size_t out_cap,
                                                   size_t *out_len);

/* Decode Command Complete (0x0E) event from a parsed H4 Event frame. */
i9100_hci_status_t i9100_hci_decode_cmd_complete(const i9100_hci_frame_t *frame,
                                                 i9100_hci_cmd_complete_t *out_cc);

/* Broadcom .hcd firmware patch record streamer (emits H4 Command frames). */
i9100_hci_status_t i9100_hcd_stream_init(i9100_hcd_stream_t *stream,
                                         const uint8_t *hcd_data,
                                         size_t hcd_len);

i9100_hci_status_t i9100_hcd_stream_next(i9100_hcd_stream_t *stream,
                                         uint8_t *out_h4_buf,
                                         size_t out_cap,
                                         size_t *out_h4_len,
                                         uint16_t *out_opcode);

#ifdef __cplusplus
}
#endif

#endif /* I9100_BT_HCI_H4_H */
