#pragma once

#include "recomp_cpu.h"

RecompFn recomp_resolve_import_handler(const char *dll, const char *name);
RecompFn recomp_import_handler(uint32_t idx);
void recomp_enter_critical_section(RecompCpu *cpu);
void recomp_leave_critical_section(RecompCpu *cpu);

#define SC2_PROCESSOR_MASK 0x0fu
void recomp_write_system_info(RecompCpu *cpu, uint32_t address, uint32_t mask);
