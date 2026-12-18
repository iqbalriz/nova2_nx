/* n2_loader.c -- loading N.O.V.A. 2's one module, libnova2.so.
 *
 * The APK's lib/armeabi-v7a holds the whole game as one library (Gameloft's
 * Glitch engine with its OpenGL ES 2 driver, Lua, vox): ARMv7 code with the
 * soft-float calling convention. Its 308 imports are libc, libm, pthreads,
 * BSD sockets and gl*, all served by the shims. It starts threads of its own
 * (the sound engine's, loaders, the online parts').
 *
 * Its natives are exported by name (Java_com_gameloft_android_GAND_GloftN2HP_
 * ..._nativeInit and so on) and are looked up once into g_n. It also exports
 * JNI_OnLoad, which System.loadLibrary calls with the VM. The APK's other
 * libraries (libStormGLOFT.so, libmthook.so: a repack's) are not loaded. MIT.
 */
#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "codespace.h"
#include "config.h"
#include "dcr_config.h"
#include "dcr_path.h"
#include "error.h"
#include "n2.h"
#include "imports.h"
#include "so_util.h"
#include "util.h"

static so_module g_mod;
N2Natives g_n;

#define P "Java_com_gameloft_android_GAND_GloftN2HP_"

static const struct {
  const char *sym;
  size_t off;
  int required;
} k_natives[] = {
#define NAT(s, f, req) {P s, offsetof(N2Natives, f), req}
    NAT("GameRenderer_nativeInit", RendererInit, 1),
    NAT("GameRenderer_nativeResize", RendererResize, 0),
    NAT("GameRenderer_nativeRender", RendererRender, 1),
    NAT("GameRenderer_nativeDestroy", RendererDestroy, 0),
    NAT("GameRenderer_onKeyboardFinish", RendererKeyboardFinish, 0),
    NAT("GameGLSurfaceView_nativePause", ViewPause, 0),
    NAT("GameGLSurfaceView_nativeResume", ViewResume, 0),
    NAT("GameGLSurfaceView_nativeSafePause", ViewSafePause, 0),
    NAT("GLGame_nativeInit", GameInit, 1),
    NAT("GLGame_nativeTouchPressed", TouchPressed, 1),
    NAT("GLGame_nativeTouchMoved", TouchMoved, 1),
    NAT("GLGame_nativeTouchReleased", TouchReleased, 1),
    NAT("GLGame_nativeSetOnKeyDown", KeyDown, 0),
    NAT("GLGame_nativeSetOnKeyUp", KeyUp, 0),
    NAT("GLGame_nativeAccelerometer", Accelerometer, 0),
    NAT("GLGame_nativeCanInterrupt", CanInterrupt, 0),
    NAT("GLMediaPlayer_nativeInit", MediaInit, 0),
    NAT("GLMediaPlayer_nativeGetTotalSounds", MediaTotalSounds, 0),
    NAT("GLMediaPlayer_nativeGetTotalSoundsOfSameInstance", MediaTotalSoundsOfSameInstance, 0),
    NAT("GLResLoader_nativeInit", ResInit, 0),
    NAT("GLUtils_Device_nativeInit", DeviceInit, 0),
#undef NAT
};

static int bind_natives(void) {
  int missing = 0;
  for (unsigned i = 0; i < sizeof k_natives / sizeof k_natives[0]; i++) {
    uintptr_t a = so_try_find_addr_rx(&g_mod, k_natives[i].sym);
    memcpy((uint8_t *)&g_n + k_natives[i].off, &a, sizeof a); /* a function pointer's slot */
    if (!a) {
      debugPrintf("[boot] %s native %s%s\n", k_natives[i].required ? "MISSING" : "no", k_natives[i].sym,
                  k_natives[i].required ? "" : " (optional)");
      missing += k_natives[i].required;
    }
  }
  return missing;
}

uintptr_t n2_engine_sym(const char *name) { return so_try_find_addr_rx(&g_mod, name); }

/* ----------------------------------------------------------- SWP */
/* libnova2.so's Glitch code guards its shared counts with spin locks made of
 * SWP (ARMv6's atomic swap: 27 of them, in glitch::io and the scene code's
 * smart pointers). ARMv8 took SWP out of AArch32: on the Switch's Cortex-A57
 * it is an undefined instruction (the first one killed the game in
 * CMemoryReadFile's destructor, right after the intro). Each is rewritten as a
 * branch to a stub of its own doing the same swap with LDREX/STREX:
 *
 *   push {a, b, c}           three registers the SWP does not name
 *   mrs  c, APSR             the flags, kept
 *   1: ldrex a, [Rn]         SWPB: ldrexb / strexb
 *   strex b, Rt2, [Rn]
 *   cmp  b, #0
 *   bne  1b
 *   mov  Rt, a               Rt may be Rt2: it is read before
 *   msr  APSR_nzcvq, c
 *   pop  {a, b, c}
 *   b    <next instruction>
 *
 * SWP orders nothing more than the swap itself, and neither do these. The
 * stubs go in the tail of the executable segment's last page (mapped RX with
 * it, 1160 bytes here); only ARM functions' words are taken (a Thumb pair can
 * look like one). Before so_finalize, in the staging copy: branches are
 * relative, so the final address does not matter. */
#define SWP_STUB_WORDS 10

static uint32_t arm_branch(uint32_t cond, uint32_t from, uint32_t to) {
  return cond << 28 | 0x0A000000u | (((uint32_t)((int32_t)(to - (from + 8)) >> 2)) & 0x00FFFFFFu);
}

/* the ARM function holding module offset off: 1, Thumb or none: 0 */
static int in_arm_function(so_module *m, uint32_t off) {
  for (int i = 0; i < m->num_syms; i++) {
    const Elf32_Sym *sy = &m->syms[i];
    if (ELF32_ST_TYPE(sy->st_info) != STT_FUNC || !sy->st_size || sy->st_shndx == SHN_UNDEF)
      continue;
    const uint32_t lo = sy->st_value & ~1u;
    if (off >= lo && off < lo + sy->st_size)
      return !(sy->st_value & 1);
  }
  return 0;
}

static void fix_swp(so_module *m) {
  uint8_t *img = m->load_base;
  uint32_t tlo = 0, thi = 0, pool_lo = 0, pool_hi = 0;
  for (int i = 0; i < m->elf_hdr->e_shnum; i++)
    if (!strcmp(m->shstrtab + m->sec_hdr[i].sh_name, ".text")) {
      tlo = m->sec_hdr[i].sh_addr;
      thi = tlo + m->sec_hdr[i].sh_size;
    }
  for (int i = 0; i < m->phnum; i++) {
    const Elf32_Phdr *ph = &m->phdr[i];
    if (ph->p_type == PT_LOAD && (ph->p_flags & PF_X)) {
      pool_lo = (ph->p_vaddr + ph->p_memsz + 3) & ~3u;
      pool_hi = (ph->p_vaddr + ph->p_memsz + 0xFFF) & ~0xFFFu;
    }
  }
  /* the next segment must not start inside that page */
  for (int i = 0; i < m->phnum; i++) {
    const Elf32_Phdr *ph = &m->phdr[i];
    if (ph->p_type == PT_LOAD && !(ph->p_flags & PF_X) && ph->p_vaddr < pool_hi && ph->p_vaddr >= pool_lo)
      pool_hi = ph->p_vaddr & ~3u;
  }
  int fixed = 0, thumb = 0, full = 0;
  uint32_t at = pool_lo;
  for (uint32_t off = tlo; off + 4 <= thi; off += 4) {
    uint32_t *site = (uint32_t *)(img + off);
    const uint32_t w = *site;
    if ((w & 0x0FB00FF0u) != 0x01000090u || (w >> 28) != 0xE)
      continue;
    if (!in_arm_function(m, off)) {
      thumb++;
      continue;
    }
    if (at + 4 * SWP_STUB_WORDS > pool_hi) {
      full++;
      continue;
    }
    const uint32_t byte = (w >> 22) & 1, rn = (w >> 16) & 0xF, rt = (w >> 12) & 0xF, rt2 = w & 0xF;
    uint32_t r[3], n = 0;
    for (uint32_t k = 0; k < 13 && n < 3; k++)
      if (k != rn && k != rt && k != rt2)
        r[n++] = k;
    const uint32_t a = r[0], b = r[1], c = r[2], mask = 1u << a | 1u << b | 1u << c;
    uint32_t *s = (uint32_t *)(img + at);
    s[0] = 0xE92D0000u | mask;                                            /* push {a,b,c} */
    s[1] = 0xE10F0000u | c << 12;                                         /* mrs c, APSR */
    s[2] = (byte ? 0xE1D00F9Fu : 0xE1900F9Fu) | rn << 16 | a << 12;       /* ldrex(b) a, [rn] */
    s[3] = (byte ? 0xE1C00F90u : 0xE1800F90u) | rn << 16 | b << 12 | rt2; /* strex(b) b, rt2, [rn] */
    s[4] = 0xE3500000u | b << 16;                                         /* cmp b, #0 */
    s[5] = arm_branch(0x1, at + 20, at + 8);                              /* bne 1b */
    s[6] = 0xE1A00000u | rt << 12 | a;                                    /* mov rt, a */
    s[7] = 0xE128F000u | c;                                               /* msr APSR_nzcvq, c */
    s[8] = 0xE8BD0000u | mask;                                            /* pop {a,b,c} */
    s[9] = arm_branch(0xE, at + 36, off + 4);                             /* b back */
    *site = arm_branch(0xE, off, at);
    at += 4 * SWP_STUB_WORDS;
    fixed++;
  }
  debugPrintf("[boot] %s: %d SWP -> LDREX/STREX stubs at +0x%x (%u of %u bytes)%s; %d look-alike(s) in Thumb code "
              "left\n",
              m->base_name, fixed, (unsigned)pool_lo, (unsigned)(at - pool_lo), (unsigned)(pool_hi - pool_lo),
              full ? ", SOME NOT FIXED (no room)" : "", thumb);
}

/* The radio and briefing box (portrait and text, CDialogTextBox) is a
 * sprite laid out for an 800-wide screen, but the rectangle its text is
 * centred in follows the real width: at 854x480 the text sits 27 pixels to
 * the right and runs out of the box (seen on the Switch, 2026-12-18; at
 * 800x480 it fits). CDialogTextBox::Draw puts the text at the rectangle's
 * middle + 37 ("add r6, r6, #37" at 0x27f230). One step of that number moves
 * the text about 2 pixels of the 854-wide screen, so it loses a quarter of
 * the extra width: 24 at 854 (measured: 37 is 23 px too far right, 10 is 29
 * px too far left). */
#define DLG_TEXT_ADD 0x27f230u
static void fix_dialog_text(so_module *m) {
  uint32_t *site = (uint32_t *)((uint8_t *)m->load_base + DLG_TEXT_ADD);
  if (*site != 0xE2866025u) { /* add r6, r6, #37 */
    debugPrintf("[boot] dialog text: 0x%08x at +0x%x, not the expected add: left alone\n", (unsigned)*site,
                DLG_TEXT_ADD);
    return;
  }
  const int dx = 37 - (dcr_config()->game_w - 800) / 4;
  if (dx == 37)
    return;
  *site = dx >= 0 ? 0xE2866000u | (uint32_t)dx          /* add r6, r6, #dx */
                  : 0xE2466000u | (uint32_t)(-dx & 0xFF); /* sub r6, r6, #-dx */
  debugPrintf("[boot] dialog text: centred %d instead of 37 to the right (render width %d)\n", dx,
              dcr_config()->game_w);
}

/* The same box in a level, under the HUD (ILevelTutorial::DrawDialog), puts
 * its text at x = screen width / 1.85 (a double in the literal pool at
 * 0x28e110, used nowhere else): 432 at 800, right for the box, but 461 at
 * 854, where the text runs out of the box on the right (seen on the Switch,
 * 2026-12-18). The divisor becomes 1.85 * width / 800, so the text stays at
 * the 800 layout's 432 whatever the width. */
#define TUT_TEXT_DIV 0x28e110u
static void fix_tutorial_text(so_module *m) {
  double *div = (double *)((uint8_t *)m->load_base + TUT_TEXT_DIV);
  if (*div != 1.85) {
    debugPrintf("[boot] level dialog text: no 1.85 at +0x%x: left alone\n", TUT_TEXT_DIV);
    return;
  }
  const int w = dcr_config()->game_w;
  if (w == 800)
    return;
  *div = 1.85 * w / 800.0;
  debugPrintf("[boot] level dialog text: x = width / %.4f (render width %d)\n", *div, w);
}

int n2_load_engine(void) {
  char path[512];
  snprintf(path, sizeof path, "%s/%s", dcr_game_root(), N2_LIB);
  int rc = so_load(&g_mod, path, NULL, PORT_SO_REGION_BYTES);
  if (rc < 0) {
    const char *why = rc == -1 ? "cannot open it, or it is not a 32-bit ARM ELF"
                    : rc == -2 ? "out of memory"
                    : rc == -3 ? "larger than PORT_SO_REGION_BYTES"
                    : rc == -4 ? "too many program headers" : "?";
    debugPrintf("[boot] so_load(%s) failed rc=%d: %s\n", path, rc, why);
    return -1;
  }
  so_relocate(&g_mod);
  const int missing = so_resolve(&g_mod, dcr_imports, dcr_imports_count, 1);
  debugPrintf("[boot] %s %u KB  staged %p -> %p  (%d unresolved imports)\n", g_mod.base_name,
              (unsigned)(g_mod.load_size >> 10), g_mod.load_base, g_mod.load_virtbase, missing);
  so_fix_kuser_helpers(&g_mod);
  fix_swp(&g_mod);
  fix_dialog_text(&g_mod);
  fix_tutorial_text(&g_mod);
  so_finalize(&g_mod);
  so_flush_caches(&g_mod);
  if (bind_natives()) {
    debugPrintf("[boot] %s is not the N.O.V.A. 2 library this port knows\n", N2_LIB);
    return -2;
  }
  debugPrintf("[boot] engine: N.O.V.A. 2, mapped at %p\n", g_mod.load_virtbase);
  return 0;
}

/* Android runs a library's constructors inside System.loadLibrary. */
void n2_run_constructors(void) {
  so_execute_init_array(&g_mod);
  debugPrintf("[boot] %s constructors done\n", N2_LIB);
}

/* System.loadLibrary then calls JNI_OnLoad(vm) (the library keeps the VM, for
 * its own threads' AttachCurrentThread). */
void n2_call_jni_onload(void) {
  jint (*onload)(void *vm, void *reserved) = (void *)so_try_find_addr_rx(&g_mod, "JNI_OnLoad");
  if (!onload)
    return;
  const jint v = onload(g_jni_vm, NULL);
  debugPrintf("[boot] JNI_OnLoad -> 0x%x\n", (unsigned)v);
}
