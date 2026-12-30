#include <nuttx/config.h>

#include <malloc.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <syslog.h>

#include <x4sdk/x4_gc.h>

#define X4_GC_MAGIC_LIVE      0x58344743U /* "X4GC" */
#define X4_GC_MAGIC_FREED     0xdead4743U

#define X4_GC_SIZE_MASK       0x0fffffffU /* Up to 256 MB payload */
#define X4_GC_FLAG_SCANNED    (1U << 28)
#define X4_GC_FLAG_MARKED     (1U << 29)
#define X4_GC_FLAG_PINNED     (1U << 30)
#define X4_GC_FLAG_ATOMIC     (1U << 31)

#define X4_GC_MIN_THRESHOLD   (16U * 1024U)
#define X4_GC_LOW_HEAP_GUARD  (16U * 1024U)

/* Exact 16-byte intrusive block header (preserves 8/16-byte ABI alignment) */

struct x4_gc_hdr_s
{
  struct x4_gc_hdr_s *next;
  struct x4_gc_hdr_s *prev;
  uint32_t            size_flags;
  uint32_t            magic;
};

static struct x4_gc_scope_s *g_x4_gc_cur = NULL;

static inline uint32_t x4_gc_hdr_size(const struct x4_gc_hdr_s *hdr)
{
  return hdr->size_flags & X4_GC_SIZE_MASK;
}

static inline void x4_gc_bloom_add(uint64_t *bloom, uintptr_t base,
                                   uint32_t size)
{
  uintptr_t g0 = base >> 6;
  uintptr_t g1 = (base + size - 1U) >> 6;
  uintptr_t g;

  if ((g1 - g0) >= 64U)
    {
      *bloom = ~0ULL;
      return;
    }

  for (g = g0; g <= g1; g++)
    {
      *bloom |= (1ULL << (g & 63U));
    }
}

static inline bool x4_gc_bloom_hit(const struct x4_gc_scope_s *sc,
                                   uintptr_t addr)
{
  return (sc->page_bloom & (1ULL << ((addr >> 6) & 63U))) != 0ULL;
}

static void x4_gc_link_hdr(struct x4_gc_scope_s *sc,
                           struct x4_gc_hdr_s *hdr,
                           uint32_t payload_size)
{
  uintptr_t u_start = (uintptr_t)(hdr + 1);
  uintptr_t u_end   = u_start + payload_size;

  hdr->prev = NULL;
  hdr->next = sc->head;
  if (sc->head != NULL)
    {
      sc->head->prev = hdr;
    }

  sc->head = hdr;

  if (sc->min_addr == 0U || u_start < sc->min_addr)
    {
      sc->min_addr = u_start;
    }

  if (u_end > sc->max_addr)
    {
      sc->max_addr = u_end;
    }

  x4_gc_bloom_add(&sc->page_bloom, u_start, payload_size);
}

static void x4_gc_unlink_hdr(struct x4_gc_scope_s *sc,
                             struct x4_gc_hdr_s *hdr)
{
  if (hdr->prev != NULL)
    {
      hdr->prev->next = hdr->next;
    }
  else
    {
      sc->head = hdr->next;
    }

  if (hdr->next != NULL)
    {
      hdr->next->prev = hdr->prev;
    }

  hdr->prev = NULL;
  hdr->next = NULL;
}

/* Validate that `ptr` is an exact live payload pointer owned by `sc` */

static struct x4_gc_hdr_s *x4_gc_resolve_exact(struct x4_gc_scope_s *sc,
                                               const void *ptr)
{
  uintptr_t addr = (uintptr_t)ptr;
  struct x4_gc_hdr_s *hdr;
  struct x4_gc_hdr_s *cur;

  if (sc == NULL || ptr == NULL || (addr & 3U) != 0U)
    {
      return NULL;
    }

  if (addr < sc->min_addr || addr >= sc->max_addr || !x4_gc_bloom_hit(sc, addr))
    {
      return NULL;
    }

  hdr = ((struct x4_gc_hdr_s *)addr) - 1;

  /* Walk scope list before dereferencing `hdr` in case `ptr` is interior/bogus */

  for (cur = sc->head; cur != NULL; cur = cur->next)
    {
      if (cur == hdr && cur->magic == X4_GC_MAGIC_LIVE)
        {
          return cur;
        }
    }

  return NULL;
}

/* Find block containing `addr` (supports both base and interior pointers) */

static struct x4_gc_hdr_s *x4_gc_find_containing(struct x4_gc_scope_s *sc,
                                                 uintptr_t addr)
{
  struct x4_gc_hdr_s *cur;

  if (addr < sc->min_addr || addr >= sc->max_addr || !x4_gc_bloom_hit(sc, addr))
    {
      return NULL;
    }

  for (cur = sc->head; cur != NULL; cur = cur->next)
    {
      uintptr_t base = (uintptr_t)(cur + 1);
      uint32_t sz    = x4_gc_hdr_size(cur);

      if (addr >= base && addr < (base + sz))
        {
          return cur;
        }
    }

  return NULL;
}

static bool __attribute__((noinline))
x4_gc_scan_range(struct x4_gc_scope_s *sc, uintptr_t lo, uintptr_t hi)
{
  bool marked_new = false;
  uintptr_t p;

  if (lo >= hi || sc->head == NULL)
    {
      return false;
    }

  p = (lo + 3UL) & ~3UL;
  for (; (p + sizeof(uintptr_t)) <= hi; p += sizeof(uintptr_t))
    {
      uintptr_t word = *(const volatile uintptr_t *)p;

      if (word >= sc->min_addr && word < sc->max_addr)
        {
          struct x4_gc_hdr_s *hit = x4_gc_find_containing(sc, word);
          if (hit != NULL && (hit->size_flags & X4_GC_FLAG_MARKED) == 0U)
            {
              hit->size_flags |= X4_GC_FLAG_MARKED;
              if ((hit->size_flags & X4_GC_FLAG_ATOMIC) != 0U)
                {
                  hit->size_flags |= X4_GC_FLAG_SCANNED;
                }
              else
                {
                  marked_new = true;
                }
            }
        }
    }

  return marked_new;
}

void x4_gc_scope_begin(struct x4_gc_scope_s *scope,
                       const void *stack_anchor,
                       const void *static_data,
                       size_t static_data_len)
{
  volatile uintptr_t sp_here = 0;

  if (scope == NULL)
    {
      return;
    }

  memset(scope, 0, sizeof(*scope));
  scope->parent       = g_x4_gc_cur;
  scope->stack_top    = (stack_anchor != NULL) ?
                        (uintptr_t)stack_anchor : (uintptr_t)&sp_here;
  scope->gc_threshold = X4_GC_MIN_THRESHOLD;
  scope->active       = true;

  if (static_data != NULL && static_data_len >= sizeof(uintptr_t))
    {
      scope->roots[0].start = (uintptr_t)static_data;
      scope->roots[0].end   = (uintptr_t)static_data + static_data_len;
      scope->root_count     = 1;
    }

  g_x4_gc_cur = scope;
}

void x4_gc_scope_end(struct x4_gc_scope_s *scope,
                     const char *owner_label,
                     struct x4_gc_stats_s *out_final_stats)
{
  struct x4_gc_hdr_s *cur;

  if (scope == NULL || !scope->active)
    {
      return;
    }

  cur = scope->head;
  while (cur != NULL)
    {
      struct x4_gc_hdr_s *next = cur->next;
      uint32_t sz = x4_gc_hdr_size(cur);

      cur->magic = X4_GC_MAGIC_FREED;
      cur->prev  = NULL;
      cur->next  = NULL;
      free(cur);

      scope->stats.exit_freed_blocks++;
      scope->stats.exit_freed_bytes += sz;
      cur = next;
    }

  scope->head             = NULL;
  scope->stats.live_blocks = 0;
  scope->stats.live_bytes  = 0;
  scope->active           = false;

  if (g_x4_gc_cur == scope)
    {
      g_x4_gc_cur = scope->parent;
    }

  if (scope->stats.exit_freed_blocks > 0 || scope->stats.gc_freed_blocks > 0)
    {
      syslog(LOG_INFO,
             "[X4GC] %s cleanup: runtime swept %lu B (%lu blks), "
             "exit reclaimed %lu B (%lu blks), peak %lu B\n",
             (owner_label != NULL) ? owner_label : "app",
             (unsigned long)scope->stats.gc_freed_bytes,
             (unsigned long)scope->stats.gc_freed_blocks,
             (unsigned long)scope->stats.exit_freed_bytes,
             (unsigned long)scope->stats.exit_freed_blocks,
             (unsigned long)scope->stats.peak_bytes);
    }

  if (out_final_stats != NULL)
    {
      *out_final_stats = scope->stats;
    }
}

bool x4_gc_is_active(void)
{
  return g_x4_gc_cur != NULL && g_x4_gc_cur->active;
}

int x4_gc_add_root_range(const void *start, size_t len)
{
  struct x4_gc_scope_s *sc = g_x4_gc_cur;

  if (sc == NULL || !sc->active || start == NULL || len < sizeof(uintptr_t))
    {
      return -1;
    }

  if (sc->root_count >= X4_GC_MAX_EXTRA_ROOTS)
    {
      return -12;
    }

  sc->roots[sc->root_count].start = (uintptr_t)start;
  sc->roots[sc->root_count].end   = (uintptr_t)start + len;
  sc->root_count++;
  return 0;
}

size_t __attribute__((noinline)) x4_gc_collect(void)
{
  struct x4_gc_scope_s *sc = g_x4_gc_cur;
  jmp_buf reg_snapshot;
  volatile uintptr_t sp_low = 0;
  uintptr_t cur_sp;
  uintptr_t stack_lo;
  uintptr_t stack_hi;
  struct x4_gc_hdr_s *cur;
  uintptr_t new_min = 0;
  uintptr_t new_max = 0;
  uint64_t new_bloom = 0;
  size_t reclaimed = 0;
  bool work_pending = false;
  uint8_t r;

  if (sc == NULL || !sc->active || sc->head == NULL)
    {
      return 0;
    }

  /* Spill RISC-V callee-saved registers (s0..s11, ra, sp) onto stack */

  (void)setjmp(reg_snapshot);
  cur_sp = (uintptr_t)&sp_low;

  /* 1. Clear mark/scanned flags and pre-mark pinned blocks */

  for (cur = sc->head; cur != NULL; cur = cur->next)
    {
      cur->size_flags &= ~(X4_GC_FLAG_MARKED | X4_GC_FLAG_SCANNED);
      if ((cur->size_flags & X4_GC_FLAG_PINNED) != 0U)
        {
          cur->size_flags |= X4_GC_FLAG_MARKED;
          if ((cur->size_flags & X4_GC_FLAG_ATOMIC) != 0U)
            {
              cur->size_flags |= X4_GC_FLAG_SCANNED;
            }
          else
            {
              work_pending = true;
            }
        }
    }

  /* 2. Scan register snapshot, active app stack slice, and static roots */

  if (x4_gc_scan_range(sc, (uintptr_t)&reg_snapshot,
                       (uintptr_t)&reg_snapshot + sizeof(reg_snapshot)))
    {
      work_pending = true;
    }

  stack_lo = (cur_sp < sc->stack_top) ? cur_sp : sc->stack_top;
  stack_hi = (cur_sp < sc->stack_top) ? sc->stack_top : cur_sp;

  /* Bound conservative stack scan to 32 KB max in case of cross-stack call */

  if ((stack_hi - stack_lo) <= 32768UL)
    {
      if (x4_gc_scan_range(sc, stack_lo, stack_hi))
        {
          work_pending = true;
        }
    }

  for (r = 0; r < sc->root_count; r++)
    {
      if (x4_gc_scan_range(sc, sc->roots[r].start, sc->roots[r].end))
        {
          work_pending = true;
        }
    }

  /* 3. Iterative O(1)-stack transitive mark closure */

  while (work_pending)
    {
      work_pending = false;
      for (cur = sc->head; cur != NULL; cur = cur->next)
        {
          if ((cur->size_flags &
               (X4_GC_FLAG_MARKED | X4_GC_FLAG_SCANNED)) ==
              X4_GC_FLAG_MARKED)
            {
              uint32_t sz = x4_gc_hdr_size(cur);
              uintptr_t payload = (uintptr_t)(cur + 1);

              cur->size_flags |= X4_GC_FLAG_SCANNED;
              if ((cur->size_flags & X4_GC_FLAG_ATOMIC) == 0U &&
                  x4_gc_scan_range(sc, payload, payload + sz))
                {
                  work_pending = true;
                }
            }
        }
    }

  /* 4. Sweep unreachable blocks and tighten [min_addr, max_addr] bounds */

  cur = sc->head;
  while (cur != NULL)
    {
      struct x4_gc_hdr_s *next = cur->next;
      uint32_t sz = x4_gc_hdr_size(cur);

      if ((cur->size_flags & X4_GC_FLAG_MARKED) == 0U)
        {
          x4_gc_unlink_hdr(sc, cur);
          cur->magic = X4_GC_MAGIC_FREED;
          free(cur);

          sc->stats.live_blocks--;
          sc->stats.live_bytes -= sz;
          sc->stats.gc_freed_blocks++;
          sc->stats.gc_freed_bytes += sz;
          reclaimed += sz;
        }
      else
        {
          uintptr_t u_start = (uintptr_t)(cur + 1);
          uintptr_t u_end   = u_start + sz;

          cur->size_flags &= ~(X4_GC_FLAG_MARKED | X4_GC_FLAG_SCANNED);
          if (new_min == 0U || u_start < new_min)
            {
              new_min = u_start;
            }

          if (u_end > new_max)
            {
              new_max = u_end;
            }

          x4_gc_bloom_add(&new_bloom, u_start, sz);
        }

      cur = next;
    }

  sc->min_addr       = new_min;
  sc->max_addr       = new_max;
  sc->page_bloom     = new_bloom;
  sc->alloc_since_gc = 0;
  sc->last_heap_chk  = 0;
  sc->stats.gc_runs++;

  /* Adapt threshold to max(16 KB, live_bytes) so GC never thrashes */

  sc->gc_threshold = (sc->stats.live_bytes > X4_GC_MIN_THRESHOLD) ?
                     sc->stats.live_bytes : X4_GC_MIN_THRESHOLD;

  return reclaimed;
}

size_t x4_gc_collect_if_needed(uint32_t min_dirty_bytes)
{
  struct x4_gc_scope_s *sc = g_x4_gc_cur;

  if (sc == NULL || !sc->active || sc->head == NULL)
    {
      return 0;
    }

  if (sc->alloc_since_gc >= min_dirty_bytes)
    {
      return x4_gc_collect();
    }

  return 0;
}

static void *x4_gc_alloc_internal(size_t size, uint32_t extra_flags)
{
  struct x4_gc_scope_s *sc = g_x4_gc_cur;
  struct x4_gc_hdr_s *hdr;
  struct mallinfo mi;
  size_t aligned_sz;

  if (size == 0)
    {
      size = 4;
    }

  if (size > X4_GC_SIZE_MASK)
    {
      return NULL;
    }

  if (sc == NULL || !sc->active)
    {
      return malloc(size);
    }

  aligned_sz = (size + 3U) & ~3U;

  /* Auto-collect if allocation churn crossed threshold or free heap is tight;
   * throttle mallinfo() walks to every 4 KB of churn or large allocations.
   */

  if (sc->head != NULL)
    {
      bool need_gc = (sc->alloc_since_gc + aligned_sz >= sc->gc_threshold);

      if (!need_gc &&
          ((sc->alloc_since_gc - sc->last_heap_chk) >= 4096U ||
           aligned_sz >= 2048U))
        {
          mi = mallinfo();
          sc->last_heap_chk = sc->alloc_since_gc;
          need_gc = ((size_t)mi.fordblks < (aligned_sz + X4_GC_LOW_HEAP_GUARD));
        }

      if (need_gc)
        {
          x4_gc_collect();
        }
    }

  hdr = (struct x4_gc_hdr_s *)malloc(sizeof(*hdr) + aligned_sz);
  if (hdr == NULL && sc->head != NULL)
    {
      /* Last-chance emergency sweep before failing with OOM */

      x4_gc_collect();
      hdr = (struct x4_gc_hdr_s *)malloc(sizeof(*hdr) + aligned_sz);
    }

  if (hdr == NULL)
    {
      return NULL;
    }

  hdr->size_flags = ((uint32_t)aligned_sz & X4_GC_SIZE_MASK) | extra_flags;
  hdr->magic      = X4_GC_MAGIC_LIVE;
  x4_gc_link_hdr(sc, hdr, (uint32_t)aligned_sz);

  sc->alloc_since_gc += (uint32_t)aligned_sz;
  sc->stats.total_allocs++;
  sc->stats.live_blocks++;
  sc->stats.live_bytes += (uint32_t)aligned_sz;
  if (sc->stats.live_bytes > sc->stats.peak_bytes)
    {
      sc->stats.peak_bytes = sc->stats.live_bytes;
    }

  return (void *)(hdr + 1);
}

void *x4_gc_alloc(size_t size)
{
  return x4_gc_alloc_internal(size, 0U);
}

void *x4_gc_alloc_atomic(size_t size)
{
  return x4_gc_alloc_internal(size, X4_GC_FLAG_ATOMIC);
}

void *x4_gc_calloc(size_t nmemb, size_t size)
{
  size_t total;
  void *ptr;

  if (nmemb == 0 || size == 0)
    {
      total = 4;
    }
  else
    {
      if (nmemb > (X4_GC_SIZE_MASK / size))
        {
          return NULL;
        }

      total = nmemb * size;
    }

  ptr = x4_gc_alloc_internal(total, 0U);
  if (ptr != NULL)
    {
      memset(ptr, 0, total);
    }

  return ptr;
}

void *x4_gc_realloc(void *ptr, size_t new_size)
{
  struct x4_gc_scope_s *sc = g_x4_gc_cur;
  struct x4_gc_hdr_s *old_hdr;
  uint32_t old_sz;
  uint32_t flags;
  void *new_ptr;

  if (ptr == NULL)
    {
      return x4_gc_alloc(new_size);
    }

  if (new_size == 0)
    {
      x4_gc_free(ptr);
      return NULL;
    }

  if (sc == NULL || !sc->active)
    {
      return realloc(ptr, new_size);
    }

  old_hdr = x4_gc_resolve_exact(sc, ptr);
  if (old_hdr == NULL)
    {
      sc->stats.rejected_frees++;
      syslog(LOG_WARNING, "[X4GC] Rejected realloc on untracked ptr %p\n",
             ptr);
      return NULL;
    }

  old_sz = x4_gc_hdr_size(old_hdr);
  if (new_size <= old_sz && new_size >= (old_sz / 2U))
    {
      return ptr;
    }

  flags = old_hdr->size_flags & (X4_GC_FLAG_ATOMIC | X4_GC_FLAG_PINNED);

  /* Pin old block across internal allocation in case auto-GC runs */

  old_hdr->size_flags |= X4_GC_FLAG_PINNED;
  new_ptr = x4_gc_alloc_internal(new_size, flags);
  if (new_ptr == NULL)
    {
      if ((flags & X4_GC_FLAG_PINNED) == 0U)
        {
          old_hdr->size_flags &= ~X4_GC_FLAG_PINNED;
        }

      return NULL;
    }

  memcpy(new_ptr, ptr, (new_size < old_sz) ? new_size : old_sz);
  x4_gc_free(ptr);
  return new_ptr;
}

char *x4_gc_strdup(const char *str)
{
  size_t len;
  char *copy;

  if (str == NULL)
    {
      return NULL;
    }

  len  = strlen(str) + 1U;
  copy = (char *)x4_gc_alloc_atomic(len);
  if (copy != NULL)
    {
      memcpy(copy, str, len);
    }

  return copy;
}

void x4_gc_free(void *ptr)
{
  struct x4_gc_scope_s *sc = g_x4_gc_cur;
  struct x4_gc_hdr_s *hdr;
  uint32_t sz;

  if (ptr == NULL)
    {
      return;
    }

  if (sc == NULL || !sc->active)
    {
      free(ptr);
      return;
    }

  hdr = x4_gc_resolve_exact(sc, ptr);
  if (hdr == NULL)
    {
      sc->stats.rejected_frees++;
      syslog(LOG_WARNING,
             "[X4GC] Ignored invalid or duplicate free(%p)\n", ptr);
      return;
    }

  sz = x4_gc_hdr_size(hdr);
  x4_gc_unlink_hdr(sc, hdr);
  hdr->magic = X4_GC_MAGIC_FREED;
  free(hdr);

  sc->stats.live_blocks--;
  sc->stats.live_bytes -= sz;
  sc->stats.explicit_frees++;
}

void x4_gc_pin(const void *ptr)
{
  struct x4_gc_hdr_s *hdr = x4_gc_resolve_exact(g_x4_gc_cur, ptr);
  if (hdr != NULL)
    {
      hdr->size_flags |= X4_GC_FLAG_PINNED;
    }
}

void x4_gc_unpin(const void *ptr)
{
  struct x4_gc_hdr_s *hdr = x4_gc_resolve_exact(g_x4_gc_cur, ptr);
  if (hdr != NULL)
    {
      hdr->size_flags &= ~X4_GC_FLAG_PINNED;
    }
}

void x4_gc_get_stats(struct x4_gc_stats_s *out_stats)
{
  if (out_stats == NULL)
    {
      return;
    }

  if (g_x4_gc_cur != NULL && g_x4_gc_cur->active)
    {
      *out_stats = g_x4_gc_cur->stats;
    }
  else
    {
      memset(out_stats, 0, sizeof(*out_stats));
    }
}
