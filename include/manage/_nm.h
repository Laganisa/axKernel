#ifndef __KERNEL_NM_H__
#define __KERNEL_NM_H__

#include "_defs.h"
#include "_types.h"
#include "_macro.h"
#include "manage/_dm.h"
#include "tools/_dstruc.h"

typedef struct __attribute__((packed)) virtio_net_hdr
{
    uint8_t flags;
    uint8_t gso_type;
    uint16_t hdr_len;
    uint16_t gso_size;
    uint16_t csum_start;
    uint16_t csum_offset;
    uint16_t num_buffers;

} virtio_net_hdr_t;

//
typedef struct __attribute__((packed)) eth_frame
{
    uint8_t dst_mac[6];
    uint8_t src_mac[6];
    uint16_t ethertype;
} eth_frame_t;

typedef struct __attribute__((packed))
{
    virtio_net_hdr_t vhdr;

    eth_frame_t eth;

    uint8_t payload[1500];

} packet_buf_t;

// 값 임시 매핑
#define NETWORK_CACHE_SIZE 10
#define DST_CACHE_SIZE 10

typedef struct NMv1_connect
{
    // 최근 목적지를 기억하는 캐시
    uint8_t is_dst[DST_CACHE_SIZE];
    uint8_t dst_buf[DST_CACHE_SIZE][6];

    // 할당여부를 봄
    uint8_t is_alloc[NETWORK_CACHE_SIZE];

    struct queue nmqueue;
    uint8_t nmbuf[NETWORK_CACHE_SIZE];

    // ! 나중에 동적할당으로 바꾸기
    uint8_t payload_buf[NETWORK_CACHE_SIZE][1500];
} NMv1_connect;

#define nm_connect (*(NMv1_connect *)NM_ADDR_START)
void nm_cap(uint8_t *dst, const void *data, uint16_t len, uint16_t type);
uint64_t nm_discap();
uint8_t nm_arp_set_ipv4(const uint8_t ip[4]);
uint8_t nm_arp_lookup(const uint8_t ip[4], uint8_t mac[6]);
uint8_t nm_arp_request(const uint8_t target_ip[4]);
void nm_init();
uint8_t nm_queue(NMv1_connect *queue, uint8_t cmd, uint8_t val); // 송신용도

// 송신 용도

// 수신용도
void net_RX_main(void);

#endif