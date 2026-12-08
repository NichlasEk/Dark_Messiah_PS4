#pragma once

#include "recomp_cpu.h"

RecompFn recomp_resolve_import_handler(const char *dll, const char *name);
RecompFn recomp_win32_resolve_hot_import(const char *dll, const char *name);
uint32_t recomp_win32_existing_thread_data(uint32_t get_error, uint32_t tls_get,
                                    uint32_t set_error, uint32_t slot);
RecompFn recomp_import_handler(uint32_t idx);
void recomp_enter_critical_section(RecompCpu *cpu);
void recomp_leave_critical_section(RecompCpu *cpu);

#define SC2_PROCESSOR_MASK 0x0fu
void recomp_write_system_info(RecompCpu *cpu, uint32_t address, uint32_t mask);
