#include "global/_shd.h"

#define PSCI_VERSION        0x84000000ULL
#define PSCI_CPU_OFF        0x84000002ULL
#define PSCI_CPU_ON         0xC4000003ULL
#define PSCI_SYSTEM_OFF     0x84000008ULL
#define PSCI_SYSTEM_RESET   0x84000009ULL
#define PSCI_FEATURES       0x8400000AULL

static int64_t psci_smc(
    uint64_t function_id,
    uint64_t arg1,
    uint64_t arg2,
    uint64_t arg3)
{
    register uint64_t x0 asm("x0") = function_id;
    register uint64_t x1 asm("x1") = arg1;
    register uint64_t x2 asm("x2") = arg2;
    register uint64_t x3 asm("x3") = arg3;

    asm volatile(
        "smc #0"
        : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3)
        :
        : "cc", "memory", "x4", "x5", "x6", "x7");

    return (int64_t)x0;
}

int64_t psci_version(void)
{
    return psci_smc(PSCI_VERSION, 0, 0, 0);
}

int64_t psci_features(uint64_t function_id)
{
    return psci_smc(PSCI_FEATURES, function_id, 0, 0);
}

int64_t psci_cpu_off(void)
{
    return psci_smc(PSCI_CPU_OFF, 0, 0, 0);
}

int64_t psci_cpu_on(uint64_t target_cpu, uint64_t entry_point)
{
    return psci_smc(PSCI_CPU_ON, target_cpu, entry_point, 0);
}

int64_t psci_system_off(void)
{
    int64_t result = psci_smc(PSCI_SYSTEM_OFF, 0, 0, 0);

    for (;;)
        asm volatile("wfi");

    return result;
}

int64_t psci_system_reset(void)
{
    int64_t result = psci_smc(PSCI_SYSTEM_RESET, 0, 0, 0);

    for (;;)
        asm volatile("wfi");

    return result;
}

void shutdown(void)
{
    psci_system_off();
}

void reboot(void)
{
    psci_system_reset();
}