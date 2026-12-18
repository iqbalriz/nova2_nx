/* n2.h -- the N.O.V.A. 2 side of the port: the pieces that stand in for the
 * game's Java (the activity, its GLSurfaceView renderer, the sound output),
 * talking to each other. MIT. */
#ifndef N2_H
#define N2_H
#include <stddef.h>
#include <stdint.h>

#include "jni.h"

/* ------------------------------------------------------------ the library */
/* The natives libnova2.so exports, (env, class or object, args...). NULL when
 * the library lacks one. Signatures from the APK's classes.dex; what the
 * arguments mean, from the Java that calls them. n2_loader.c fills this in.
 * The library is softfp: float arguments travel in core registers, as the
 * runtime's own code passes them (-mfloat-abi=softfp). */
typedef struct {
  /* GameRenderer */
  void (*RendererInit)(void *env, void *cls, jint w, jint h, jint lang); /* Display w, h; GLGame.a */
  void (*RendererResize)(void *env, void *cls, jint w, jint h);
  void (*RendererRender)(void *env, void *cls);
  void (*RendererDestroy)(void *env, void *self); /* an instance method */
  void (*RendererKeyboardFinish)(void *env, void *cls);
  /* GameGLSurfaceView: the focus (onWindowFocusChanged, done before the next
   * frame) and the activity's onPause */
  void (*ViewPause)(void *env, void *cls);
  void (*ViewResume)(void *env, void *cls);
  void (*ViewSafePause)(void *env, void *cls);
  /* GLGame (the activity): touches are x, y in the view's pixels and the
   * MotionEvent's pointer id */
  void (*GameInit)(void *env, void *cls);
  void (*TouchPressed)(void *env, void *cls, jint x, jint y, jint id);
  void (*TouchMoved)(void *env, void *cls, jint x, jint y, jint id);
  void (*TouchReleased)(void *env, void *cls, jint x, jint y, jint id);
  void (*KeyDown)(void *env, void *cls, jint code);
  void (*KeyUp)(void *env, void *cls, jint code);
  void (*Accelerometer)(void *env, void *self, float x, float y, float z); /* instance */
  jint (*CanInterrupt)(void *env, void *self);                            /* instance */
  /* GLMediaPlayer */
  void (*MediaInit)(void *env, void *cls);
  jint (*MediaTotalSounds)(void *env, void *cls);
  jint (*MediaTotalSoundsOfSameInstance)(void *env, void *cls);
  /* GLResLoader, GLUtils.Device */
  void (*ResInit)(void *env, void *cls);
  void (*DeviceInit)(void *env, void *cls);
} N2Natives;

extern N2Natives g_n;

int n2_load_engine(void);        /* load, relocate, resolve, map the module; 0 on success */
void n2_run_constructors(void);
uintptr_t n2_engine_sym(const char *name);
void n2_call_jni_onload(void);   /* the library's JNI_OnLoad, if it has one */

/* n2_stacks.c: thread stacks from a pool kept aside at start-up */
void n2_stacks_init(void);

/* ---------------------------------------------------------- the Java side */
void n2_java_init(void);
int n2_quit_requested(void);
int n2_language(void); /* the game's number for [game] language (GLGame.getLanguage) */

/* ------------------------------------------------------------- the game */
int n2_game_run(void);
void n2_swap_buffers(void);   /* GameRenderer.swapEGLBuffers: a picture while the library loads */
void n2_keyboard_request(const char *text, int max_len); /* GameRenderer.setKeyboard(1, ...) */
const char *n2_keyboard_text(void);
int n2_keyboard_visible(void);

/* ------------------------------------------------------------- sound */
/* n2_audio.c: android.media.AudioTrack, through audout. The library's sound
 * engine (vox::DriverAndroid) mixes everything itself and writes 16-bit PCM
 * to an AudioTrack from a thread of its own; write() blocks while the queue
 * is full, which paces it as the phone's did. The movie's sound is mixed in. */
int n2_audio_init(void);
void n2_audio_shutdown(void);
void n2_audio_pause(int paused);          /* HOME: the output holds */
int n2_track_open(int rate, int channels, int bits);  /* a handle, or -1 */
void n2_track_play(int h, int playing);   /* play() / pause() / stop() */
int n2_track_write(int h, const void *data, int bytes); /* bytes taken */
void n2_track_flush(int h);
void n2_track_close(int h);

/* ------------------------------------------------------------- the movie */
/* n2_video.c: GLVideo.mp4, played by FFmpeg before the game's first frame
 * (GameRenderer.onSurfaceCreated starts MyVideoView with it) */
void n2_video_request(const char *name);
int n2_video_pending(void);
int n2_video_begin(void);  /* 1: playing */
int n2_video_active(void);
void n2_video_skip(void);
void n2_video_draw(void);  /* one frame's picture, before the swap */
void n2_video_end(void);
void n2_video_mix(int16_t *out, int frames, int out_rate, float gain); /* from the mixer */

/* ------------------------------------------------------------- GL */
void n2_gltrace_report(void);           /* n2_gltrace.c */
uintptr_t n2_gltrace_wrap(const char *name, uintptr_t real);
void n2_gl_set_window(int w, int h);    /* n2_gl.c: the window size */
void n2_gl_report(void);

#endif /* N2_H */
