#include "_defs.h"
#include "global/_dtb.h"
#include "global/_io.h"
#include "handler/_gic.h"
#include "tools/_virtio.h"
#include "tools/_vser.h"
#include "tools/_vser_internal.h"

#define VSER_MMIO_INTERRUPT_STATUS 0x060
#define VSER_MMIO_INTERRUPT_ACK 0x064
#define VSER_MMIO_DEVICE_ID 0x008
#define VSER_MMIO_STATUS_FAILED 0x80
#define VSER_QUEUE_RX 0
#define VSER_QUEUE_TX 1
#define VSER_RX_BUFFER_SIZE 256
#define VSER_TX_SLOT_COUNT 4
#define VSER_FRAME_HEADER_SIZE 20
#define VSER_FRAME_SIZE (VSER_FRAME_HEADER_SIZE + VSER_MAX_PAYLOAD)
static unsigned char vser_queue_storage[2][VIRTIO_QUEUE_STORAGE]
    __attribute__((aligned(4096)));
static unsigned char vser_rx_buffer[VIRTIO_QUEUE_SIZE][VSER_RX_BUFFER_SIZE]
    __attribute__((aligned(16)));
static unsigned char vser_tx_buffer[VSER_TX_SLOT_COUNT][VSER_FRAME_SIZE]
    __attribute__((aligned(16)));
static unsigned char vser_rx_frame[VSER_FRAME_SIZE];
static virtio_queue_state vser_queue[2];
static uint16_t vser_rx_used_idx;
static uint16_t vser_tx_used_idx;
static uint16_t vser_tx_avail_idx;
static uint16_t vser_rx_frame_len;
static uint8_t vser_tx_busy[VSER_TX_SLOT_COUNT];
static uint32_t vser_tx_drop_count;
static uint8_t vser_ready;

static uint16_t vser_get_u16(const uint8_t *data)
{
    return (uint16_t)data[0] | ((uint16_t)data[1] << 8);
}

static uint32_t vser_get_u32(const uint8_t *data)
{
    return (uint32_t)data[0] |
           ((uint32_t)data[1] << 8) |
           ((uint32_t)data[2] << 16) |
           ((uint32_t)data[3] << 24);
}

static void vser_put_u16(uint8_t *data, uint16_t value)
{
    data[0] = (uint8_t)value;
    data[1] = (uint8_t)(value >> 8);
}

static void vser_put_u32(uint8_t *data, uint32_t value)
{
    data[0] = (uint8_t)value;
    data[1] = (uint8_t)(value >> 8);
    data[2] = (uint8_t)(value >> 16);
    data[3] = (uint8_t)(value >> 24);
}

static uint32_t vser_crc_update(uint32_t crc, const uint8_t *data, uint32_t len)
{
    for (uint32_t i = 0; i < len; ++i)
    {
        crc ^= data[i];
        for (uint8_t bit = 0; bit < 8; ++bit)
        {
            crc = (crc >> 1) ^ (0xEDB88320U & (0U - (crc & 1U)));
        }
    }

    return crc;
}

static uint32_t vser_frame_crc(const uint8_t *frame, uint32_t payload_len)
{
    uint32_t crc = 0xFFFFFFFFU;
    crc = vser_crc_update(crc, frame + 4, 12);
    crc = vser_crc_update(crc, frame + VSER_FRAME_HEADER_SIZE, payload_len);
    return crc ^ 0xFFFFFFFFU;
}

int vser_send_frame(
    uint8_t type,
    uint16_t flags,
    uint32_t seq,
    const uint8_t *payload,
    uint16_t payload_len)
{
    if (!vser_ready || payload_len > VSER_MAX_PAYLOAD)
    {
        return -1;
    }

    uint16_t slot;
    for (slot = 0; slot < VSER_TX_SLOT_COUNT; ++slot)
    {
        if (vser_tx_busy[slot] == 0)
        {
            break;
        }
    }

    if (slot == VSER_TX_SLOT_COUNT)
    {
        vser_tx_drop_count++;
        return -1;
    }

    uint8_t *frame = vser_tx_buffer[slot];
    frame[0] = 'A';
    frame[1] = 'X';
    frame[2] = 'V';
    frame[3] = 'S';
    frame[4] = VSER_PROTOCOL_MAJOR;
    frame[5] = type;
    vser_put_u16(frame + 6, flags);
    vser_put_u32(frame + 8, seq);
    vser_put_u32(frame + 12, payload_len);
    frame[16] = 0;
    frame[17] = 0;
    frame[18] = 0;
    frame[19] = 0;

    for (uint16_t i = 0; i < payload_len; ++i)
    {
        frame[VSER_FRAME_HEADER_SIZE + i] = payload[i];
    }

    vser_put_u32(frame + 16, vser_frame_crc(frame, payload_len));

    virtio_queue_state *queue = &vser_queue[VSER_QUEUE_TX];
    queue->desc[slot].addr = (uint64_t)(uintptr_t)frame;
    queue->desc[slot].len = VSER_FRAME_HEADER_SIZE + payload_len;
    queue->desc[slot].flags = 0;
    queue->desc[slot].next = 0;

    vser_tx_busy[slot] = 1;
    queue->avail->ring[vser_tx_avail_idx % queue->size] = slot;
    virtio_mb();
    vser_tx_avail_idx++;
    queue->avail->idx = vser_tx_avail_idx;
    virtio_mb();
    virtio_mmio_notify_queue(g_virtio_serial_base, VSER_QUEUE_TX);

    return 0;
}

uint32_t vser_tx_dropped_count(void)
{
    return vser_tx_drop_count;
}

static void vser_frame_remove(uint16_t len)
{
    for (uint16_t i = len; i < vser_rx_frame_len; ++i)
    {
        vser_rx_frame[i - len] = vser_rx_frame[i];
    }
    vser_rx_frame_len -= len;
}

static void vser_parse_frames(void)
{
    while (vser_rx_frame_len >= 4)
    {
        if (vser_rx_frame[0] != 'A' || vser_rx_frame[1] != 'X' ||
            vser_rx_frame[2] != 'V' || vser_rx_frame[3] != 'S')
        {
            vser_frame_remove(1);
            continue;
        }

        if (vser_rx_frame_len < VSER_FRAME_HEADER_SIZE)
        {
            return;
        }

        uint32_t payload_len = vser_get_u32(vser_rx_frame + 12);
        if (vser_rx_frame[4] != VSER_PROTOCOL_MAJOR ||
            payload_len > VSER_MAX_PAYLOAD)
        {
            vser_frame_remove(1);
            continue;
        }

        uint16_t frame_len = VSER_FRAME_HEADER_SIZE + (uint16_t)payload_len;
        if (vser_rx_frame_len < frame_len)
        {
            return;
        }

        uint32_t expected_crc = vser_get_u32(vser_rx_frame + 16);
        if (expected_crc != vser_frame_crc(vser_rx_frame, payload_len))
        {
            vser_frame_remove(1);
            continue;
        }

        uint16_t flags = vser_get_u16(vser_rx_frame + 6);
        if (flags == 0)
        {
            vser_handle_request(
                vser_rx_frame[5],
                vser_get_u32(vser_rx_frame + 8),
                vser_rx_frame + VSER_FRAME_HEADER_SIZE,
                (uint16_t)payload_len);
        }

        vser_frame_remove(frame_len);
    }
}

static void vser_feed(const uint8_t *data, uint32_t len)
{
    for (uint32_t i = 0; i < len; ++i)
    {
        if (vser_rx_frame_len == VSER_FRAME_SIZE)
        {
            vser_frame_remove(1);
        }
        vser_rx_frame[vser_rx_frame_len++] = data[i];
        vser_parse_frames();
    }
}

static void vser_rx_requeue(uint16_t desc_id)
{
    virtio_queue_state *queue = &vser_queue[VSER_QUEUE_RX];
    queue->desc[desc_id].addr =
        (uint64_t)(uintptr_t)vser_rx_buffer[desc_id];
    queue->desc[desc_id].len = VSER_RX_BUFFER_SIZE;
    queue->desc[desc_id].flags = 2;
    queue->desc[desc_id].next = 0;
    queue->avail->ring[queue->avail->idx % queue->size] = desc_id;
    virtio_mb();
    queue->avail->idx++;
    virtio_mb();
}

static void vser_rx_complete(void)
{
    virtio_queue_state *queue = &vser_queue[VSER_QUEUE_RX];
    uint8_t is_requeued = 0;

    virtio_mb();
    while (vser_rx_used_idx != queue->used->idx)
    {
        struct virtq_used_elem *used =
            &queue->used->ring[vser_rx_used_idx % queue->size];
        uint32_t desc_id = used->id;
        uint32_t len = used->len;
        vser_rx_used_idx++;

        if (desc_id < queue->size)
        {
            if (len <= VSER_RX_BUFFER_SIZE)
            {
                vser_feed(vser_rx_buffer[desc_id], len);
            }
            vser_rx_requeue((uint16_t)desc_id);
            is_requeued = 1;
        }

        virtio_mb();
    }

    if (is_requeued)
    {
        virtio_mmio_notify_queue(g_virtio_serial_base, VSER_QUEUE_RX);
    }
}

static void vser_tx_complete(void)
{
    virtio_queue_state *queue = &vser_queue[VSER_QUEUE_TX];

    virtio_mb();
    while (vser_tx_used_idx != queue->used->idx)
    {
        struct virtq_used_elem *used =
            &queue->used->ring[vser_tx_used_idx % queue->size];
        if (used->id < VSER_TX_SLOT_COUNT)
        {
            vser_tx_busy[used->id] = 0;
        }
        vser_tx_used_idx++;
        virtio_mb();
    }
}

static int vser_queue_init(uint32_t version)
{
    int ret;

    if (version == 1)
    {
        vq_init(g_virtio_serial_base);
    }
    else if (vq_init_v2(g_virtio_serial_base) < 0)
    {
        return -1;
    }

    for (uint16_t i = 0; i < 2; ++i)
    {
        if (version == 1)
        {
            ret = vq_setup_v1(
                g_virtio_serial_base,
                i,
                vser_queue_storage[i],
                &vser_queue[i]);
        }
        else
        {
            ret = vq_setup_v2(
                g_virtio_serial_base,
                i,
                vser_queue_storage[i],
                &vser_queue[i]);
        }

        if (ret < 0)
        {
            return -1;
        }
    }

    if (vser_queue[VSER_QUEUE_RX].size == 0 ||
        vser_queue[VSER_QUEUE_TX].size < VSER_TX_SLOT_COUNT)
    {
        puts("VirtIO Serial queue too small\n");
        return -1;
    }

    virtio_queue_state *rx_queue = &vser_queue[VSER_QUEUE_RX];
    for (uint16_t i = 0; i < rx_queue->size; ++i)
    {
        rx_queue->desc[i].addr =
            (uint64_t)(uintptr_t)vser_rx_buffer[i];
        rx_queue->desc[i].len = VSER_RX_BUFFER_SIZE;
        rx_queue->desc[i].flags = 2;
        rx_queue->desc[i].next = 0;
        rx_queue->avail->ring[i] = i;
    }
    rx_queue->avail->idx = rx_queue->size;

    if (version == 1)
    {
        vq_start_v1(g_virtio_serial_base);
    }
    else
    {
        vq_start_v2(g_virtio_serial_base);
    }

    return 0;
}

void vser_init(void)
{
    if (g_virtio_serial_base == 0)
    {
        return;
    }

    if (VIRTIO_TOT_REG(g_virtio_serial_base, VSER_MMIO_DEVICE_ID) != 3)
    {
        puts("VirtIO Serial device ID mismatch\n");
        return;
    }

    uint32_t version = virtio_mmio_version(g_virtio_serial_base);
    if ((version != 1 && version != 2) ||
        vser_queue_init(version) < 0)
    {
        VIRTIO_TOT_REG(g_virtio_serial_base, 0x070) |=
            VSER_MMIO_STATUS_FAILED;
        puts("VirtIO Serial initialization failed\n");
        return;
    }

    vser_ready = 1;
    if (g_virtio_serial_irq >= 32 && g_virtio_serial_irq < 1020)
    {
        gic_set_target_cpu0(g_virtio_serial_irq);
        gic_set_priority(g_virtio_serial_irq, 0x80);
        gic_enable_irq(g_virtio_serial_irq);
    }
    else
    {
        puts("VirtIO Serial IRQ unavailable\n");
        vser_ready = 0;
        return;
    }

    uint8_t payload[8];
    vser_put_u16(payload, VSER_PROTOCOL_MAJOR);
    vser_put_u16(payload + 2, VSER_PROTOCOL_MINOR);
    vser_put_u32(
        payload + 4,
        VSER_CAP_STATUS | VSER_CAP_PROCESS_LIST |
            VSER_CAP_PAGE_WALK | VSER_CAP_MEMORY);
    vser_send_frame(
        VSER_EVENT_KERNEL_READY, 0, 0, payload, sizeof(payload));
}

int vser_irq_handle(uint32_t irq)
{
    if (!vser_ready || irq != g_virtio_serial_irq)
    {
        return 0;
    }

    uint32_t status =
        VIRTIO_TOT_REG(g_virtio_serial_base, VSER_MMIO_INTERRUPT_STATUS);
    if (status != 0)
    {
        VIRTIO_TOT_REG(g_virtio_serial_base, VSER_MMIO_INTERRUPT_ACK) = status;
    }

    vser_rx_complete();
    vser_tx_complete();
    return 1;
}
