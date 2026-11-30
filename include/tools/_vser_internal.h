#ifndef __KERNEL_VSER_INTERNAL_H__
#define __KERNEL_VSER_INTERNAL_H__

#include "_types.h"

int vser_send_frame(
    uint8_t type,
    uint16_t flags,
    uint32_t seq,
    const uint8_t *payload,
    uint16_t payload_len);
uint32_t vser_tx_dropped_count(void);
void vser_handle_request(
    uint8_t type,
    uint32_t seq,
    const uint8_t *request,
    uint16_t request_len);

#endif
