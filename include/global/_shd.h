#ifndef __KERNEL_SHD_H__
#define __KERNEL_SHD_H__
#include "_types.h"

void shutdown(void);
void reboot(void);
int64_t psci_cpu_off(void);
int64_t psci_cpu_on(uint64_t target_cpu, uint64_t entry_point);
int64_t psci_system_off(void);
int64_t psci_system_reset(void);
int64_t psci_version(void);
int64_t psci_features(uint64_t function_id);

#endif