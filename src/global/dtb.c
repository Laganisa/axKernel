#include "_types.h"
#include "global/_io.h"
#include "global/_debug.h"
#include "tools/_virtio.h"

/*
    dtb 파서 함수
*/
#define FDT_MAGIC 0xd00dfeed

struct fdt_header
{
    uint32_t magic;             // 0xd00dfeed (빅 엔디안)
    uint32_t totalsize;         // DTB 전체 크기
    uint32_t off_dt_struct;     // 구조체 블록 오프셋
    uint32_t off_dt_strings;    // 문자열 블록 오프셋
    uint32_t off_mem_rsvmap;    // 메모리 예약 지도 오프셋
    uint32_t version;           // 버전
    uint32_t last_comp_version; // 호환되는 최소 버전
    uint32_t boot_cpuid_phys;   // 부팅 CPU 물리 ID
    uint32_t size_dt_strings;   // 문자열 블록 크기
    uint32_t size_dt_struct;    // 구조체 블록 크기
};

// 엔디안 변환 함수 (빅 엔디안 -> 리틀 엔디안)
static inline uint32_t fdt32_to_cpu(uint32_t big_endian)
{
    return __builtin_bswap32(big_endian);
}

static uint64_t fdt64_to_cpu(uint64_t val)
{
    // 32비트짜리 fdt32_to_cpu를 활용해 상/하위 32비를 뒤집어 조합
    uint32_t high = (uint32_t)(val >> 32);
    uint32_t low = (uint32_t)(val & 0xFFFFFFFF);
    return ((uint64_t)fdt32_to_cpu(low) << 32) | fdt32_to_cpu(high);
}

void parse_dtb_tokens(uint64_t dtb_addr);

// DTB 파싱 메인 진입 함수
void parse_dtb(uint64_t dtb_addr)
{
    if (dtb_addr == 0)
    {
        dump("DTB_FallbackAddr", 0x40000000);
        dtb_addr = 0x40000000;
    }

    struct fdt_header *header = (struct fdt_header *)dtb_addr;

    // 1. 매직 넘버 검증
    uint32_t magic = fdt32_to_cpu(header->magic);

    if (magic != FDT_MAGIC)
    {
        dump("DTB_Error", magic); // 잘못된 값이 들어왔을 때 확인용
        return;
    }

    // 정상적으로 매직 넘버를 읽었다면 기본 정보 추출
    uint32_t totalsize = fdt32_to_cpu(header->totalsize);
    uint32_t off_struct = fdt32_to_cpu(header->off_dt_struct);
    uint32_t off_strings = fdt32_to_cpu(header->off_dt_strings);
    uint32_t off_mem_rsvmap = fdt32_to_cpu(header->off_mem_rsvmap);

    parse_dtb_tokens(dtb_addr);
}

// FDT 토큰 정의
#define FDT_BEGIN_NODE 0x00000001
#define FDT_END_NODE 0x00000002
#define FDT_PROP 0x00000003
#define FDT_NOP 0x00000004
#define FDT_END 0x00000009

// 4바이트 정렬을 맞추기 위한 헬퍼 함수
static inline uint32_t fdt_align(uint32_t offset)
{
    return (offset + 3) & ~3;
}

// 문자열 크기 계산 (Null-terminated string)
static uint32_t fdt_strnlen(const char *s, uint32_t maxlen)
{
    uint32_t len = 0;
    while (len < maxlen && s[len] != '\0')
    {
        len++;
    }
    return len;
}

char current_node_name[256] = {0};

// 전역 변수 선언
uint64_t g_virtio_net_base = 0;
uint64_t g_virtio_gpu_base = 0;
uint64_t g_virtio_blk_base = 0;
uint64_t g_virtio_snd_base = 0;
uint64_t g_virtio_serial_base = 0;
uint64_t g_virtio_input_bases[VIRTIO_INPUT_MAX_DEVICES] = {0};
uint32_t g_virtio_input_irqs[VIRTIO_INPUT_MAX_DEVICES] = {0};
uint32_t g_virtio_input_count = 0;

uint32_t g_virtio_net_irq;
uint32_t g_virtio_gpu_irq;
uint32_t g_virtio_blk_irq;
uint32_t g_virtio_serial_irq;

void parse_dtb_tokens(uint64_t dtb_addr)
{
    struct fdt_header *header = (struct fdt_header *)dtb_addr;

    if (fdt32_to_cpu(header->magic) != FDT_MAGIC)
    {
        return;
    }

    uint32_t off_struct = fdt32_to_cpu(header->off_dt_struct);
    uint32_t off_strings = fdt32_to_cpu(header->off_dt_strings);

    uint8_t *struct_ptr = (uint8_t *)dtb_addr + off_struct;
    char *strings_ptr = (char *)dtb_addr + off_strings;

    uint32_t *p = (uint32_t *)struct_ptr;

    // 현재 노드에서 임시로 수집할 변수들
    uint64_t node_mmio_addr = 0;
    uint32_t node_irq_num = 0;
    uint8_t has_irq = 0;
    uint8_t is_net = 0;
    uint8_t is_gpu = 0;
    uint8_t is_blk = 0;
    uint8_t is_snd = 0;
    uint8_t is_serial = 0;
    uint8_t is_input = 0;

    while (1)
    {
        uint32_t token = fdt32_to_cpu(*p++);

        if (token == FDT_BEGIN_NODE)
        {
            char *node_name = (char *)p;

            // 새 노드 진입 시 임시 변수 초기화
            node_mmio_addr = 0;
            node_irq_num = 0;
            has_irq = 0;
            is_net = 0;
            is_gpu = 0;
            is_blk = 0;
            is_snd = 0;
            is_serial = 0;
            is_input = 0;

            uint32_t len = fdt_strnlen(node_name, 256) + 1;
            p = (uint32_t *)((uint8_t *)p + fdt_align(len));
        }
        else if (token == FDT_END_NODE)
        {

            if (is_net && node_mmio_addr != 0)
            {
                g_virtio_net_base = node_mmio_addr;
                if (has_irq)
                {
                    g_virtio_net_irq = node_irq_num;

#if DEBUG_DTB_FLAG == 1
                    dump("Virtio_Net_IRQ", (uint64_t)node_irq_num);
#endif
                }
            }
            else if (is_gpu && node_mmio_addr != 0)
            {
                g_virtio_gpu_base = node_mmio_addr;
                if (has_irq)
                {
                    g_virtio_gpu_irq = node_irq_num;
#if DEBUG_DTB_FLAG == 1
                    dump("Virtio_GPU_IRQ", (uint64_t)node_irq_num);
#endif
                }
            }
            else if (is_blk && node_mmio_addr != 0)
            {
                g_virtio_blk_base = node_mmio_addr;
                if (has_irq)
                {
                    g_virtio_blk_irq = node_irq_num;

#if DEBUG_DTB_FLAG == 1
                    dump("Virtio_BLK_IRQ", (uint64_t)node_irq_num);
#endif
                }
            }
            else if (is_snd && node_mmio_addr != 0)
            {
                g_virtio_snd_base = node_mmio_addr;
                if (has_irq)
                {

#if DEBUG_DTB_FLAG == 1
                    dump("Virtio_SND_IRQ", (uint64_t)node_irq_num);
#endif
                }
            }
            else if (is_serial && node_mmio_addr != 0)
            {
                g_virtio_serial_base = node_mmio_addr;
                if (has_irq)
                {
                    g_virtio_serial_irq = node_irq_num;
                }
            }
            else if (is_input && node_mmio_addr != 0)
            {
                if (g_virtio_input_count < VIRTIO_INPUT_MAX_DEVICES)
                {
                    uint32_t input_index = g_virtio_input_count++;
                    g_virtio_input_bases[input_index] = node_mmio_addr;
                    g_virtio_input_irqs[input_index] =
                        has_irq ? node_irq_num : 0;
                    if (has_irq)
                    {

#if DEBUG_DTB_FLAG == 1
                        dump("Virtio_Input_IRQ", node_irq_num);
#endif
                    }

#if DEBUG_DTB_FLAG == 1
                    dump("Found_Virtio_Input_At", node_mmio_addr);
#endif
                }
                else
                {
                    puts("VirtIO input device limit reached\n");
                }
            }
        }
        else if (token == FDT_PROP)
        {
            uint32_t prop_len = fdt32_to_cpu(*p++);
            uint32_t name_off = fdt32_to_cpu(*p++);

            char *prop_name = strings_ptr + name_off;
            void *prop_val = (void *)p;

            if (strcmp(prop_name, "reg") == 0)
            {
                uint64_t *reg_data = (uint64_t *)prop_val;
                uint64_t mmio_addr = fdt64_to_cpu(reg_data[0]);

                if (mmio_addr >= 0x0a000000 && mmio_addr < 0x0a200000)
                {
                    node_mmio_addr = mmio_addr;
                    volatile uint32_t *device_id_reg = (volatile uint32_t *)(mmio_addr + 0x008);
                    uint32_t device_id = *device_id_reg;

                    if (device_id != 0)
                    {
#if DEBUG_DTB_FLAG == 1
                        dump("Virtio_Device_At", mmio_addr);
                        dump("Virtio_Device_ID", device_id);
#endif
                    }

                    if (device_id == 1)
                    {
#if DEBUG_DTB_FLAG == 1
                        dump("Found_Virtio_Net_At", mmio_addr);
#endif

                        is_net = 1;
                    }
                    if (device_id == 2)
                    {
#if DEBUG_DTB_FLAG == 1
                        dump("Found_Virtio_BLK_At", mmio_addr);
#endif

                        is_blk = 1;
                    }
                    else if (device_id == 16)
                    {
#if DEBUG_DTB_FLAG == 1
                        dump("Found_Virtio_GPU_At", mmio_addr);
#endif

                        is_gpu = 1;
                    }
                    else if (device_id == 25)
                    {
#if DEBUG_DTB_FLAG == 1
                        dump("Found_Virtio_SND_At", mmio_addr);
#endif

                        is_snd = 1;
                    }
                    else if (device_id == 3)
                    {
#if DEBUG_DTB_FLAG == 1
                        dump("Found_Virtio_Serial_At", mmio_addr);
#endif

                        is_serial = 1;
                    }
                    else if (device_id == 18)
                    {
#if DEBUG_DTB_FLAG == 1
                        dump("Found_Virtio_Input_At", mmio_addr);
#endif

                        is_input = 1;
                    }
                }
            }

            if (strcmp(prop_name, "interrupts") == 0)
            {
                uint32_t *intr_data = (uint32_t *)prop_val;
                uint32_t intr_type = fdt32_to_cpu(intr_data[0]);
                uint32_t intr_num = fdt32_to_cpu(intr_data[1]);

                uint32_t actual_irq = intr_num;
                if (intr_type == 0)
                { // SPI
                    actual_irq += 32;
                }

                node_irq_num = actual_irq;
                has_irq = 1;
            }

            // 값의 길이만큼 포인터 이동 후 4바이트 정렬
            p = (uint32_t *)((uint8_t *)p + fdt_align(prop_len));
        }
        else if (token == FDT_NOP)
        {
            continue;
        }
        else if (token == FDT_END)
        {
#if DEBUG_DTB_FLAG == 1
            dump("DTB_Parse", 0x99999999); // 파싱 완료 표시
#endif

            break;
        }
        else
        {
            dump("Unknown_Token", token);
            break;
        }
    }
}