#ifndef __KERNEL_VSER_H__
#define __KERNEL_VSER_H__

#include "_types.h"

#define VSER_PROTOCOL_MAJOR 1
#define VSER_PROTOCOL_MINOR 0
#define VSER_MAX_PAYLOAD 512

#define VSER_CAP_STATUS 0x01
#define VSER_CAP_PROCESS_LIST 0x02
#define VSER_CAP_PAGE_WALK 0x04
#define VSER_CAP_MEMORY 0x08

#define VSER_MSG_HELLO 0x01
#define VSER_MSG_GET_STATUS 0x02
#define VSER_MSG_GET_PROCESS_LIST 0x03
#define VSER_MSG_GET_PAGE_WALK 0x04
#define VSER_MSG_GET_MEMORY 0x05
#define VSER_MSG_PING 0x06

#define VSER_EVENT_KERNEL_READY 0x40
#define VSER_EVENT_STATUS 0x41

#define VSER_MSG_HELLO_ACK 0x81
#define VSER_MSG_STATUS 0x82
#define VSER_MSG_PROCESS_LIST 0x83
#define VSER_MSG_PAGE_WALK 0x84
#define VSER_MSG_MEMORY 0x85
#define VSER_MSG_PONG 0x86
#define VSER_MSG_ERROR 0xFF

void vser_init(void);
int vser_irq_handle(uint32_t irq);
int vser_status_event(void);

#endif
