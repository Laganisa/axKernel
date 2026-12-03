#include "manage/_nm.h"
#include "global/_debug.h"
#include "global/_io.h"
#include "tools/_asm.h"
#include "tools/_virtio.h"

/*
    네트워크 송신 및 관리 함수가 있는 파일
*/

extern dcb_t nic_device;

typedef struct __attribute__((packed))
{
    uint8_t hardware_type[2];
    uint8_t protocol_type[2];
    uint8_t hardware_size;
    uint8_t protocol_size;
    uint8_t operation[2];
    uint8_t sender_mac[6];
    uint8_t sender_ip[4];
    uint8_t target_mac[6];
    uint8_t target_ip[4];
} arp_packet_t;

typedef struct
{
    uint8_t is_valid;
    uint8_t ip[4];
    uint8_t mac[6];
} arp_cache_entry_t;

static const uint8_t nm_mac_addr[6] =
    {
        0x02, 0x00, 0x00, 0x00, 0x00, 0x01};
static uint8_t nm_ipv4_addr[4];
static uint8_t nm_ipv4_is_set;
static arp_cache_entry_t nm_arp_cache[DST_CACHE_SIZE];
static uint8_t nm_arp_next_entry;

static void nm_copy_bytes(uint8_t *dst, const uint8_t *src, uint32_t len)
{
    for (uint32_t i = 0; i < len; i++)
    {
        dst[i] = src[i];
    }
}

static uint8_t nm_bytes_equal(
    const uint8_t *left,
    const uint8_t *right,
    uint32_t len)
{
    for (uint32_t i = 0; i < len; i++)
    {
        if (left[i] != right[i])
        {
            return FALSE;
        }
    }

    return TRUE;
}

static void nm_arp_cache_update(const uint8_t ip[4], const uint8_t mac[6])
{
    if (ip == NULL || mac == NULL ||
        (ip[0] == 0 && ip[1] == 0 && ip[2] == 0 && ip[3] == 0))
    {
        return;
    }

    uint8_t slot = nm_arp_next_entry;
    uint8_t existing_slot = DST_CACHE_SIZE;
    uint8_t free_slot = DST_CACHE_SIZE;
    for (uint8_t i = 0; i < DST_CACHE_SIZE; i++)
    {
        if (nm_arp_cache[i].is_valid &&
            nm_bytes_equal(nm_arp_cache[i].ip, ip, sizeof(nm_arp_cache[i].ip)))
        {
            existing_slot = i;
            break;
        }
        if (!nm_arp_cache[i].is_valid && free_slot == DST_CACHE_SIZE)
        {
            free_slot = i;
        }
    }
    if (existing_slot != DST_CACHE_SIZE)
    {
        slot = existing_slot;
    }
    else if (free_slot != DST_CACHE_SIZE)
    {
        slot = free_slot;
    }

    nm_arp_cache[slot].is_valid = 1;
    nm_copy_bytes(nm_arp_cache[slot].ip, ip, sizeof(nm_arp_cache[slot].ip));
    nm_copy_bytes(nm_arp_cache[slot].mac, mac, sizeof(nm_arp_cache[slot].mac));
    nm_arp_next_entry = (uint8_t)((slot + 1) % DST_CACHE_SIZE);
}

static void nm_arp_receive(const uint8_t *data, uint16_t len)
{
    if (data == NULL || len < sizeof(arp_packet_t))
    {
        return;
    }

    const arp_packet_t *request = (const arp_packet_t *)data;
    if (request->hardware_type[0] != 0x00 ||
        request->hardware_type[1] != 0x01 ||
        request->protocol_type[0] != 0x08 ||
        request->protocol_type[1] != 0x00 ||
        request->hardware_size != 6 ||
        request->protocol_size != 4)
    {
        return;
    }

    nm_arp_cache_update(request->sender_ip, request->sender_mac);

    if (request->operation[0] != 0x00 ||
        request->operation[1] != 0x01 ||
        !nm_ipv4_is_set ||
        !nm_bytes_equal(request->target_ip, nm_ipv4_addr, sizeof(nm_ipv4_addr)))
    {
        return;
    }

    arp_packet_t reply = {0};
    reply.hardware_type[1] = 0x01;
    reply.protocol_type[0] = 0x08;
    reply.protocol_type[1] = 0x00;
    reply.hardware_size = 6;
    reply.protocol_size = 4;
    reply.operation[1] = 0x02;
    nm_copy_bytes(reply.sender_mac, nm_mac_addr, sizeof(reply.sender_mac));
    nm_copy_bytes(reply.sender_ip, nm_ipv4_addr, sizeof(reply.sender_ip));
    nm_copy_bytes(reply.target_mac, request->sender_mac, sizeof(reply.target_mac));
    nm_copy_bytes(reply.target_ip, request->sender_ip, sizeof(reply.target_ip));

    uint8_t target_mac[6];
    nm_copy_bytes(target_mac, request->sender_mac, sizeof(target_mac));
    nm_cap(target_mac, &reply, sizeof(reply), 0x0608);
}

/*
    전송하는 함수
*/
void nm_cap(uint8_t *dst, const void *data, uint16_t len, uint16_t type)
{
    enter("nm_cap");

    static packet_buf_t pkt;

    // VirtIO Header 초기화
    memset(&pkt.vhdr, 0, sizeof(pkt.vhdr));

    // Destination MAC
    memcpy(pkt.eth.dst_mac, dst, 6);

    // Source MAC
    nm_copy_bytes(pkt.eth.src_mac, nm_mac_addr, sizeof(nm_mac_addr));

    // EtherType
    pkt.eth.ethertype = type;

    // Payload
    nm_copy_bytes(pkt.payload, (const uint8_t *)data, len);

    uint32_t packet_size =
        sizeof(virtio_net_hdr_t) +
        sizeof(eth_frame_t) +
        len;

    // TX Queue
    VIRTIO_QUEUE_SEL = 1;

    tx_queue.desc[0].addr = (uint64_t)&pkt;
    tx_queue.desc[0].len = packet_size;
    tx_queue.desc[0].flags = 0;
    tx_queue.desc[0].next = 0;

    tx_queue.avail->flags = 0;
    tx_queue.avail->ring[tx_queue.avail->idx % VIRTIO_QUEUE_SIZE] = 0;

    virtio_mb();

    tx_queue.avail->idx++;

    virtio_mb();

    VIRTIO_QUEUE_NOTIFY = 1;

    puts("TX COMPLETE\n");
}

static unsigned char rx_packet_buffer[10 + 2048];

uint8_t nm_arp_set_ipv4(const uint8_t ip[4])
{
    if (ip == NULL)
    {
        return FALSE;
    }

    nm_copy_bytes(nm_ipv4_addr, ip, sizeof(nm_ipv4_addr));
    nm_ipv4_is_set = 1;
    return TRUE;
}

uint8_t nm_arp_lookup(const uint8_t ip[4], uint8_t mac[6])
{
    if (ip == NULL || mac == NULL)
    {
        return FALSE;
    }

    for (uint8_t i = 0; i < DST_CACHE_SIZE; i++)
    {
        if (nm_arp_cache[i].is_valid &&
            nm_bytes_equal(nm_arp_cache[i].ip, ip, sizeof(nm_arp_cache[i].ip)))
        {
            nm_copy_bytes(mac, nm_arp_cache[i].mac, sizeof(nm_arp_cache[i].mac));
            return TRUE;
        }
    }

    return FALSE;
}

uint8_t nm_arp_request(const uint8_t target_ip[4])
{
    if (!nm_ipv4_is_set || target_ip == NULL ||
        nm_bytes_equal(target_ip, nm_ipv4_addr, sizeof(nm_ipv4_addr)))
    {
        return FALSE;
    }

    arp_packet_t request = {0};
    uint8_t broadcast_mac[6] =
        {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

    request.hardware_type[1] = 0x01;
    request.protocol_type[0] = 0x08;
    request.protocol_type[1] = 0x00;
    request.hardware_size = 6;
    request.protocol_size = 4;
    request.operation[1] = 0x01;
    nm_copy_bytes(request.sender_mac, nm_mac_addr, sizeof(request.sender_mac));
    nm_copy_bytes(request.sender_ip, nm_ipv4_addr, sizeof(request.sender_ip));
    nm_copy_bytes(request.target_ip, target_ip, sizeof(request.target_ip));

    nm_cap(broadcast_mac, &request, sizeof(request), 0x0608);
    return TRUE;
}

uint64_t nm_discap()
{
    /* 네트워크에서 받은 패킷을 Network Manager로 전달 */
    if (rx_queue.used->idx == last_rx_used_idx)
    {
        return 0;
    }

    puts("RX SUCCESS\n");

    struct virtq_used_elem *elem =
        &rx_queue.used->ring[last_rx_used_idx % VIRTIO_QUEUE_SIZE];

    packet_buf_t *pkt =
        (packet_buf_t *)rx_packet_buffer;

    uint32_t frame_header_size =
        sizeof(virtio_net_hdr_t) + sizeof(eth_frame_t);
    if (elem->len >= frame_header_size &&
        pkt->eth.ethertype == 0x0608 &&
        elem->len - frame_header_size <= sizeof(pkt->payload))
    {
        nm_arp_receive(
            pkt->payload,
            (uint16_t)(elem->len - frame_header_size));
    }

    int16_t id = -1;

    for (int i = 0; i < NETWORK_CACHE_SIZE; i++)
    {
        if (nm_connect.is_alloc[i] == 0)
        {
            nm_connect.is_alloc[i] = 1;
            id = i;
            break;
        }
    }

    if (id == -1)
    {
        return -1; // 더 이상 패킷을 받을 수 없음
    }

    uint8_t now_pkt = (uint8_t)id;

    nm_connect.nmqueue.push(&(nm_connect.nmqueue), now_pkt);

    /*
     * RX packet → Network Manager
     */
    memcpy(
        nm_connect.payload_buf[now_pkt],
        pkt->payload,
        1500);

    /*
     * 사용한 descriptor 재등록
     */
    rx_queue.avail->ring[rx_queue.avail->idx % VIRTIO_QUEUE_SIZE] = elem->id;

    virtio_mb();

    rx_queue.avail->idx++;

    virtio_mb();

    VIRTIO_QUEUE_NOTIFY = 0;

    last_rx_used_idx++;

    return 1;
}

// ARP 코드가 들어갈 자리