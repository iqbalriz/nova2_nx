/* n2_game.c -- plays the part of the game's Java: the activity (GLGame) and
 * its GLSurfaceView (GameGLSurfaceView) with its renderer (GameRenderer).
 *
 * What the Java does, in order (read out of the APK's classes.dex), and what
 * this file does for it:
 *
 *   GLGame.onCreate                 (the installer and its licence check: not
 *                                   here, the data is the player's own folder);
 *                                   the language from the phone's locale
 *                                   (GLGame.getLanguage)
 *   GameRenderer.onSurfaceCreated   GLResLoader.init(): nativeInit();
 *                                   GLMediaPlayer.init(): the sound counts,
 *                                   nativeInit(); GLGame.nativeInit();
 *                                   GameRenderer.nativeInit(width, height,
 *                                   language); then MyVideoView plays
 *                                   GLVideo.mp4 before the first frame
 *   GameRenderer.onSurfaceChanged   nativeResize(w, h)
 *   GameRenderer.onDrawFrame        nativePause / nativeResume when the focus
 *                                   went or came back, nativeRender()
 *   GLGame.onTouchEvent             nativeTouchPressed / Moved / Released(x, y,
 *                                   pointer id), in the view's own pixels
 *   GLGame.onKeyDown / Up           nativeSetOnKeyDown / Up(Android key code)
 *   GLGame.onPause                  nativeCanInterrupt(), nativeSafePause()
 *
 * The library also swaps the buffers itself while it loads
 * (GameRenderer.swapEGLBuffers) and asks for the keyboard (the pilot's name):
 * the console's own keyboard applet stands in for the phone's.
 *
 * On Android the UI thread (input) and the GL thread (frames) run side by side;
 * here one thread does both, in the order a frame sees them: input, then the
 * frame, then the present. The library's own threads (the sound engine's,
 * loaders) run as they did. MIT.
 */
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <switch.h>

#include "config.h"
#include "dcr_boost.h"
#include "dcr_config.h"
#include "dcr_path.h"
#include "dcr_setup.h"
#include "dcr_time.h"
#include "error.h"
#include "gl_layer.h"
#include "n2.h"
#include "jni.h"
#include "rt_applet.h"
#include "rt_pad.h"
#include "rt_window.h"
#include "util.h"
#include "watchdog.h"

#define ENV g_jni_env

/* The shared EGL layer (gl_mesa.c / gl_null.c), as plain C: both define
 * these with the same register-level signatures. */
typedef int32_t fEGLint;
void *b_eglGetDisplay(void *native);
unsigned b_eglInitialize(void *d, fEGLint *maj, fEGLint *min);
unsigned b_eglChooseConfig(void *d, const fEGLint *attrs, void **cfgs, fEGLint cap, fEGLint *num);
void *b_eglCreateWindowSurface(void *d, void *cfg, void *win, const fEGLint *attrs);
void *b_eglCreateContext(void *d, void *cfg, void *share, const fEGLint *attrs);
unsigned b_eglMakeCurrent(void *d, void *draw, void *read, void *ctx);
unsigned b_eglSwapInterval(void *d, fEGLint interval);
unsigned b_eglSwapBuffers(void *d, void *s);
unsigned b_eglDestroySurface(void *d, void *s);
unsigned b_eglDestroyContext(void *d, void *c);
unsigned b_eglTerminate(void *d);
fEGLint b_eglGetError(void);

#define EGL_NONE 0x3038
#define EGL_RED_SIZE 0x3024
#define EGL_GREEN_SIZE 0x3023
#define EGL_BLUE_SIZE 0x3022
#define EGL_DEPTH_SIZE 0x3025
#define EGL_STENCIL_SIZE 0x3026
#define EGL_SURFACE_TYPE 0x3033
#define EGL_WINDOW_BIT 0x0004
#define EGL_RENDERABLE_TYPE 0x3040
#define EGL_OPENGL_ES2_BIT 0x0004
#define EGL_CONTEXT_CLIENT_VERSION 0x3098
#define EGL_OPENGL_ES_API 0x30A0

/* Android key codes */
#define AK_BACK 4
#define AK_MENU 82

static int g_w, g_h; /* the window: the phone screen the game is told it has */
int g_game_w = N2_DEF_W, g_game_h = N2_DEF_H;
static void *g_dpy, *g_surf, *g_ctx;
static int g_engine_up;
static void *g_cls_renderer, *g_cls_game, *g_cls_media, *g_cls_view, *g_cls_res, *g_cls_device;
static void *g_renderer, *g_activity; /* the instances the instance natives are called on */
static int g_focus_lost, g_focus_back; /* GameGLSurfaceView.a / .b: nativePause / nativeResume next frame */

/* For the watchdog: frames presented, and whether frames are expected. */
uint64_t dcr_boot_frames(void) { return dcr_gl_frames(); }

/* The runtime logs the translation of the paths this answers 1 for, and the
 * first opens (dcr_path.c, bionic_io.c): the game's own files, once asked for. */
int dcr_path_traced(const char *p) {
  if (!p)
    return 0;
  if (strstr(p, ".apk"))
    return 1;
  return dcr_config()->log_files && (strstr(p, "gameloft") || strstr(p, "/data/"));
}

/* ----------------------------------------------------------- touch */
/* The game is played by touch only (its HUD is a set of screen zones). Real
 * fingers and the pad's virtual ones share the game's pointer ids, 0 to 4, in
 * the game's display pixels (g_w x g_h). */
#define MAX_FINGERS 5
static struct {
  int on, virt;
  int echo; /* a move to the same place is still to be sent (see touch_echo) */
  u32 id;
  int x, y;
} g_finger[MAX_FINGERS];
static int g_touch_ready;

static void touch_init(void) {
  hidInitializeTouchScreen();
  g_touch_ready = 1;
}

/* The Java hands MotionEvent's coordinates over as they are: the game takes
 * touches in its display's pixels. */
/* action 1 down, 0 up, 2 move (the slot is the pointer: 0 to 4) */
static void send_touch(int slot, int action, int x, int y) {
  if (action == 1)
    g_n.TouchPressed(ENV, g_cls_game, x, y, slot);
  else if (action == 0)
    g_n.TouchReleased(ENV, g_cls_game, x, y, slot);
  else
    g_n.TouchMoved(ENV, g_cls_game, x, y, slot);
}

/* The pad's fingers (buttons.txt, the cursor, the stick) are placed in one
 * 800 x 480 picture whatever the game's size: scaled to it here. */
#define REF_W 800
#define REF_H 480
static int ref_x(int x) { return (int)((int64_t)x * N2_GAME_W / REF_W); }
static int ref_y(int y) { return (int)((int64_t)y * N2_GAME_H / REF_H); }

/* a pad-made finger at x,y (800 x 480): a slot from the pool, held until it is let go */
static int vt_down(int x, int y) {
  x = ref_x(x), y = ref_y(y);
  for (int k = 0; k < MAX_FINGERS; k++)
    if (!g_finger[k].on) {
      g_finger[k].on = 1, g_finger[k].virt = 1, g_finger[k].echo = 1, g_finger[k].id = 0xffff0000u + (u32)k;
      g_finger[k].x = x, g_finger[k].y = y;
      if (dcr_config()->log_input)
        debugPrintf("[input] pad touch %d down %d,%d\n", k, x, y);
      send_touch(k, 1, x, y);
      return k;
    }
  return -1;
}

static void vt_move(int slot, int x, int y) {
  x = ref_x(x), y = ref_y(y);
  if (slot < 0 || (g_finger[slot].x == x && g_finger[slot].y == y))
    return;
  g_finger[slot].x = x, g_finger[slot].y = y;
  send_touch(slot, 2, x, y);
}

static void vt_up(int slot) {
  if (slot < 0 || !g_finger[slot].on)
    return;
  if (dcr_config()->log_input)
    debugPrintf("[input] pad touch %d up %d,%d\n", slot, g_finger[slot].x, g_finger[slot].y);
  send_touch(slot, 0, g_finger[slot].x, g_finger[slot].y);
  g_finger[slot].on = 0, g_finger[slot].virt = 0;
}

/* HidTouchScreenState -> nativeOnTouch per finger: the 1280x720 touch screen
 * mapped onto the game's display. */
/* A finger that went down in an earlier frame gets one move to where it
 * already is. The gameswf buttons inside the menus (the world map's places)
 * only take a release after a move: a phone's finger always wobbles a little,
 * a pad's finger or a still finger on the Switch's screen does not. The move
 * goes out the frame after the down, so the down is seen alone first. */
static void touch_echo(void) {
  for (int k = 0; k < MAX_FINGERS; k++)
    if (g_finger[k].on && g_finger[k].echo) {
      g_finger[k].echo = 0;
      send_touch(k, 2, g_finger[k].x, g_finger[k].y);
    }
}

static void touch_poll(void) {
  if (!g_touch_ready || !dcr_config()->touch)
    return;
  HidTouchScreenState st;
  memset(&st, 0, sizeof st);
  if (!hidGetTouchScreenStates(&st, 1))
    return;
  int seen[MAX_FINGERS] = {0};
  for (s32 i = 0; i < st.count; i++) {
    const int x = (int)((int64_t)st.touches[i].x * N2_GAME_W / 1280);
    const int y = (int)((int64_t)st.touches[i].y * N2_GAME_H / 720);
    int slot = -1, free_slot = -1;
    for (int k = 0; k < MAX_FINGERS; k++) {
      if (g_finger[k].on && !g_finger[k].virt && g_finger[k].id == st.touches[i].finger_id)
        slot = k;
      else if (!g_finger[k].on && free_slot < 0)
        free_slot = k;
    }
    if (slot < 0) {
      if (free_slot < 0)
        continue;
      slot = free_slot;
      g_finger[slot].on = 1, g_finger[slot].virt = 0, g_finger[slot].echo = 1, g_finger[slot].id = st.touches[i].finger_id;
      g_finger[slot].x = x, g_finger[slot].y = y;
      if (dcr_config()->log_input)
        debugPrintf("[input] touch %d down %d,%d\n", slot, x, y);
      send_touch(slot, 1, x, y);
    } else if (g_finger[slot].x != x || g_finger[slot].y != y) {
      g_finger[slot].x = x, g_finger[slot].y = y;
      send_touch(slot, 2, x, y);
    }
    seen[slot] = 1;
  }
  for (int k = 0; k < MAX_FINGERS; k++)
    if (g_finger[k].on && !g_finger[k].virt && !seen[k]) {
      if (dcr_config()->log_input)
        debugPrintf("[input] touch %d up %d,%d\n", k, g_finger[k].x, g_finger[k].y);
      send_touch(k, 0, g_finger[k].x, g_finger[k].y);
      g_finger[k].on = 0;
    }
}

/* ----------------------------------------------------------- buttons.txt */
/* The pad's buttons as fingers on the game's HUD, in the pad's 800 x 480
 * picture (scaled to the game's size). <game folder>/buttons.txt can change
 * each one: "NAME x y" ("JOY x y r" for the left stick: a finger put down at
 * x,y and moved up to r pixels); a negative x turns one off. Written on the
 * first start with every line commented out. The defaults are the places of
 * N.O.V.A. 2's touch HUD, read off a 1280x720 screenshot of the first
 * mission (hardware, 2026-12-18). */
static const struct {
  const char *name;
  u64 button;
  int x, y; /* the default place; x < 0: none */
} k_btn_names[] = {
    {"A", HidNpadButton_A, 400, 365},   /* ACTIVATE (bottom middle, e.g. a mounted gun): placed by anchored_defaults; look mode only */
    {"B", HidNpadButton_B, 772, 450},   /* jump: placed by anchored_defaults */
    {"X", HidNpadButton_X, 669, 33},    /* the weapon icon (top right): reload (tested) */
    {"Y", HidNpadButton_Y, 669, 33},    /* next weapon: a swipe to the left from here (the weapon icon) */
    {"L", HidNpadButton_L, 766, 331},   /* the special (lightning) button: placed by anchored_defaults */
    {"R", HidNpadButton_R, 697, 92},    /* the grenade icon (top right): throw (untested) */
    {"ZL", HidNpadButton_ZL, 47, 240},  /* leave a mounted gun (the arrow, left middle): placed by anchored_defaults */
    {"ZR", HidNpadButton_ZR, 725, 398}, /* fire: placed by anchored_defaults */
    {"UP", HidNpadButton_Up, -1, 0},
    {"DOWN", HidNpadButton_Down, -1, 0},
    {"LEFT", HidNpadButton_Left, -1, 0},
    {"RIGHT", HidNpadButton_Right, -1, 0},
    {"MINUS", HidNpadButton_Minus, -1, 0}, /* none: the phone's Back key (pause, or back in a menu) */
    {"PLUS", HidNpadButton_Plus, -1, 0},   /* none: the phone's Menu key */
};
#define NBTN ((int)(sizeof k_btn_names / sizeof k_btn_names[0]))
#define BTN_A 0
#define BTN_Y 3
#define BTN_L 4
#define BTN_ZL 6
#define BTN_ZR 7
#define BTN_MINUS 12
#define BTN_PLUS 13
static struct {
  int on, x, y;
  int slot; /* finger + 1 while held, 0 = none */
} g_btn[NBTN];
/* the virtual stick (bottom left) */
static int g_joy_on = 1, g_joy_x = 53, g_joy_y = 421, g_joy_r = 40, g_joy_slot = -1;
#define JOY_STEP 6.0f /* the most the stick finger slides in a frame (800 x 480 pixels) */

static const char k_buttons_help[] =
    "# nova2_nx: the controller's buttons as fingers on the game's touch controls.\n"
    "# One line per button: NAME x y, in an 800 x 480 picture of the screen (0,0 top\n"
    "# left; scaled to the game's render_size). NAME is A B X Y L R ZL ZR UP DOWN LEFT\n"
    "# RIGHT MINUS PLUS; JOY x y r is the left stick (a finger put down at x,y and\n"
    "# pushed up to r pixels). Remove the '#' to use a line; a negative x turns the\n"
    "# button off. Read when the game starts. MINUS turned off is the phone's Back\n"
    "# key, PLUS its Menu key; A taps at the cursor in cursor mode (R3 switches).\n"
    "# Y is a swipe to the left from its place (the weapons change by swiping).\n"
    "# A is the game's ACTIVATE button, ZL the arrow that leaves a mounted gun.\n"
    "# d-pad LEFT / RIGHT swipe L's place (the special power) to choose the power.\n"
    "# The lines below are the defaults the port uses without this file, for the\n"
    "# render_size this file was written with (delete it after changing that).\n";

/* The game's touch controls at the bottom (the stick, fire, special, jump)
 * keep their size in pixels and their distance from the corners whatever the
 * screen; the icons at the top scale with it (k_btn_names). Measured on the
 * Switch at 1280x720 and 854x480 (2026-12-18), the same in both. */
static void anchored_defaults(void) {
  const int W = N2_GAME_W, H = N2_GAME_H;
  static const struct {
    int btn;    /* index in k_btn_names */
    int dx, dy; /* game pixels from the right edge and the bottom */
  } k[] = {{BTN_ZR, 120, 123}, {4 /* L */, 55, 222}, {1 /* B */, 45, 45}};
  for (unsigned i = 0; i < sizeof k / sizeof k[0]; i++) {
    g_btn[k[i].btn].x = (W - k[i].dx) * REF_W / W;
    g_btn[k[i].btn].y = (H - k[i].dy) * REF_H / H;
  }
  /* ACTIVATE: in the middle, 115 px from the bottom; a mounted gun's exit
   * arrow: 50 px from the left, half way down (seen at 854x480) */
  g_btn[BTN_A].x = REF_W / 2, g_btn[BTN_A].y = (H - 115) * REF_H / H;
  g_btn[BTN_ZL].x = 50 * REF_W / W, g_btn[BTN_ZL].y = REF_H / 2;
  /* the stick: 85 px from the left, 88 from the bottom, ~60 px of travel */
  g_joy_x = 85 * REF_W / W;
  g_joy_y = (H - 88) * REF_H / H;
  g_joy_r = 60 * REF_W / W;
}

static void buttons_load(void) {
  for (int i = 0; i < NBTN; i++)
    g_btn[i].on = k_btn_names[i].x >= 0, g_btn[i].x = k_btn_names[i].x, g_btn[i].y = k_btn_names[i].y;
  anchored_defaults();
  char path[DCR_PATH_MAX];
  snprintf(path, sizeof path, "%s/buttons.txt", dcr_game_root());
  FILE *f = fopen(path, "r");
  if (!f) {
    f = fopen(path, "w");
    if (f) {
      fputs(k_buttons_help, f);
      fprintf(f, "#JOY %d %d %d\n", g_joy_x, g_joy_y, g_joy_r);
      for (int i = 0; i < NBTN; i++)
        if (g_btn[i].on)
          fprintf(f, "#%s %d %d\n", k_btn_names[i].name, g_btn[i].x, g_btn[i].y);
      fclose(f);
    }
    debugPrintf("[input] buttons: the defaults for %dx%d (JOY %d %d %d, ZR %d %d)\n", N2_GAME_W, N2_GAME_H, g_joy_x,
                g_joy_y, g_joy_r, g_btn[BTN_ZR].x, g_btn[BTN_ZR].y);
    return;
  }
  char line[160];
  int n = 0;
  while (fgets(line, sizeof line, f)) {
    char name[16];
    int x, y, r = 50;
    const char *p = line;
    while (isspace((unsigned char)*p))
      p++;
    if (*p == '#' || !*p)
      continue;
    const int got = sscanf(p, "%15s %d %d %d", name, &x, &y, &r);
    if (got < 3)
      continue;
    for (char *c = name; *c; c++)
      *c = (char)toupper((unsigned char)*c);
    if (!strcmp(name, "JOY")) {
      g_joy_on = x >= 0, g_joy_x = x, g_joy_y = y, g_joy_r = got >= 4 && r > 0 ? r : 50;
      n++;
      continue;
    }
    for (int i = 0; i < NBTN; i++)
      if (!strcmp(name, k_btn_names[i].name)) {
        g_btn[i].on = x >= 0, g_btn[i].x = x, g_btn[i].y = y;
        n++;
      }
  }
  fclose(f);
  debugPrintf("[input] buttons.txt: %d line(s) over the defaults%s\n", n,
              g_joy_on ? "" : "; the left stick moves the cursor");
}

/* ----------------------------------------------------------------- pad */
static PadState g_pads[RT_PAD_SLOTS]; /* players 1-8, then the attached Joy-Cons */
static int g_pad_ready, g_pad_present;
static float g_stick[2][2];
static u64 g_buttons;
static float g_ptr_x, g_ptr_y; /* the cursor, in the pad's 800 x 480 */
static u64 g_ptr_seen;
static int g_ptr_slot = -1, g_ptr_init;
#define PTR_SPEED 480.0f /* pad pixels a second at full stick */

/* The right stick has two jobs: the cursor (menus) and the look (play: on a
 * phone, a finger dragged on the right of the screen turns the view). R3
 * switches between them; Minus or Plus (the pause menu) brings the cursor,
 * and pushing the left stick (walking) brings the look back. The game starts
 * in cursor mode (its menus first). */
static int g_look_mode;
static int g_look_slot = -1;
static float g_look_x, g_look_y;
/* the look finger's ground: the right half's middle, clear of the stick and
 * (as far as is known) the HUD's buttons. A finger that reaches its edge is
 * lifted and put down at the centre again, so the view keeps turning. */
#define LOOK_X0 460
#define LOOK_X1 660
#define LOOK_Y0 160
#define LOOK_Y1 320
#define LOOK_SPEED 420.0f /* pad pixels a second at full stick */

static void set_look_mode(int on, const char *why) {
  if (g_look_mode == on)
    return;
  g_look_mode = on;
  if (on && g_ptr_slot >= 0) {
    vt_up(g_ptr_slot);
    g_ptr_slot = -1;
  }
  if (!on && g_look_slot >= 0) {
    vt_up(g_look_slot);
    g_look_slot = -1;
  }
  g_ptr_seen = on ? 0 : armGetSystemTick();
  if (dcr_config()->log_input)
    debugPrintf("[input] right stick: %s (%s)\n", on ? "look" : "cursor", why);
}

/* the cursor shows in cursor mode, and while a tap is held */
static int pointer_visible(void) { return !g_look_mode || g_ptr_slot >= 0; }

static void pointer_move(float dt) {
  if (!g_ptr_init) {
    g_ptr_init = 1;
    g_ptr_x = REF_W / 2.0f, g_ptr_y = REF_H / 2.0f;
    g_ptr_seen = armGetSystemTick();
  }
  float sx = g_stick[1][0], sy = -g_stick[1][1]; /* the pad's y is up */
  if (!g_joy_on && fabsf(sx) < 0.2f && fabsf(sy) < 0.2f)
    sx = g_stick[0][0], sy = -g_stick[0][1];
  if (sqrtf(sx * sx + sy * sy) > 0.2f) {
    g_ptr_x += sx * PTR_SPEED * dt;
    g_ptr_y += sy * PTR_SPEED * dt;
    if (g_ptr_x < 0) g_ptr_x = 0;
    if (g_ptr_y < 0) g_ptr_y = 0;
    if (g_ptr_x > REF_W - 1) g_ptr_x = REF_W - 1;
    if (g_ptr_y > REF_H - 1) g_ptr_y = REF_H - 1;
    g_ptr_seen = armGetSystemTick();
  }
}

/* look mode: a finger dragged by the right stick */
static void look_move(float dt) {
  const float sx = g_stick[1][0], sy = -g_stick[1][1]; /* the pad's y is up */
  const int pushed = sqrtf(sx * sx + sy * sy) > 0.15f;
  if (!pushed) {
    if (g_look_slot >= 0) {
      vt_up(g_look_slot);
      g_look_slot = -1;
    }
    return;
  }
  if (g_look_slot < 0) {
    g_look_x = (LOOK_X0 + LOOK_X1) / 2.0f, g_look_y = (LOOK_Y0 + LOOK_Y1) / 2.0f;
    g_look_slot = vt_down((int)g_look_x, (int)g_look_y);
    return;
  }
  const float speed = LOOK_SPEED * (float)dcr_config()->look_speed / 5.0f;
  g_look_x += sx * speed * dt;
  g_look_y += (dcr_config()->invert_y ? -sy : sy) * speed * dt;
  if (g_look_x < LOOK_X0 || g_look_x > LOOK_X1 || g_look_y < LOOK_Y0 || g_look_y > LOOK_Y1) {
    vt_up(g_look_slot); /* down again at the centre next frame */
    g_look_slot = -1;
    return;
  }
  vt_move(g_look_slot, (int)g_look_x, (int)g_look_y);
}

/* In cursor mode A taps with the cursor. */
static void pointer_click(void) {
  const u64 now = armGetSystemTick();
  const int click = (g_buttons & HidNpadButton_A) && !g_look_mode && !g_btn[BTN_A].slot;
  const int px = (int)g_ptr_x, py = (int)g_ptr_y;
  if (click && g_ptr_slot < 0) {
    g_ptr_seen = now;
    g_ptr_slot = vt_down(px, py);
  } else if (!click && g_ptr_slot >= 0) {
    g_ptr_seen = now;
    vt_up(g_ptr_slot);
    g_ptr_slot = -1;
  } else if (g_ptr_slot >= 0) {
    g_ptr_seen = now;
    vt_move(g_ptr_slot, px, py);
  }
}

/* An Android key, down then up (nativeSetOnKeyDown / Up) */
static void key_press(int code) {
  if (dcr_config()->log_input)
    debugPrintf("[input] key %d\n", code);
  if (g_n.KeyDown)
    g_n.KeyDown(ENV, g_cls_game, code);
  if (g_n.KeyUp)
    g_n.KeyUp(ENV, g_cls_game, code);
}

static void pad_poll(void) {
  if (!g_pad_ready)
    return;
  /* Every controller plays: their buttons together, each stick from the
   * controller pushing it furthest. The Joy-Cons are not always player 1
   * (another controller, or a remote tool's virtual one, may hold that slot). */
  u64 buttons = 0;
  float sticks[4] = {0, 0, 0, 0};
  g_pad_present = 0;
  for (int s = 0; s < RT_PAD_SLOTS; s++) {
    padUpdate(&g_pads[s]);
    if (!padIsConnected(&g_pads[s]))
      continue;
    g_pad_present = 1;
    float st[4] = {0, 0, 0, 0};
    buttons |= rt_pad_read(&g_pads[s], st);
    for (int k = 0; k < 4; k += 2)
      if (st[k] * st[k] + st[k + 1] * st[k + 1] > sticks[k] * sticks[k] + sticks[k + 1] * sticks[k + 1])
        sticks[k] = st[k], sticks[k + 1] = st[k + 1];
  }
  g_stick[0][0] = sticks[0], g_stick[0][1] = sticks[1];
  g_stick[1][0] = sticks[2], g_stick[1][1] = sticks[3];
  const u64 pressed = buttons & ~g_buttons;
  g_buttons = buttons;

  /* Minus and Plus with no HUD place: the phone's Back and Menu keys */
  if ((pressed & HidNpadButton_Minus) && !g_btn[BTN_MINUS].on)
    key_press(AK_BACK);
  if ((pressed & HidNpadButton_Plus) && !g_btn[BTN_PLUS].on)
    key_press(AK_MENU);

  /* the right stick's job: R3 switches; Minus / Plus bring the cursor, the
   * left stick the look */
  if (pressed & HidNpadButton_StickR)
    set_look_mode(!g_look_mode, "R3");
  else if (pressed & (HidNpadButton_Minus | HidNpadButton_Plus))
    set_look_mode(0, "Minus / Plus");
  else if (g_joy_on && sqrtf(g_stick[0][0] * g_stick[0][0] + g_stick[0][1] * g_stick[0][1]) > 0.5f)
    set_look_mode(1, "left stick");
  {
    static u64 last;
    const u64 now = armGetSystemTick();
    const float dt = last ? (float)armTicksToNs(now - last) / 1e9f : 0.0f;
    last = now;
    if (g_look_mode)
      look_move(dt);
    else
      pointer_move(dt);
  }

  /* the buttons: a finger held on the HUD's button while the pad's is held
   * (A and Y, the action buttons in the middle, only in look mode: in cursor
   * mode A taps at the cursor, and the middle of the pause menu is its exit) */
  for (int i = 0; i < NBTN; i++) {
    if (!g_btn[i].on)
      continue;
    if (i == BTN_Y)
      continue; /* a swipe, below */
    const int down = !!(buttons & k_btn_names[i].button) && (i != BTN_A || g_look_mode || g_btn[i].slot);
    if (down && g_btn[i].slot == 0) {
      const int sl = vt_down(g_btn[i].x, g_btn[i].y);
      g_btn[i].slot = sl < 0 ? 0 : sl + 1;
    } else if (!down && g_btn[i].slot > 0) {
      vt_up(g_btn[i].slot - 1);
      g_btn[i].slot = 0;
    }
  }

  /* Swipes: the weapons are changed by swiping the weapon icon (a tap
   * reloads), the special power by swiping its button left or right (a tap
   * uses it). Y swipes the weapon icon to the left, d-pad LEFT / RIGHT swipe
   * the special button (L's place). A press puts a finger down there and
   * slides it SWIPE_LEN pixels over SWIPE_FRAMES frames, then lets go: one
   * press, one step. Only in look mode, so they never land on a menu. */
  {
    enum { SWIPE_FRAMES = 8, SWIPE_LEN = 120 };
    static int swipe_slot = -1, swipe_frame, sx, sy, sdx;
    if (swipe_slot < 0 && g_look_mode) {
      int btn = -1, dx = 0;
      if (pressed & HidNpadButton_Y)
        btn = BTN_Y, dx = -SWIPE_LEN;
      else if (pressed & HidNpadButton_Left)
        btn = BTN_L, dx = -SWIPE_LEN / 2;
      else if (pressed & HidNpadButton_Right)
        btn = BTN_L, dx = SWIPE_LEN / 2;
      if (btn >= 0 && g_btn[btn].on) {
        sx = g_btn[btn].x, sy = g_btn[btn].y, sdx = dx;
        swipe_slot = vt_down(sx, sy);
        swipe_frame = 0;
      }
    } else if (swipe_slot >= 0 && !g_finger[swipe_slot].on) {
      swipe_slot = -1; /* let go by release_all_fingers */
    } else if (swipe_slot >= 0 && ++swipe_frame <= SWIPE_FRAMES) {
      vt_move(swipe_slot, sx + sdx * swipe_frame / SWIPE_FRAMES, sy);
    } else if (swipe_slot >= 0) {
      vt_up(swipe_slot);
      swipe_slot = -1;
    }
  }

  /* the left stick: a finger on the move stick, moved from its centre */
  if (g_joy_on) {
    const float lx = g_stick[0][0], ly = -g_stick[0][1];
    const int pushed = sqrtf(lx * lx + ly * ly) > 0.25f;
    const int tx = g_joy_x + (int)(lx * (float)g_joy_r), ty = g_joy_y + (int)(ly * (float)g_joy_r);
    /* A touch stick may only follow a finger that slides: one that jumps from
     * the centre to the edge can be lost. So the finger goes down on the
     * centre and slides at most JOY_STEP pixels a frame towards where the
     * stick points. */
    static float jx, jy;
    if (pushed && g_joy_slot < 0) {
      g_joy_slot = vt_down(g_joy_x, g_joy_y);
      jx = (float)g_joy_x, jy = (float)g_joy_y;
    } else if (pushed && g_joy_slot >= 0) {
      const float dx = (float)tx - jx, dy = (float)ty - jy, d = sqrtf(dx * dx + dy * dy);
      if (d > JOY_STEP)
        jx += dx * JOY_STEP / d, jy += dy * JOY_STEP / d;
      else
        jx = (float)tx, jy = (float)ty;
      vt_move(g_joy_slot, (int)lroundf(jx), (int)lroundf(jy));
    } else if (!pushed && g_joy_slot >= 0) {
      vt_up(g_joy_slot);
      g_joy_slot = -1;
    }
  }

  pointer_click();
}

static void release_all_fingers(void) {
  for (int k = 0; k < MAX_FINGERS; k++)
    if (g_finger[k].on) {
      send_touch(k, 0, g_finger[k].x, g_finger[k].y);
      g_finger[k].on = 0, g_finger[k].virt = 0;
    }
  for (int i = 0; i < NBTN; i++)
    g_btn[i].slot = 0;
  g_joy_slot = g_ptr_slot = g_look_slot = -1;
}

/* the cursor: an arrow over the engine's frame, drawn with a small OpenGL
 * ES 2 program of its own; the engine's state it touches is read first and
 * put back after */
static struct {
  void (*GetIntegerv)(unsigned, int *);
  void (*GetVertexAttribiv)(unsigned, unsigned, int *);
  void (*GetVertexAttribPointerv)(unsigned, unsigned, void **);
  unsigned char (*IsEnabled)(unsigned);
  void (*Enable)(unsigned);
  void (*Disable)(unsigned);
  void (*BlendFuncSeparate)(unsigned, unsigned, unsigned, unsigned);
  void (*BindBuffer)(unsigned, unsigned);
  void (*BindFramebuffer)(unsigned, unsigned);
  void (*UseProgram)(unsigned);
  void (*EnableVertexAttribArray)(unsigned);
  void (*DisableVertexAttribArray)(unsigned);
  void (*VertexAttribPointer)(unsigned, int, unsigned, unsigned char, int, const void *);
  void (*Uniform4f)(int, float, float, float, float);
  void (*Uniform2f)(int, float, float);
  void (*DrawArrays)(unsigned, int, int);
  void (*Viewport)(int, int, int, int);
  void (*ColorMask)(unsigned char, unsigned char, unsigned char, unsigned char);
  unsigned (*CreateShader)(unsigned);
  void (*ShaderSource)(unsigned, int, const char *const *, const int *);
  void (*CompileShader)(unsigned);
  unsigned (*CreateProgram)(void);
  void (*AttachShader)(unsigned, unsigned);
  void (*BindAttribLocation)(unsigned, unsigned, const char *);
  void (*LinkProgram)(unsigned);
  void (*GetProgramiv)(unsigned, unsigned, int *);
  int (*GetUniformLocation)(unsigned, const char *);
  unsigned prog;
  int u_color, u_scale;
  int ok;
} g_gl;

static void pointer_gl_init(void) {
  if (g_gl.ok)
    return;
#define L(n) g_gl.n = (void *)dcr_gl_lookup("gl" #n)
  L(GetIntegerv); L(GetVertexAttribiv); L(GetVertexAttribPointerv); L(IsEnabled); L(Enable); L(Disable);
  L(BlendFuncSeparate); L(BindBuffer); L(BindFramebuffer); L(UseProgram);
  L(EnableVertexAttribArray); L(DisableVertexAttribArray); L(VertexAttribPointer); L(Uniform4f); L(Uniform2f);
  L(DrawArrays); L(Viewport); L(ColorMask); L(CreateShader); L(ShaderSource); L(CompileShader); L(CreateProgram);
  L(AttachShader); L(BindAttribLocation); L(LinkProgram); L(GetProgramiv); L(GetUniformLocation);
#undef L
  const int have = g_gl.GetIntegerv && g_gl.GetVertexAttribiv && g_gl.GetVertexAttribPointerv && g_gl.IsEnabled &&
                   g_gl.Enable && g_gl.Disable && g_gl.BlendFuncSeparate && g_gl.BindBuffer && g_gl.BindFramebuffer &&
                   g_gl.UseProgram && g_gl.EnableVertexAttribArray && g_gl.DisableVertexAttribArray &&
                   g_gl.VertexAttribPointer && g_gl.Uniform4f && g_gl.Uniform2f && g_gl.DrawArrays && g_gl.Viewport &&
                   g_gl.ColorMask && g_gl.CreateShader && g_gl.ShaderSource && g_gl.CompileShader &&
                   g_gl.CreateProgram && g_gl.AttachShader && g_gl.BindAttribLocation && g_gl.LinkProgram &&
                   g_gl.GetProgramiv && g_gl.GetUniformLocation;
  g_gl.ok = -1;
  if (!have) {
    debugPrintf("[game] the pointer cursor cannot be drawn: a GL function is missing\n");
    return;
  }
  static const char *vs = "attribute vec2 p;\n"
                          "uniform vec2 sc;\n"
                          "void main() { gl_Position = vec4(p.x * sc.x - 1.0, 1.0 - p.y * sc.y, 0.0, 1.0); }\n";
  static const char *fs = "precision mediump float;\n"
                          "uniform vec4 col;\n"
                          "void main() { gl_FragColor = col; }\n";
  const unsigned v = g_gl.CreateShader(0x8B31), f = g_gl.CreateShader(0x8B30);
  g_gl.ShaderSource(v, 1, &vs, NULL);
  g_gl.CompileShader(v);
  g_gl.ShaderSource(f, 1, &fs, NULL);
  g_gl.CompileShader(f);
  g_gl.prog = g_gl.CreateProgram();
  g_gl.AttachShader(g_gl.prog, v);
  g_gl.AttachShader(g_gl.prog, f);
  g_gl.BindAttribLocation(g_gl.prog, 0, "p");
  g_gl.LinkProgram(g_gl.prog);
  int linked = 0;
  g_gl.GetProgramiv(g_gl.prog, 0x8B82 /*LINK_STATUS*/, &linked);
  if (!linked) {
    debugPrintf("[game] the pointer cursor's program did not link\n");
    return;
  }
  g_gl.u_color = g_gl.GetUniformLocation(g_gl.prog, "col");
  g_gl.u_scale = g_gl.GetUniformLocation(g_gl.prog, "sc");
  g_gl.ok = 1;
}

static void pointer_draw(void) {
  if (!g_pad_present || !pointer_visible())
    return;
  pointer_gl_init();
  if (g_gl.ok != 1)
    return;
  static const unsigned caps[] = {0x0B71 /*DEPTH_TEST*/, 0x0B90 /*STENCIL_TEST*/, 0x0B44 /*CULL_FACE*/,
                                  0x0BE2 /*BLEND*/, 0x0C11 /*SCISSOR_TEST*/};
  unsigned char cap_on[sizeof caps / sizeof caps[0]];
  int prog = 0, array_buf = 0, fbo = 0, vp[4] = {0, 0, 0, 0}, mask[4] = {1, 1, 1, 1};
  int bsrc = 1, bdst = 0, bsrca = 1, bdsta = 0;
  int a_on = 0, a_size = 4, a_type = 0x1406, a_norm = 0, a_stride = 0, a_buf = 0;
  void *a_ptr = NULL;
  g_gl.GetIntegerv(0x8B8D /*CURRENT_PROGRAM*/, &prog);
  g_gl.GetIntegerv(0x8894 /*ARRAY_BUFFER_BINDING*/, &array_buf);
  g_gl.GetIntegerv(0x8CA6 /*FRAMEBUFFER_BINDING*/, &fbo);
  g_gl.GetIntegerv(0x0BA2 /*VIEWPORT*/, vp);
  g_gl.GetIntegerv(0x0C23 /*COLOR_WRITEMASK*/, mask);
  g_gl.GetIntegerv(0x80C9 /*BLEND_SRC_RGB*/, &bsrc);
  g_gl.GetIntegerv(0x80C8 /*BLEND_DST_RGB*/, &bdst);
  g_gl.GetIntegerv(0x80CB /*BLEND_SRC_ALPHA*/, &bsrca);
  g_gl.GetIntegerv(0x80CA /*BLEND_DST_ALPHA*/, &bdsta);
  g_gl.GetVertexAttribiv(0, 0x8622 /*ENABLED*/, &a_on);
  g_gl.GetVertexAttribiv(0, 0x8623 /*SIZE*/, &a_size);
  g_gl.GetVertexAttribiv(0, 0x8625 /*TYPE*/, &a_type);
  g_gl.GetVertexAttribiv(0, 0x886A /*NORMALIZED*/, &a_norm);
  g_gl.GetVertexAttribiv(0, 0x8624 /*STRIDE*/, &a_stride);
  g_gl.GetVertexAttribiv(0, 0x889F /*BUFFER_BINDING*/, &a_buf);
  g_gl.GetVertexAttribPointerv(0, 0x8645 /*POINTER*/, &a_ptr);
  for (unsigned i = 0; i < sizeof caps / sizeof caps[0]; i++)
    cap_on[i] = g_gl.IsEnabled(caps[i]);

  for (unsigned i = 0; i < sizeof caps / sizeof caps[0]; i++)
    g_gl.Disable(caps[i]);
  g_gl.BindFramebuffer(0x8D40 /*FRAMEBUFFER*/, 0);
  g_gl.Viewport(0, 0, g_w, g_h);
  g_gl.ColorMask(1, 1, 1, 1);
  g_gl.Enable(0x0BE2 /*BLEND*/);
  g_gl.BlendFuncSeparate(0x0302 /*SRC_ALPHA*/, 0x0303 /*ONE_MINUS_SRC_ALPHA*/, 1, 0x0303);
  g_gl.UseProgram(g_gl.prog);
  g_gl.BindBuffer(0x8892 /*ARRAY_BUFFER*/, 0);
  g_gl.EnableVertexAttribArray(0);
  const float W = (float)N2_GAME_W, H = (float)N2_GAME_H;
  g_gl.Uniform2f(g_gl.u_scale, 2.0f / W, 2.0f / H);
  const float s = H / 720.0f * 1.3f * (g_ptr_slot >= 0 ? 0.85f : 1.0f);
  const float x = g_ptr_x * W / REF_W, y = g_ptr_y * H / REF_H;
  const float out[6] = {x, y, x, y + 32 * s, x + 22 * s, y + 23 * s};
  const float in[6] = {x + 2.5f * s, y + 6.5f * s, x + 2.5f * s, y + 25 * s, x + 17 * s, y + 21 * s};
  g_gl.Uniform4f(g_gl.u_color, 0.0f, 0.0f, 0.0f, 0.9f);
  g_gl.VertexAttribPointer(0, 2, 0x1406 /*FLOAT*/, 0, 0, out);
  g_gl.DrawArrays(0x0004 /*TRIANGLES*/, 0, 3);
  g_gl.Uniform4f(g_gl.u_color, 1.0f, 1.0f, 1.0f, 0.95f);
  g_gl.VertexAttribPointer(0, 2, 0x1406, 0, 0, in);
  g_gl.DrawArrays(0x0004, 0, 3);

  g_gl.BindBuffer(0x8892, (unsigned)a_buf);
  g_gl.VertexAttribPointer(0, a_size, (unsigned)a_type, (unsigned char)a_norm, a_stride, a_ptr);
  if (a_on)
    g_gl.EnableVertexAttribArray(0);
  else
    g_gl.DisableVertexAttribArray(0);
  g_gl.BindBuffer(0x8892, (unsigned)array_buf);
  g_gl.UseProgram((unsigned)prog);
  g_gl.BlendFuncSeparate((unsigned)bsrc, (unsigned)bdst, (unsigned)bsrca, (unsigned)bdsta);
  for (unsigned i = 0; i < sizeof caps / sizeof caps[0]; i++) {
    if (cap_on[i])
      g_gl.Enable(caps[i]);
    else
      g_gl.Disable(caps[i]);
  }
  g_gl.ColorMask((unsigned char)mask[0], (unsigned char)mask[1], (unsigned char)mask[2], (unsigned char)mask[3]);
  g_gl.BindFramebuffer(0x8D40, (unsigned)fbo);
  g_gl.Viewport(vp[0], vp[1], vp[2], vp[3]);
}

/* --------------------------------------------------------- lifecycle */
/* The runtime's applet lifecycle (rt_applet.c) calls these from the frame
 * loop's rt_applet_poll(). GLGame.onPause asks nativeCanInterrupt() and calls
 * nativeSafePause(); GameGLSurfaceView.onWindowFocusChanged sets the flags
 * GameRenderer.onDrawFrame turns into nativePause / nativeResume before its
 * next frame. */
void port_focus_lost(void) {
  n2_audio_pause(1); /* the movie's sound too */
  if (!g_engine_up)
    return;
  if (g_n.CanInterrupt)
    g_n.CanInterrupt(ENV, g_activity);
  if (g_n.ViewSafePause)
    g_n.ViewSafePause(ENV, g_cls_view);
  release_all_fingers();
  g_focus_lost = 1;
}

void port_focus_gained(void) {
  n2_audio_pause(0);
  if (g_engine_up)
    g_focus_back = 1;
}

/* HOME and sleep freeze the whole process; the runtime's clocks find each
 * freeze: what Android does around it, the focus lost then back. */
void port_process_frozen(unsigned count) {
  debugPrintf("[game] the process was held (HOME menu or sleep; freeze %u)\n", count);
  port_focus_lost();
  port_focus_gained();
}

/* GameRenderer.onDrawFrame's first lines */
static void focus_flags(void) {
  if (g_focus_lost) {
    g_focus_lost = 0;
    debugPrintf("[game] focus lost: nativePause()\n");
    if (g_n.ViewPause)
      g_n.ViewPause(ENV, g_cls_view);
  }
  if (g_focus_back) {
    g_focus_back = 0;
    debugPrintf("[game] focus back: nativeResume()\n");
    if (g_n.ViewResume)
      g_n.ViewResume(ENV, g_cls_view);
  }
}

/* ----------------------------------------------------------- keyboard */
/* GameRenderer.setKeyboard(1, text, max) showed the phone's keyboard over
 * the game; isKeyboardVisible() stays 1 until it is closed, getKeyboardText()
 * is what was typed and onKeyboardFinish() tells the library it is done. Here
 * the console's keyboard applet is shown after the frame that asked. */
static struct {
  int pending, visible, max;
  char text[256];
} g_kbd;

void n2_keyboard_request(const char *text, int max_len) {
  snprintf(g_kbd.text, sizeof g_kbd.text, "%s", text ? text : "");
  g_kbd.max = max_len > 0 && max_len < (int)sizeof g_kbd.text ? max_len : (int)sizeof g_kbd.text - 1;
  g_kbd.pending = g_kbd.visible = 1;
}
const char *n2_keyboard_text(void) { return g_kbd.text; }
int n2_keyboard_visible(void) { return g_kbd.visible; }

static void keyboard_show(void) {
  if (!g_kbd.pending)
    return;
  g_kbd.pending = 0;
  release_all_fingers();
  SwkbdConfig kbd;
  char out[256] = "";
  Result rc = swkbdCreate(&kbd, 0);
  if (R_SUCCEEDED(rc)) {
    swkbdConfigMakePresetDefault(&kbd);
    swkbdConfigSetInitialText(&kbd, g_kbd.text);
    swkbdConfigSetStringLenMax(&kbd, (u32)g_kbd.max);
    rc = swkbdShow(&kbd, out, sizeof out);
    swkbdClose(&kbd);
  }
  if (R_SUCCEEDED(rc))
    snprintf(g_kbd.text, sizeof g_kbd.text, "%s", out);
  debugPrintf("[game] keyboard: 0x%x, \"%s\"\n", (unsigned)rc, g_kbd.text);
  g_kbd.visible = 0;
  /* the buttons that closed it are not the game's */
  for (int s = 0; s < RT_PAD_SLOTS; s++)
    padUpdate(&g_pads[s]);
  if (g_n.RendererKeyboardFinish)
    g_n.RendererKeyboardFinish(ENV, g_cls_renderer);
}

/* GameRenderer.swapEGLBuffers(): the library shows a picture itself (its
 * loading screens) */
void n2_swap_buffers(void) {
  static int told;
  if (!told++)
    debugPrintf("[game] swapEGLBuffers() from the library\n");
  if (g_dpy && g_surf)
    b_eglSwapBuffers(g_dpy, g_surf);
}

/* ---------------------------------------------------------------- EGL */
static int choose_config(void *dpy, void **cfg) {
  /* the best first: RGB8 with 24-bit depth and stencil, then less */
  static const struct { int depth, stencil; } tries[] = {{24, 8}, {16, 8}, {24, 0}, {16, 0}, {0, 0}};
  for (unsigned t = 0; t < sizeof tries / sizeof tries[0]; t++) {
    const fEGLint attrs[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RED_SIZE, 8,
                             EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_DEPTH_SIZE, tries[t].depth,
                             EGL_STENCIL_SIZE, tries[t].stencil, EGL_NONE};
    fEGLint n = 0;
    if (b_eglChooseConfig(dpy, attrs, cfg, 1, &n) && n >= 1) {
      debugPrintf("[game] EGL config: RGB8, depth %d, stencil %d\n", tries[t].depth, tries[t].stencil);
      return 0;
    }
  }
  return -1;
}

/* The game draws with shaders (glitch's CProgrammableGLDriver): an OpenGL
 * ES 2 context, as large as the phone screen the game is told it has (the
 * Switch scales it to the TV or the handheld screen). */
static void egl_up(void) {
  g_game_w = dcr_config()->game_w, g_game_h = dcr_config()->game_h;
  dcr_window_set_size(N2_GAME_W, N2_GAME_H); /* before the window surface */
  dcr_window_size(&g_w, &g_h);
  n2_gl_set_window(g_w, g_h);
  g_dpy = b_eglGetDisplay(NULL);
  fEGLint maj = 0, min = 0;
  if (!g_dpy || !b_eglInitialize(g_dpy, &maj, &min))
    fatal_error("The graphics driver did not start (eglInitialize 0x%x).", (unsigned)b_eglGetError());
  unsigned (*bind_api)(unsigned) = (unsigned (*)(unsigned))dcr_gl_lookup("eglBindAPI");
  if (bind_api)
    bind_api(EGL_OPENGL_ES_API);
  void *cfg = NULL;
  if (choose_config(g_dpy, &cfg))
    fatal_error("No OpenGL ES 2 window configuration (0x%x).", (unsigned)b_eglGetError());
  const fEGLint ctx_attrs[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
  g_ctx = b_eglCreateContext(g_dpy, cfg, NULL, ctx_attrs);
  g_surf = b_eglCreateWindowSurface(g_dpy, cfg, nwindowGetDefault(), NULL);
  if (!g_surf || !g_ctx || !b_eglMakeCurrent(g_dpy, g_surf, g_surf, g_ctx))
    fatal_error("Could not create the OpenGL ES 2 context (surface %p, context %p, 0x%x).", g_surf, g_ctx,
                (unsigned)b_eglGetError());
  /* the Java drew as fast as the phone went: 60 at most here; 30 is every
   * second vsync */
  b_eglSwapInterval(g_dpy, dcr_config()->fps60 ? 1 : 2);
  debugPrintf("[game] EGL %d.%d: OpenGL ES 2 on the window, %dx%d, %s fps\n", (int)maj, (int)min, g_w, g_h,
              dcr_config()->fps60 ? "60" : "30");
}

static void egl_down(void) {
  if (!g_dpy)
    return;
  b_eglMakeCurrent(g_dpy, NULL, NULL, NULL);
  if (g_ctx)
    b_eglDestroyContext(g_dpy, g_ctx);
  if (g_surf)
    b_eglDestroySurface(g_dpy, g_surf);
  b_eglTerminate(g_dpy);
  g_dpy = g_surf = g_ctx = NULL;
}

/* ---------------------------------------------------------------- report */
static void report(void) {
  static u64 last_tick;
  static unsigned long last_frames;
  const u64 tick = armGetSystemTick();
  const unsigned long frames = (unsigned long)dcr_gl_frames();
  const double fps = last_tick ? (double)(frames - last_frames) * 1e9 / (double)armTicksToNs(tick - last_tick) : 0.0;
  last_tick = tick;
  last_frames = frames;
  char rate[24] = "";
  if (fps > 0.0)
    snprintf(rate, sizeof rate, " (%.1f fps)", fps);
  debugPrintf("[game] %lu frames%s, %d Java objects\n", frames, rate, jni_live_objects());
  dcr_boost_report();
  n2_gl_report();
  n2_gltrace_report();
}

/* ------------------------------------------------------- the movie */
/* GameRenderer.onSurfaceCreated starts MyVideoView with GLVideo.mp4 once the
 * engine is up; onDrawFrame draws nothing until it is over
 * (MyVideoView.isVideoCompleted). Played by n2_video.c on this thread. A
 * button or a new touch skips it; the HOME menu holds it where it is. */
static void play_intro(void) {
  if (!dcr_config()->intro_video) {
    debugPrintf("[game] intro movie off\n");
    return;
  }
  n2_video_request(N2_INTRO_MOVIE);
  if (!n2_video_pending() || !n2_video_begin())
    return;
  s32 touching = 0;
  HidTouchScreenState st;
  memset(&st, 0, sizeof st);
  if (hidGetTouchScreenStates(&st, 1))
    touching = st.count;
  b_eglSwapInterval(g_dpy, 1);
  while (n2_video_active() && !n2_quit_requested() && !rt_exit_requested() && appletMainLoop()) {
    rt_applet_poll();
    if (!rt_focused()) {
      /* HOME / sleep: the movie holds (its clock leaves this time out) */
      svcSleepThread(20000000ll);
      continue;
    }
    u64 down = 0;
    for (int s = 0; s < RT_PAD_SLOTS; s++) {
      padUpdate(&g_pads[s]);
      down |= padGetButtonsDown(&g_pads[s]);
    }
    if (down)
      n2_video_skip();
    memset(&st, 0, sizeof st);
    if (hidGetTouchScreenStates(&st, 1)) {
      if (st.count > touching)
        n2_video_skip();
      touching = st.count;
    }
    n2_video_draw();
    b_eglSwapBuffers(g_dpy, g_surf);
  }
  n2_video_end();
  b_eglSwapInterval(g_dpy, dcr_config()->fps60 ? 1 : 2);
  g_focus_lost = g_focus_back = 0; /* the focus the movie took is not the game's */
  /* the buttons that skipped it are not the game's */
  for (int s = 0; s < RT_PAD_SLOTS; s++)
    padUpdate(&g_pads[s]);
  debugPrintf("[game] intro movie over\n");
}

/* ----------------------------------------------------------------- run */
int n2_game_run(void) {
  egl_up();
  n2_java_init();

  /* a pad, handheld Joy-Cons included, and the touch screen */
  rt_pad_setup(8, 1);
  for (int s = 0; s < RT_PAD_SLOTS; s++)
    rt_pad_slot(&g_pads[s], s);
  g_pad_ready = 1;
  touch_init();
  buttons_load();

  {
    char real[DCR_PATH_MAX], probe[DCR_PATH_MAX + 32];
    snprintf(probe, sizeof probe, "%s/levels.gla", dcr_translate_path(N2_DATA_DIR, real, sizeof real));
    struct stat sb;
    if (stat(probe, &sb) != 0)
      debugPrintf("[game] WARNING: no game data at %s -- copy the phone's /sdcard/gameloft/games/GloftN2HP"
                  " folder to %s/gameloft/games/GloftN2HP\n",
                  real, dcr_game_root());
    else
      debugPrintf("[game] game data: %s\n", real);
  }

  /* the classes the natives belong to: the static natives get them as "this" */
  g_cls_renderer = jni_class(N2_CLS_RENDERER)->obj;
  g_cls_game = jni_class(N2_CLS_GAME)->obj;
  g_cls_media = jni_class(N2_CLS_MEDIA)->obj;
  g_cls_view = jni_class(N2_CLS_VIEW)->obj;
  g_cls_res = jni_class(N2_CLS_RES)->obj;
  g_cls_device = jni_class(N2_CLS_DEVICE)->obj;
  g_renderer = jni_new(N2_CLS_RENDERER);
  g_activity = jni_singleton(N2_CLS_GAME);

  /* System.loadLibrary's JNI_OnLoad (the VM, for the library's threads) */
  n2_call_jni_onload();

  /* ---- GLGame.onCreate: GLUtils.Device.init() ---- */
  debugPrintf("[game] GLUtils.Device.nativeInit()\n");
  log_flush_ring();
  if (g_n.DeviceInit)
    g_n.DeviceInit(ENV, g_cls_device);

  /* ---- GameRenderer.onSurfaceCreated ---- */
  debugPrintf("[game] GLResLoader.nativeInit()\n");
  log_flush_ring();
  if (g_n.ResInit)
    g_n.ResInit(ENV, g_cls_res);
  /* GLMediaPlayer.init(): the sound counts, then nativeInit() */
  {
    const jint total = g_n.MediaTotalSounds ? g_n.MediaTotalSounds(ENV, g_cls_media) : 0;
    const jint same = g_n.MediaTotalSoundsOfSameInstance ? g_n.MediaTotalSoundsOfSameInstance(ENV, g_cls_media) : 0;
    debugPrintf("[game] GLMediaPlayer: %d sounds, %d of the same instance\n", (int)total, (int)same);
    if (g_n.MediaInit)
      g_n.MediaInit(ENV, g_cls_media);
  }
  debugPrintf("[game] GLGame.nativeInit()\n");
  log_flush_ring();
  g_n.GameInit(ENV, g_cls_game);
  const int lang = n2_language();
  debugPrintf("[game] GameRenderer.nativeInit(%d, %d, language %d)\n", N2_GAME_W, N2_GAME_H, lang);
  log_flush_ring();
  g_n.RendererInit(ENV, g_cls_renderer, N2_GAME_W, N2_GAME_H, lang);
  /* ---- GameRenderer.onSurfaceChanged ---- */
  debugPrintf("[game] GameRenderer.nativeResize(%d, %d)\n", N2_GAME_W, N2_GAME_H);
  if (g_n.RendererResize)
    g_n.RendererResize(ENV, g_cls_renderer, N2_GAME_W, N2_GAME_H);
  g_engine_up = 1;
  debugPrintf("[game] the engine is up (window %dx%d)\n", g_w, g_h);
  log_flush_ring();

  play_intro();

  dcr_watchdog_start();

  u64 last_report = armGetSystemTick();
  int first = 1;
  unsigned long quiet_at = 0;
  while (!n2_quit_requested() && !rt_exit_requested() && appletMainLoop()) {
    rt_applet_poll(); /* focus, freezes: port_focus_lost/gained, port_process_frozen */
    if (!rt_focused()) {
      svcSleepThread(50000000ll);
      continue;
    }
    pad_poll();
    touch_echo();
    touch_poll();
    /* ---- GameRenderer.onDrawFrame ---- */
    focus_flags();
    g_n.RendererRender(ENV, g_cls_renderer);
    pointer_draw();
    b_eglSwapBuffers(g_dpy, g_surf);
    keyboard_show();

    const unsigned long frames = (unsigned long)dcr_gl_frames();
    if (first) {
      first = 0;
      dcr_boost_launch_end();
      debugPrintf("[game] first frame presented\n");
      quiet_at = frames + 180;
    }
    /* From ~6 s after the first picture the log goes to a RAM ring (util.c),
     * written out every 10 s and by the watchdog. */
    if (quiet_at && frames >= quiet_at) {
      quiet_at = 0;
      log_set_quiet(1);
    }
    const u64 now = armGetSystemTick();
    if (armTicksToNs(now - last_report) >= 10000000000ull) {
      last_report = now;
      report();
      log_flush_ring();
    }
  }

  /* ---- onPause, onDestroy ---- */
  debugPrintf("[game] leaving (%s)\n", n2_quit_requested() ? "the game quit" : "closed from the system");
  log_set_quiet(0);
  rt_applet_stop();
  if (g_n.RendererDestroy)
    g_n.RendererDestroy(ENV, g_renderer);
  n2_audio_shutdown();
  egl_down();
  debugPrintf("[game] closed\n");
  log_flush_ring();
  return 0;
}
