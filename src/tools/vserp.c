#include "_defs.h"
#include "_sect.h"
#include "manage/_mm.h"
#include "manage/_pm.h"
#include "tools/_vser.h"
#include "tools/_vser_internal.h"

#define VSERP_FLAG_MORE 0x0001
#define VSERP_PROCESS_PAGE_COUNT 15
#define VSERP_MEMORY_MAX (VSER_MAX_PAYLOAD - 10)

extern pcb_t *current_proc;

static uint16_t vserp_get_u16(const uint8_t *data)
{
    return (uint16_t)data[0] | ((uint16_t)data[1] << 8);
}

static uint64_t vserp_get_u64(const uint8_t *data)
{
    uint64_t value = 0;
    for (uint8_t i = 0; i < 8; ++i)
    {
        value |= (uint64_t)data[i] << (i * 8);
    }

    return value;
}

static void vserp_put_u16(uint8_t *data, uint16_t value)
{
    data[0] = (uint8_t)value;
    data[1] = (uint8_t)(value >> 8);
}

static void vserp_put_u32(uint8_t *data, uint32_t value)
{
    data[0] = (uint8_t)value;
    data[1] = (uint8_t)(value >> 8);
    data[2] = (uint8_t)(value >> 16);
    data[3] = (uint8_t)(value >> 24);
}

static void vserp_put_u64(uint8_t *data, uint64_t value)
{
    vserp_put_u32(data, (uint32_t)value);
    vserp_put_u32(data + 4, (uint32_t)(value >> 32));
}

static uint16_t vserp_status_payload(uint8_t *payload)
{
    uint16_t offset = 0;
    uint16_t alloc_count = 0;
    uint8_t proc_id = 0xFF;
    uint8_t proc_state = 0xFF;

    for (uint16_t i = 0; i < MAX_PCB_SIZE; ++i)
    {
        if (pm_object->is_alloc[i] != 0)
        {
            alloc_count++;
        }
    }

    if (current_proc != NULL)
    {
        proc_id = current_proc->id;
        proc_state = current_proc->state;
    }

    vserp_put_u64(payload + offset, KERNEL_TEXT_START);
    offset += 8;
    vserp_put_u64(payload + offset, KERNEL_DATA_END);
    offset += 8;
    vserp_put_u64(payload + offset, KERNEL_HEAP_START);
    offset += 8;
    vserp_put_u64(payload + offset, KERNEL_HEAP_END);
    offset += 8;
    vserp_put_u64(payload + offset, USER_PROC_START);
    offset += 8;
    vserp_put_u64(payload + offset, USER_PROC_END);
    offset += 8;
    vserp_put_u64(payload + offset, USER_FILE_START);
    offset += 8;
    vserp_put_u64(payload + offset, USER_FILE_END);
    offset += 8;
    vserp_put_u16(payload + offset, mm_stack.sp_top);
    offset += 2;
    vserp_put_u16(payload + offset, mm_stack.sp_bot);
    offset += 2;
    vserp_put_u16(payload + offset, mm_stack.sp_temp);
    offset += 2;
    vserp_put_u16(payload + offset, alloc_count);
    offset += 2;
    payload[offset++] = proc_id;
    payload[offset++] = proc_state;
    vserp_put_u32(payload + offset, vser_tx_dropped_count());
    offset += 4;

    return offset;
}

int vser_status_event(void)
{
    uint8_t payload[96];
    uint16_t payload_len = vserp_status_payload(payload);
    return vser_send_frame(VSER_EVENT_STATUS, 0, 0, payload, payload_len);
}

static int vserp_mem_allowed(uint64_t addr, uint64_t len)
{
    if (len == 0 || addr + len < addr)
    {
        return 0;
    }

    uint64_t end = addr + len;

    if ((addr >= KERNEL_TEXT_START && end <= KERNEL_DATA_END) ||
        (addr >= KERNEL_STACK_START && end <= KERNEL_STACK_END) ||
        (addr >= KERNEL_HEAP_START && end <= KERNEL_HEAP_END) ||
        (addr >= MM_ADDR_START && end <= MM_ADDR_END) ||
        (addr >= PM_ADDR_START && end <= PM_ADDR_END) ||
        (addr >= FM_ADDR_START && end <= FM_ADDR_END) ||
        (addr >= DM_ADDR_START && end <= DM_ADDR_END) ||
        (addr >= NM_ADDR_START && end <= NM_ADDR_END) ||
        (addr >= GM_ADDR_START && end <= GM_ADDR_END) ||
        (addr >= USER_PROC_START && end <= USER_PROC_END) ||
        (addr >= USER_FILE_START && end <= USER_FILE_END))
    {
        return 1;
    }

    return 0;
}

static void vserp_reply_error(uint32_t seq, uint8_t request_type, uint8_t error)
{
    uint8_t payload[2] = {request_type, error};
    vser_send_frame(VSER_MSG_ERROR, 0, seq, payload, sizeof(payload));
}

static void vserp_process_list(
    uint32_t seq,
    const uint8_t *request,
    uint16_t request_len)
{
    if (request_len != 2)
    {
        vserp_reply_error(seq, VSER_MSG_GET_PROCESS_LIST, 1);
        return;
    }

    uint16_t cursor = vserp_get_u16(request);
    if (cursor > MAX_PCB_SIZE)
    {
        vserp_reply_error(seq, VSER_MSG_GET_PROCESS_LIST, 1);
        return;
    }

    uint8_t payload[VSER_MAX_PAYLOAD];
    uint16_t offset = 4;
    uint16_t count = 0;
    uint16_t next = cursor;

    while (next < MAX_PCB_SIZE && count < VSERP_PROCESS_PAGE_COUNT)
    {
        uint16_t index = next++;
        if (pm_object->is_alloc[index] == 0 ||
            index + 1 >= MAX_PCB_SIZE)
        {
            continue;
        }

        pcb_t *proc = &pm_object->PMv1_mem[index + 1];
        payload[offset++] = proc->id;
        payload[offset++] = proc->p_id;
        payload[offset++] = proc->state;
        payload[offset++] = proc->page_i != NULL ? 1 : 0;
        vserp_put_u16(payload + offset, proc->mm_addr);
        offset += 2;
        vserp_put_u16(payload + offset, 0);
        offset += 2;
        vserp_put_u64(payload + offset, proc->heap_start);
        offset += 8;
        vserp_put_u64(payload + offset, proc->heap_break);
        offset += 8;
        vserp_put_u64(payload + offset, proc->heap_limit);
        offset += 8;
        count++;
    }

    vserp_put_u16(payload, next);
    vserp_put_u16(payload + 2, count);
    vser_send_frame(
        VSER_MSG_PROCESS_LIST,
        next < MAX_PCB_SIZE ? VSERP_FLAG_MORE : 0,
        seq,
        payload,
        offset);
}

static void vserp_page_walk(
    uint32_t seq,
    const uint8_t *request,
    uint16_t request_len)
{
    if (request_len != 9)
    {
        vserp_reply_error(seq, VSER_MSG_GET_PAGE_WALK, 1);
        return;
    }

    uint8_t proc_id = request[0];
    if (proc_id == 0 || pm_object->is_alloc[proc_id - 1] == 0)
    {
        vserp_reply_error(seq, VSER_MSG_GET_PAGE_WALK, 3);
        return;
    }

    pcb_t *proc = &pm_object->PMv1_mem[proc_id];
    uint64_t vaddr = vserp_get_u64(request + 1);
    uint8_t payload[40] = {proc_id, 1, 0, 0};
    uint16_t offset = 4;
    page_t *page = proc->page_i;

    for (uint8_t level = 0; level < 3 && page != NULL; ++level)
    {
        uint8_t shift = 30 - (level * 9);
        uint16_t index = (uint16_t)((vaddr >> shift) & 0x1FF);
        uint64_t value;
        uint8_t kind;

        if (page->is_leaf)
        {
            value = page->frame[index];
            kind = 1;
            if (value == 0)
            {
                break;
            }
        }
        else
        {
            page_t *next_page = page->pages[index];
            value = (uint64_t)(uintptr_t)next_page;
            kind = 2;
            if (next_page == NULL)
            {
                break;
            }
            page = next_page;
        }

        payload[offset++] = level;
        payload[offset++] = kind;
        vserp_put_u16(payload + offset, index);
        offset += 2;
        vserp_put_u64(payload + offset, value);
        offset += 8;
        payload[2]++;

        if (kind == 1)
        {
            payload[1] = 0;
            break;
        }
    }

    vser_send_frame(VSER_MSG_PAGE_WALK, 0, seq, payload, offset);
}

void vser_handle_request(
    uint8_t type,
    uint32_t seq,
    const uint8_t *request,
    uint16_t request_len)
{
    uint8_t payload[VSER_MAX_PAYLOAD];
    uint16_t payload_len;

    if (type == VSER_MSG_HELLO)
    {
        if (request_len != 0)
        {
            vserp_reply_error(seq, type, 1);
            return;
        }

        vserp_put_u16(payload, VSER_PROTOCOL_MAJOR);
        vserp_put_u16(payload + 2, VSER_PROTOCOL_MINOR);
        vserp_put_u32(
            payload + 4,
            VSER_CAP_STATUS | VSER_CAP_PROCESS_LIST |
                VSER_CAP_PAGE_WALK | VSER_CAP_MEMORY);
        vser_send_frame(VSER_MSG_HELLO_ACK, 0, seq, payload, 8);
    }
    else if (type == VSER_MSG_GET_STATUS)
    {
        if (request_len != 0)
        {
            vserp_reply_error(seq, type, 1);
            return;
        }

        payload_len = vserp_status_payload(payload);
        vser_send_frame(VSER_MSG_STATUS, 0, seq, payload, payload_len);
    }
    else if (type == VSER_MSG_GET_PROCESS_LIST)
    {
        vserp_process_list(seq, request, request_len);
    }
    else if (type == VSER_MSG_GET_PAGE_WALK)
    {
        vserp_page_walk(seq, request, request_len);
    }
    else if (type == VSER_MSG_GET_MEMORY)
    {
        if (request_len != 10)
        {
            vserp_reply_error(seq, type, 1);
            return;
        }

        uint64_t addr = vserp_get_u64(request);
        uint16_t len = vserp_get_u16(request + 8);
        if (len > VSERP_MEMORY_MAX)
        {
            vserp_reply_error(seq, type, 5);
            return;
        }
        if (!vserp_mem_allowed(addr, len))
        {
            vserp_reply_error(seq, type, 4);
            return;
        }

        vserp_put_u64(payload, addr);
        vserp_put_u16(payload + 8, len);
        const volatile uint8_t *src = (const volatile uint8_t *)(uintptr_t)addr;
        for (uint16_t i = 0; i < len; ++i)
        {
            payload[10 + i] = src[i];
        }
        vser_send_frame(VSER_MSG_MEMORY, 0, seq, payload, 10 + len);
    }
    else if (type == VSER_MSG_PING)
    {
        vser_send_frame(VSER_MSG_PONG, 0, seq, request, request_len);
    }
    else
    {
        vserp_reply_error(seq, type, 2);
    }
}
