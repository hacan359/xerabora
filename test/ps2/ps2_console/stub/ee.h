/* What the PS2SDK headers give ra.c, rawatch.c and raudp.c, for console.c. */
#ifndef EE_STUB_H
#define EE_STUB_H
#include <stdint.h>
#include <stddef.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32; typedef int64_t s64;
#define UNCACHED_SEG(x) (x)
#define WRITEBACK_DCACHE 0
#define INVALIDATE_ICACHE 2
void iFlushCache(int);
typedef struct { int pad[8]; } ConfigParam;
typedef struct { void *src, *dest; int size, attr; } SifDmaTransfer_t;
int sceSifSetDma(SifDmaTransfer_t *, int);
unsigned host_ticks(void);
/* the IOP kernel */
typedef struct { u32 lo, hi; } iop_sys_clock_t;
typedef struct { u32 attr, option; void (*thread)(void *); u32 stacksize, priority; } iop_thread_t;
#define TH_C 0
#define IRX_ID(n, a, b) extern int irx_id_unused
#define MODULE_RESIDENT_END 0
#define MODULE_NO_RESIDENT_END 1
int CreateThread(iop_thread_t *); int StartThread(int, void *); int DelayThread(int);
int RegisterLibraryEntries(void *);
static inline int CpuSuspendIntr(int *s) { *s = 0; return 0; }
static inline int CpuResumeIntr(int s) { (void)s; return 0; }
static inline int GetSystemTime(iop_sys_clock_t *c) { c->lo = host_ticks(); c->hi = 0; return 0; }
static inline void SysClock2USec(iop_sys_clock_t *c, u32 *s, u32 *u) { *s = c->lo / 295000000u; *u = c->lo % 295000000u / 295u; }
/* the network chip */
#define USE_SMAP_REGS
#define USE_SMAP_EMAC3_REGS
#define SMAP_REG8(r) 0
#define SMAP_EMAC3_GET32(r) 0
#define SMAP_E3_MEDIA_MSK 1
#define SMAP_E3_MEDIA_100M 0
#define SMAP_E3_MEDIA_10M 2
#define SMAP_E3_FDX_ENABLE 1
void smap_fifo_read(int, void *, unsigned);
#define LOG(...) printf(__VA_ARGS__)
#endif
