/* n2_stacks.c -- thread stacks from a pool kept aside at start-up.
 *
 * libnx's threadCreate(..., stack_mem NULL, ...) takes the stack from the
 * heap (memalign) and maps it into the stack region with svcMapMemory, which
 * wants pages in the plain heap state. Once the graphics driver and the game
 * have used the heap for a while, the stacks it hands out were refused with
 * 0xd401 (InvalidCurrentMemory) -- the sound engine's thread among them
 * ("[pthread] threadCreate(1024 KB) failed 0xd401", Eden, Dungeon Hunter 2: its
 * threads did not start and it had no sound. So every thread created without
 * a stack of its own gets one from a pool taken from the heap at start-up,
 * before anything else has touched those pages; a closed thread's stack goes
 * back to the pool. When the pool is used up, libnx's own way is the fallback.
 *
 * Linked with -Wl,--wrap=threadCreate -Wl,--wrap=threadClose (Makefile). MIT.
 */
#include <malloc.h>
#include <string.h>
#include <switch.h>

#include "n2.h"
#include "util.h"

#define POOL_BYTES (24u * 1024 * 1024)
#define MAX_BLOCKS 96

Result __real_threadCreate(Thread *t, ThreadFunc entry, void *arg, void *stack_mem, size_t stack_sz, int prio,
                           int cpuid);
Result __real_threadClose(Thread *t);

static uint8_t *g_pool;
static Mutex g_lock;
/* the pool's blocks in address order; a free block has used 0 */
static struct {
  uint32_t off, size;
  int used;
} g_blk[MAX_BLOCKS];
static int g_nblk;
static unsigned long g_given, g_fallback;

void n2_stacks_init(void) {
  if (g_pool)
    return;
  mutexInit(&g_lock);
  g_pool = memalign(0x1000, POOL_BYTES);
  if (!g_pool) {
    debugPrintf("[stacks] no %u MB for the thread stacks: libnx's own stacks\n", POOL_BYTES >> 20);
    return;
  }
  g_blk[0].off = 0, g_blk[0].size = POOL_BYTES, g_blk[0].used = 0;
  g_nblk = 1;
  debugPrintf("[stacks] %u MB kept for thread stacks at %p\n", POOL_BYTES >> 20, g_pool);
}

static void *take(size_t size) {
  void *p = NULL;
  mutexLock(&g_lock);
  for (int i = 0; i < g_nblk; i++) {
    if (g_blk[i].used || g_blk[i].size < size)
      continue;
    if (g_blk[i].size > size) {
      if (g_nblk >= MAX_BLOCKS)
        continue; /* no room to split: a block that fits exactly, or none */
      memmove(&g_blk[i + 2], &g_blk[i + 1], (size_t)(g_nblk - i - 1) * sizeof g_blk[0]);
      g_blk[i + 1].off = g_blk[i].off + (uint32_t)size;
      g_blk[i + 1].size = g_blk[i].size - (uint32_t)size;
      g_blk[i + 1].used = 0;
      g_blk[i].size = (uint32_t)size;
      g_nblk++;
    }
    g_blk[i].used = 1;
    p = g_pool + g_blk[i].off;
    break;
  }
  mutexUnlock(&g_lock);
  return p;
}

static int give_back(void *p) {
  if (!g_pool || (uint8_t *)p < g_pool || (uint8_t *)p >= g_pool + POOL_BYTES)
    return 0;
  const uint32_t off = (uint32_t)((uint8_t *)p - g_pool);
  mutexLock(&g_lock);
  for (int i = 0; i < g_nblk; i++) {
    if (g_blk[i].off != off || !g_blk[i].used)
      continue;
    g_blk[i].used = 0;
    /* merge with the free neighbours */
    if (i + 1 < g_nblk && !g_blk[i + 1].used) {
      g_blk[i].size += g_blk[i + 1].size;
      memmove(&g_blk[i + 1], &g_blk[i + 2], (size_t)(g_nblk - i - 2) * sizeof g_blk[0]);
      g_nblk--;
    }
    if (i > 0 && !g_blk[i - 1].used) {
      g_blk[i - 1].size += g_blk[i].size;
      memmove(&g_blk[i], &g_blk[i + 1], (size_t)(g_nblk - i - 1) * sizeof g_blk[0]);
      g_nblk--;
    }
    break;
  }
  mutexUnlock(&g_lock);
  return 1;
}

Result __wrap_threadCreate(Thread *t, ThreadFunc entry, void *arg, void *stack_mem, size_t stack_sz, int prio,
                           int cpuid) {
  if (stack_mem || !g_pool)
    return __real_threadCreate(t, entry, arg, stack_mem, stack_sz, prio, cpuid);
  const size_t size = (stack_sz + 0xFFF) & ~(size_t)0xFFF;
  void *mem = take(size);
  if (!mem) {
    if (g_fallback++ < 4)
      debugPrintf("[stacks] pool used up (%u KB asked): libnx's own stack\n", (unsigned)(size >> 10));
    return __real_threadCreate(t, entry, arg, NULL, stack_sz, prio, cpuid);
  }
  Result rc = __real_threadCreate(t, entry, arg, mem, size, prio, cpuid);
  if (R_FAILED(rc)) {
    debugPrintf("[stacks] threadCreate with a pool stack (%u KB) failed 0x%x\n", (unsigned)(size >> 10),
                (unsigned)rc);
    give_back(mem);
    return rc;
  }
  g_given++;
  return rc;
}

Result __wrap_threadClose(Thread *t) {
  void *mem = t ? t->stack_mem : NULL;
  const int ours = t && !t->owns_stack_mem;
  Result rc = __real_threadClose(t);
  if (R_SUCCEEDED(rc) && ours && mem)
    give_back(mem);
  return rc;
}
