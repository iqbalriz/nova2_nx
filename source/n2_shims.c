/* n2_shims.c -- the bionic symbols libnova2.so imports that the runtime has
 * no shim for. MIT.
 *
 *   __dso_handle      the module's handle for __cxa_atexit (only its address
 *                     is used: the destructors registered with it never run)
 *   fgetpos, fsetpos  bionic's fpos_t is its 32-bit off_t: a position from
 *   rewind            ftell / fseek (the runtime's, which know bionic's FILE)
 *   wprintf           wide text to stdout: a phone's logcat dropped it too
 *   sbrk              the program break: there is none to grow here; a game
 *                     only reads it (sbrk(0)) for its memory statistics
 */
#include <stdint.h>
#include <switch.h>

#include "bionic.h"

void *b___dso_handle = &b___dso_handle;

long b_ftell(void *fp);
int b_fseek(void *fp, long off, int whence);
void b_clearerr(void *fp);

int b_fgetpos(void *fp, int32_t *pos) {
  const long p = b_ftell(fp);
  if (p < 0)
    return -1;
  *pos = (int32_t)p;
  return 0;
}

int b_fsetpos(void *fp, const int32_t *pos) { return b_fseek(fp, (long)*pos, 0 /* SEEK_SET */); }

void b_rewind(void *fp) {
  b_fseek(fp, 0, 0 /* SEEK_SET */);
  b_clearerr(fp);
}

int b_wprintf(const void *fmt, ...) {
  (void)fmt;
  return 0;
}

void *b_sbrk(intptr_t incr) {
  static uint8_t brk_area[16];
  return incr == 0 ? (void *)brk_area : (void *)-1;
}
