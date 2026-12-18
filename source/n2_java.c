/* n2_java.c -- the Java side of N.O.V.A. 2, as the library sees it.
 *
 * Gameloft's Java (GLGame, GameRenderer, the installer with its licence check,
 * GloftDRM, the stores, GLive, the promotion pages, the repack's signature
 * hook) does not run here: n2_game.c does what the activity and the renderer
 * did. What the LIBRARY calls back through JNI is small, all of it static
 * methods it looks up by name (the names and signatures are strings in it),
 * plus android.media.AudioTrack, which its sound engine (vox) writes its mix
 * to:
 *
 *   GLGame           the version, the texture set, the DRM and cheat
 *                    switches, the network questions, the stores, the
 *                    browser, GLive and trophies, Exit
 *   GameRenderer     swapEGLBuffers (a picture while the library loads), the
 *                    on-screen keyboard (the pilot's name)
 *   GLMediaPlayer    a SoundPool / MediaPlayer half this build leaves to vox
 *   GLResLoader      the APK's res/raw files (n2_main.c copies them out)
 *   GLUtils.Device   the phone's identity, for the online parts: harmless
 *                    fixed strings
 *   AudioTrack       16-bit PCM out: n2_audio.c
 *
 * The answers are those of the full game on a phone with no network and no
 * store. Anything else the library asks for is answered with 0 / "" / an
 * empty array and logged once as unhandled (jni_core.c): that list is the
 * to-do list. MIT.
 */
#include <dirent.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <switch.h>

#include "config.h"
#include "dcr_config.h"
#include "dcr_path.h"
#include "dcr_setup.h"
#include "jni.h"
#include "n2.h"
#include "rt_applet.h"
#include "util.h"

#define H(fn) static jvalue fn(JObj *self, const jvalue *a, const JMethod *m)

static int g_quit;

int n2_quit_requested(void) { return g_quit; }

/* GLGame.getLanguage(ISO-3 language, ISO-3 country): its table GLGame.l is
 * eng 1, fra 2, deu 3, spa 4, ita 5, jpn 6, por (BRA) 7, zho (CHN) 8; anything
 * else is English. */
int n2_language(void) {
  static const int k_game[] = {1, 2, 3, 5, 4, 6, 7, 8}; /* in n2_language_codes[]'s order */
  const int i = dcr_config()->language;
  return i >= 0 && i < (int)(sizeof k_game / sizeof k_game[0]) ? k_game[i] : 1;
}

static JObj *bytes_of(const void *p, size_t n) {
  JObj *arr = jni_array('B', (jsize)n);
  if (arr && n)
    memcpy(arr->a.data, p, n);
  return arr;
}
static JObj *bytes_str(const char *s) { return bytes_of(s, strlen(s)); }

/* A method nobody wrote a handler for: the type's empty value. A String or
 * byte[] the library copies from must not be null (a phone always had one). */
H(h_default) {
  (void)self, (void)a;
  if (m->ret == 'L' && strstr(m->sig, ")Ljava/lang/String;"))
    return jv_l(jni_str(""));
  if (m->ret == '[' && strstr(m->sig, ")[B"))
    return jv_l(jni_array('B', 0));
  return jv_none();
}

/* GLGame.Exit(): finish() -- the game's own quit */
H(h_exit) {
  (void)self, (void)a;
  debugPrintf("[java] %s(): closing the game\n", m->name);
  g_quit = 1;
  return jv_none();
}

H(h_one) { return jv_i(1); }

/* GLGame.getVersion(): the APK's versionName */
H(h_version) { return jv_l(bytes_str("1.0.5")); }

/* GLGame.getTextureCompression(): what GameRenderer.onSurfaceCreated found in
 * GL_EXTENSIONS. The player's data is the set the installer fetched for an
 * Adreno phone (AMD ATC), so "atc"; n2_gl.c makes those textures something
 * the Switch's driver takes. */
H(h_texcomp) {
  static int told;
  if (!told++)
    debugPrintf("[java] getTextureCompression(): atc\n");
  return jv_l(bytes_str("atc"));
}

H(h_hostname) { return jv_l(bytes_str("localhost")); }

H(h_browser) {
  (void)self;
  debugPrintf("[java] %s(%s): no browser here\n", m->name, a[0].l ? jni_utf(a[0].l) : "?");
  return jv_none();
}

/* GLGame.da(): the activity itself */
H(h_activity) {
  (void)self, (void)a, (void)m;
  return jv_l(jni_singleton(N2_CLS_GAME));
}

/* GLGame.db() / dc(): the device's id for the licence's server (only on the
 * DRM path, which isUseNativeDRM() = 0 leaves out) */
H(h_devid_bytes) { return jv_l(bytes_str("000000000000000")); }

/* ------------------------------------------------------------ GameRenderer */
H(h_swap) {
  (void)self, (void)a, (void)m;
  n2_swap_buffers();
  return jv_none();
}

/* setKeyboard(show, text, max length) */
H(h_set_keyboard) {
  (void)self, (void)m;
  const char *text = a[1].l ? jni_utf(a[1].l) : "";
  debugPrintf("[java] setKeyboard(%d, \"%s\", %d)\n", (int)a[0].i, text, (int)a[2].i);
  if (a[0].i)
    n2_keyboard_request(text, a[2].i);
  return jv_none();
}
H(h_keyboard_text) { return jv_l(bytes_str(n2_keyboard_text())); }
H(h_keyboard_visible) { return jv_i(n2_keyboard_visible()); }

/* ------------------------------------------------------------ GLResLoader */
/* The APK's res/raw files, by name or by resource id. They were copied to
 * <game folder>/res_raw (n2_main.c); a raw resource's id is 0x7f04xxxx with
 * the files in name order, as aapt numbered them. */
static uint8_t *res_read(const char *file, size_t *len) {
  char rel[300], path[400];
  snprintf(rel, sizeof rel, N2_RES_DIR "/%s", file);
  rt_root_path(path, sizeof path, rel);
  return rt_read_whole(path, len);
}

/* the file with this base name (extension and case ignored) */
static int res_find_name(const char *want, char *out, size_t cap) {
  const char *slash = strrchr(want, '/');
  const char *base = slash ? slash + 1 : want;
  const char *dot = strchr(base, '.');
  const size_t bl = dot ? (size_t)(dot - base) : strlen(base);
  char dir[300];
  rt_root_path(dir, sizeof dir, N2_RES_DIR);
  DIR *d = opendir(dir);
  if (!d)
    return 0;
  struct dirent *e;
  int found = 0;
  while (!found && (e = readdir(d))) {
    const char *edot = strchr(e->d_name, '.');
    const size_t el = edot ? (size_t)(edot - e->d_name) : strlen(e->d_name);
    if (el == bl && !strncasecmp(e->d_name, base, bl)) {
      snprintf(out, cap, "%s", e->d_name);
      found = 1;
    }
  }
  closedir(d);
  return found;
}

static int cmp_str(const void *x, const void *y) { return strcmp(*(char *const *)x, *(char *const *)y); }

static int res_find_id(int id, char *out, size_t cap) {
  if ((id & 0xffff0000) != 0x7f040000)
    return 0;
  char dir[300];
  rt_root_path(dir, sizeof dir, N2_RES_DIR);
  DIR *d = opendir(dir);
  if (!d)
    return 0;
  char *names[64];
  int n = 0;
  struct dirent *e;
  while (n < 64 && (e = readdir(d)))
    if (e->d_name[0] != '.')
      names[n++] = strdup(e->d_name);
  closedir(d);
  qsort(names, (size_t)n, sizeof names[0], cmp_str);
  const int i = id & 0xffff;
  const int ok = i < n;
  if (ok)
    snprintf(out, cap, "%s", names[i]);
  for (int k = 0; k < n; k++)
    free(names[k]);
  return ok;
}

static JObj *res_bytes(const char *file, long off, long len) {
  size_t n = 0;
  uint8_t *buf = res_read(file, &n);
  if (!buf)
    return NULL;
  if (off < 0 || (size_t)off > n)
    off = (long)n;
  if (len < 0 || (size_t)(off + len) > n)
    len = (long)n - off;
  JObj *arr = bytes_of(buf + off, (size_t)len);
  free(buf);
  return arr;
}

static void res_log(const JMethod *m, const char *what, const char *file) {
  if (dcr_config()->log_files || !file)
    debugPrintf("[java] GLResLoader.%s(%s): %s\n", m->name, what, file ? file : "not in the APK's res/raw");
}

H(h_res_full) {
  (void)self;
  char file[256];
  int ok;
  char what[32];
  if (strstr(m->sig, "(I)")) {
    snprintf(what, sizeof what, "0x%x", (unsigned)a[0].i);
    ok = res_find_id(a[0].i, file, sizeof file);
    res_log(m, what, ok ? file : NULL);
  } else {
    ok = res_find_name(jni_utf(a[0].l), file, sizeof file);
    res_log(m, jni_utf(a[0].l), ok ? file : NULL);
  }
  return jv_l(ok ? res_bytes(file, 0, -1) : NULL);
}
H(h_res_bytes) {
  (void)self;
  char file[256];
  const int ok = res_find_name(jni_utf(a[0].l), file, sizeof file);
  res_log(m, jni_utf(a[0].l), ok ? file : NULL);
  return jv_l(ok ? res_bytes(file, a[1].i, a[2].i) : NULL);
}
H(h_res_len) {
  (void)self;
  char file[256];
  const int ok = res_find_name(jni_utf(a[0].l), file, sizeof file);
  res_log(m, jni_utf(a[0].l), ok ? file : NULL);
  char rel[300], path[400];
  snprintf(rel, sizeof rel, N2_RES_DIR "/%s", file);
  rt_root_path(path, sizeof path, rel);
  return jv_i(ok ? (jint)rt_file_size(path) : -1);
}
/* getSoundRaw(i) / getResourceLengthSoundRaw(i): res/raw/raw_<iii>.ogg */
H(h_sound_raw) {
  (void)self;
  char file[64], what[16];
  snprintf(file, sizeof file, "raw_%03d.ogg", (int)a[0].i);
  snprintf(what, sizeof what, "%d", (int)a[0].i);
  JObj *arr = res_bytes(file, 0, -1);
  res_log(m, what, arr ? file : NULL);
  return jv_l(arr);
}
H(h_sound_raw_len) {
  (void)self, (void)m;
  char file[64], rel[300], path[400];
  snprintf(file, sizeof file, "raw_%03d.ogg", (int)a[0].i);
  snprintf(rel, sizeof rel, N2_RES_DIR "/%s", file);
  rt_root_path(path, sizeof path, rel);
  return jv_i((jint)rt_file_size(path));
}

/* ------------------------------------------------------------ GLUtils.Device */
H(h_dev_imei) { return jv_l(jni_str("000000000000000")); }
H(h_dev_model) { return jv_l(jni_str("GT-I9100")); }
H(h_dev_maker) { return jv_l(jni_str("samsung")); }
H(h_dev_locale) { return jv_l(jni_str("en_US")); }
H(h_dev_country) { return jv_l(jni_str("us")); }
H(h_dev_ua) { return jv_l(jni_str("Mozilla/5.0 (Linux; U; Android 2.3.3; en-us; GT-I9100 Build/GINGERBREAD)")); }
H(h_dev_version) { return jv_l(jni_str("1.0.5")); }

/* ------------------------------------------------------------ AudioTrack */
/* new AudioTrack(streamType, sampleRate, channelConfig, audioFormat,
 * bufferSizeInBytes, mode): channelConfig 2 / 4 mono, 3 / 12 stereo;
 * audioFormat 2 PCM 16-bit, 3 PCM 8-bit. The handle is kept in v[0]. */
static void track_finalize(JObj *self) {
  if (self->v[1])
    n2_track_close((int)self->v[0]);
  self->v[1] = 0;
}
H(h_at_init) {
  (void)m;
  const int rate = a[1].i, chcfg = a[2].i, fmt = a[3].i;
  const int ch = (chcfg == 3 || chcfg == 12) ? 2 : 1;
  const int bits = fmt == 3 ? 8 : 16;
  const int h = n2_track_open(rate, ch, bits);
  debugPrintf("[java] new AudioTrack(stream %d, %d Hz, config %d -> %d ch, format %d, buffer %d, mode %d) -> %d\n",
              (int)a[0].i, rate, chcfg, ch, fmt, (int)a[4].i, (int)a[5].i, h);
  self->v[0] = h;
  self->v[1] = h >= 0;
  self->finalize = track_finalize;
  return jv_none();
}
/* getMinBufferSize(rate, channels, format): about 40 ms of sound */
H(h_at_minbuf) {
  (void)self, (void)m;
  const int rate = a[0].i > 0 ? a[0].i : 22050;
  const int ch = (a[1].i == 3 || a[1].i == 12) ? 2 : 1;
  int n = rate / 25 * ch * 2;
  n = (n + 255) & ~255;
  return jv_i(n);
}
H(h_at_play) {
  if (self && self->v[1])
    n2_track_play((int)self->v[0], 1);
  return jv_none();
}
H(h_at_pause) {
  if (self && self->v[1])
    n2_track_play((int)self->v[0], 0);
  return jv_none();
}
H(h_at_stop) {
  if (self && self->v[1]) {
    n2_track_play((int)self->v[0], 0);
    n2_track_flush((int)self->v[0]);
  }
  return jv_none();
}
H(h_at_flush) {
  if (self && self->v[1])
    n2_track_flush((int)self->v[0]);
  return jv_none();
}
H(h_at_release) {
  if (self)
    track_finalize(self);
  return jv_none();
}
/* write(byte[] data, int offset, int size): blocks until it is queued */
H(h_at_write) {
  (void)m;
  JObj *arr = a[0].l;
  if (!self || !self->v[1] || !arr || arr->kind != JK_ARRAY)
    return jv_i(-3); /* ERROR_INVALID_OPERATION */
  int off = a[1].i, n = a[2].i;
  if (off < 0 || n < 0 || off + n > arr->a.len)
    return jv_i(-2); /* ERROR_BAD_VALUE */
  return jv_i(n2_track_write((int)self->v[0], (const uint8_t *)arr->a.data + off, n));
}
H(h_at_state) { return jv_i(3); } /* PLAYSTATE_PLAYING / STATE_INITIALIZED */

#define GA N2_CLS_GAME
#define GR N2_CLS_RENDERER
#define MP N2_CLS_MEDIA
#define RL N2_CLS_RES
#define DV N2_CLS_DEVICE
#define AT N2_CLS_AUDIOTRACK
#define SU N2_PKG "GLUtils/SUtils"

const JMethodDef jni_method_defs[] = {
    {GA, "Exit", NULL, h_exit},
    {GA, "sendAppToBackground", NULL, jni_h_void}, /* moveTaskToBack: the HOME button does that here */
    {GA, "isDemo", NULL, jni_h_false},
    {GA, "isCheatEnable", NULL, jni_h_zero},
    {GA, "isUseNativeDRM", NULL, jni_h_zero}, /* the APK's own answer: the licence check stays off */
    {GA, "IsWifiEnabled", NULL, jni_h_zero},
    {GA, "IsNetworkTypeValid", NULL, jni_h_zero},
    {GA, "getWifiIP", NULL, jni_h_zero},
    {GA, "getHostName", NULL, h_hostname},
    {GA, "getVersion", NULL, h_version},
    {GA, "getTextureCompression", NULL, h_texcomp},
    {GA, "OpenBrowser", NULL, h_browser},
    {GA, "OpenGLive", NULL, jni_h_void},
    {GA, "OpenIGP", NULL, jni_h_void},
    {GA, "launchGLLive", NULL, jni_h_void},
    {GA, "launchIGP", NULL, jni_h_void},
    {GA, "launchGetGames", NULL, jni_h_void},
    {GA, "NotifyTrophy", NULL, jni_h_void},
    {GA, "initialize_Trophy", NULL, jni_h_void},
    {GA, "da", NULL, h_activity},
    {GA, "db", NULL, h_devid_bytes},
    {GA, "dc", NULL, h_devid_bytes},
    {GA, NULL, NULL, h_default},

    {GR, "swapEGLBuffers", NULL, h_swap},
    {GR, "setKeyboard", NULL, h_set_keyboard},
    {GR, "getKeyboardText", NULL, h_keyboard_text},
    {GR, "isKeyboardVisible", NULL, h_keyboard_visible},
    {GR, NULL, NULL, h_default},

    /* vox plays the sound; the Java player's half answers "nothing loaded,
     * nothing playing" */
    {MP, "isMusicLoaded", NULL, jni_h_zero},
    {MP, "isMediaPlaying", NULL, jni_h_false},
    {MP, "isEmitterPlaying", NULL, jni_h_false},
    {MP, "isFinishBackground", NULL, jni_h_true},
    {MP, "playMusic", NULL, jni_h_minus1},
    {MP, NULL, NULL, h_default},

    {RL, "getResourceFull", NULL, h_res_full},
    {RL, "getResourceBytes", NULL, h_res_bytes},
    {RL, "getResourceLength", NULL, h_res_len},
    {RL, "getSoundRaw", NULL, h_sound_raw},
    {RL, "getResourceLengthSoundRaw", NULL, h_sound_raw_len},
    {RL, NULL, NULL, h_default},

    {DV, "getIMEI", NULL, h_dev_imei},
    {DV, "getDeviceId", NULL, h_dev_imei},
    {DV, "getPhoneModel", NULL, h_dev_model},
    {DV, "getDevice", NULL, h_dev_model},
    {DV, "getLocale", NULL, h_dev_locale},
    {DV, "getNetworkCountryIso", NULL, h_dev_country},
    {DV, "getSimCountryIso", NULL, h_dev_country},
    {DV, "getUserAgent", NULL, h_dev_ua},
    {DV, "IsConnectionReady", NULL, jni_h_false},
    {DV, "IsWifiEnable", NULL, jni_h_false},
    {DV, "getGameVersion", NULL, h_dev_version},
    {DV, NULL, NULL, h_default},

    {SU, "getPhoneManufacture", NULL, h_dev_maker},
    {SU, "getPhoneDevice", NULL, h_dev_model},
    {SU, NULL, NULL, h_default},

    {AT, "<init>", NULL, h_at_init},
    {AT, "getMinBufferSize", NULL, h_at_minbuf},
    {AT, "play", NULL, h_at_play},
    {AT, "pause", NULL, h_at_pause},
    {AT, "stop", NULL, h_at_stop},
    {AT, "flush", NULL, h_at_flush},
    {AT, "release", NULL, h_at_release},
    {AT, "write", NULL, h_at_write},
    {AT, "getPlayState", NULL, h_at_state},
    {AT, "getState", NULL, h_one},
    {AT, NULL, NULL, jni_h_zero},

    {NULL, NULL, NULL, NULL},
};

const JFieldDef jni_field_defs[] = {
    {NULL, NULL, NULL, 0, NULL},
};

const char *const jni_class_supers[][2] = {
    {N2_CLS_GAME, "android/app/Activity"},
    {NULL, NULL},
};

/* The game's own dex has no optional classes the library probes for. */
const char *const jni_missing_classes[] = {
    NULL,
};

void n2_java_init(void) {
  jni_init();
  debugPrintf("[java] JNI up\n");
}
