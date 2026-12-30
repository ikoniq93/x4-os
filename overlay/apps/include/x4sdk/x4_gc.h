#ifndef __APPS_INCLUDE_X4SDK_X4_GC_H
#define __APPS_INCLUDE_X4SDK_X4_GC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* App-Scoped Hybrid Conservative Mark-and-Sweep GC + Exit Reclaimer
 *
 * Designed for XTEINK X4 (ESP32-C3, 400 KB SRAM, no MMU):
 *  - 0 bytes idle RAM when no app/applet scope is active.
 *  - 16-byte header per tracked allocation (preserves 8-byte RISC-V ABI align).
 *  - Iterative O(1)-stack worklist marker (zero recursion / stack growth).
 *  - Explicit x4_gc_free() / x4_gc_realloc() remain O(1) and validate magic
 *    tags so invalid or duplicate frees cannot corrupt the NuttX kernel heap.
 *  - Unconditional 100% reclamation of remaining blocks when the app exits.
 */

struct x4_gc_hdr_s;

struct x4_gc_stats_s
{
  uint32_t live_blocks;
  uint32_t live_bytes;
  uint32_t peak_bytes;
  uint32_t total_allocs;
  uint32_t explicit_frees;
  uint32_t gc_runs;
  uint32_t gc_freed_blocks;
  uint32_t gc_freed_bytes;
  uint32_t exit_freed_blocks;
  uint32_t exit_freed_bytes;
  uint32_t rejected_frees;
};

#define X4_GC_MAX_EXTRA_ROOTS 4

struct x4_gc_root_range_s
{
  uintptr_t start;
  uintptr_t end;
};

struct x4_gc_scope_s
{
  struct x4_gc_scope_s     *parent;
  struct x4_gc_hdr_s       *head;
  uintptr_t                 stack_top;
  uintptr_t                 min_addr;
  uintptr_t                 max_addr;
  uint64_t                  page_bloom;
  uint32_t                  alloc_since_gc;
  uint32_t                  last_heap_chk;
  uint32_t                  gc_threshold;
  uint8_t                   root_count;
  bool                      active;
  struct x4_gc_root_range_s roots[X4_GC_MAX_EXTRA_ROOTS];
  struct x4_gc_stats_s      stats;
};

/* Lifecycle managed automatically by x4_loader_run_app & x4_applet_run_hosted */

void x4_gc_scope_begin(struct x4_gc_scope_s *scope,
                       const void *stack_anchor,
                       const void *static_data,
                       size_t static_data_len);

void x4_gc_scope_end(struct x4_gc_scope_s *scope,
                     const char *owner_label,
                     struct x4_gc_stats_s *out_final_stats);

bool x4_gc_is_active(void);

int  x4_gc_add_root_range(const void *start, size_t len);

/* GC-managed memory allocation & explicit O(1) free/realloc */

void *x4_gc_alloc(size_t size);
void *x4_gc_alloc_atomic(size_t size);
void *x4_gc_calloc(size_t nmemb, size_t size);
void *x4_gc_realloc(void *ptr, size_t new_size);
char *x4_gc_strdup(const char *str);
void  x4_gc_free(void *ptr);

/* Root pinning & collection triggers */

void   x4_gc_pin(const void *ptr);
void   x4_gc_unpin(const void *ptr);
size_t x4_gc_collect(void);
size_t x4_gc_collect_if_needed(uint32_t min_dirty_bytes);
void   x4_gc_get_stats(struct x4_gc_stats_s *out_stats);

#endif /* __APPS_INCLUDE_X4SDK_X4_GC_H */
