#ifndef DM_LOAD_PROFILE_H
#define DM_LOAD_PROFILE_H
#include <stdint.h>
enum { DM_LOAD_PATH, DM_LOAD_OPEN, DM_LOAD_LOCK, DM_LOAD_READ, DM_LOAD_SEEK,
       DM_LOAD_COPY, DM_LOAD_DLL, DM_LOAD_STEAM_LOCK, DM_LOAD_VPK_READ,
       DM_LOAD_STEAM_READ, DM_LOAD_STEAM_OPEN, DM_LOAD_KINDS };
typedef struct { uint64_t wall, cpu; } DmLoadSpan;
void dm_load_init(void);
void dm_load_stop(void);
DmLoadSpan dm_load_begin(void);
void dm_load_end(int kind, DmLoadSpan start, uint64_t bytes);
void dm_load_stage(const char *name, DmLoadSpan start, uint64_t minimum_us);
int dm_load_init_active(void);
void dm_load_init_phase(const char *name, uint32_t available);
void dm_load_mark(const char *event);
void dm_load_debug(const char *text);
void dm_load_present(void);
#endif
