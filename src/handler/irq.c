#include "global/_io.h"
#include "handler/_sync.h"
#include "handler/_irq.h"
#include "manage/_dm.h"
#include "global/_debug.h"
#include "_defs.h"
#include "global/_meta.h"
#include "global/_dtb.h"
#include "manage/_nm.h"
#include "tools/_virtio.h"
#include "tools/_vser.h"

extern void _proc(pcb_t *);

extern uint32_t g_virtio_net_irq;
extern uint32_t g_virtio_gpu_irq;
extern uint32_t g_virtio_blk_irq;

// 시스템 타이머: 두 타이머 인터럽트 간의 시간을 tick으로 나타낸거
static uint64_t system_tick = 0;

pcb_t *current_proc = 0;

pcb_t *get_current_proc_addr()
{
    return current_proc;
}

#define FPS 1 // 1 ~ 30 사이 원하는 값 설정

#define frq (62500000 / (FPS))

// 인터럽트 핸들러
void irq_handler_main(pcb_t *proc)
{
    disable_irq();

    // 인터럽트 번호 읽기
    uint32_t iar = GIC_CPU_IAR;
    uint32_t irq_nr = iar & 0x3FF;

    // 타이머 인터럽트
    if (irq_nr == NSPTI)
    {
        // log("time");

        current_proc = schedule_proc(proc);

        asm volatile("msr cntp_tval_el0, %0" : : "r"(frq));

        GIC_CPU_EOI = iar;

        _proc(current_proc);
    }
    else if (vhid_irq_handle(irq_nr))
    {
        // log("hid");
        GIC_CPU_EOI = iar;

        _proc(proc);
    }
    else if (vser_irq_handle(irq_nr))
    {
        GIC_CPU_EOI = iar;

        _proc(proc);
    }
    // 네트워크 인터럽트
    // 나중에 만들기
    else if (irq_nr == g_virtio_net_irq)
    {
        log("net");

        uint32_t status = VIRTIO_INTERRUPT_STATUS;
        // nm 케시에 저장하기
        nm_discap();

        VIRTIO_INTERRUPT_ACK = status;

        // 인터럽트 처리 후
        GIC_CPU_EOI = iar;

        _proc(proc);
    }
    else if (irq_nr == g_virtio_gpu_irq)
    {
        virtio_gpu_irq_handle();

        GIC_CPU_EOI = iar;

        _proc(proc);
    }
    else if (irq_nr == g_virtio_blk_irq)
    {
        log("blk");

        virtio_blk_irq_handle();

        GIC_CPU_EOI = iar;

        _proc(proc);
    }
    else
    {
        dump("Unknown IRQ", irq_nr);
        full_stop();
    }
}
