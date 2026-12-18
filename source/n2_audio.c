/* n2_audio.c -- android.media.AudioTrack, played through audout.
 *
 * N.O.V.A. 2's sound engine (vox, vox::DriverAndroid) mixes every sound
 * itself and hands the result to the Java framework's AudioTrack: new
 * AudioTrack(STREAM_MUSIC, rate, channels, PCM 16-bit, ...), play(), then
 * write(byte[], 0, n) over and over from a thread of its own. On a phone
 * write() blocks while the track's buffer is full: that is what paces the
 * engine. Here (n2_java.c routes the calls) each track is a ring of its own
 * PCM; write() waits for room in it. The runtime's mixer pump (rt_audout.c)
 * takes from every playing track, resamples to the device's 48 kHz stereo and
 * adds the intro movie's sound (n2_video_mix).
 * MIT.
 */
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#include "config.h"
#include "dcr_config.h"
#include "n2.h"
#include "rt_audout.h"
#include "util.h"

#define MAX_TRACKS 4
#define RING_FRAMES 8192 /* per track: ~185 ms at 44.1 kHz, the phone's buffer was about that */

typedef struct {
  int used, playing;
  int rate, ch, bits;
  int16_t *ring;          /* stereo frames */
  volatile unsigned rd, wr; /* frame counters (wrap at 2^32) */
  double frac;            /* resampling position between rd and rd + 1 */
  double step;            /* source frames per output frame */
  unsigned long written, underruns;
} Track;

static Track g_tracks[MAX_TRACKS];
static Mutex g_lock;
static CondVar g_room; /* signalled when the pump took frames */
static unsigned g_out_rate = 48000;
static float g_master = 1.0f;
static int g_ready, g_cancel;

static unsigned fill_of(const Track *t) { return t->wr - t->rd; }

/* the pump thread: the next RT_AUDOUT_FRAMES frames */
static void mix(int16_t *out, int frames, void *ud) {
  (void)ud;
  static int32_t acc[RT_AUDOUT_FRAMES * 2];
  memset(acc, 0, sizeof acc);
  mutexLock(&g_lock);
  for (int k = 0; k < MAX_TRACKS; k++) {
    Track *t = &g_tracks[k];
    if (!t->used || !t->playing)
      continue;
    for (int i = 0; i < frames; i++) {
      if (fill_of(t) < 2) {
        if (fill_of(t) == 0 || i == 0)
          t->underruns++;
        break;
      }
      const int16_t *a = &t->ring[(t->rd % RING_FRAMES) * 2];
      const int16_t *b = &t->ring[((t->rd + 1) % RING_FRAMES) * 2];
      const float f = (float)t->frac;
      acc[i * 2] += (int32_t)((float)a[0] + ((float)b[0] - (float)a[0]) * f);
      acc[i * 2 + 1] += (int32_t)((float)a[1] + ((float)b[1] - (float)a[1]) * f);
      t->frac += t->step;
      while (t->frac >= 1.0) {
        t->frac -= 1.0;
        t->rd++;
      }
    }
  }
  condvarWakeAll(&g_room);
  mutexUnlock(&g_lock);
  for (int i = 0; i < frames * 2; i++) {
    int v = (int)((float)acc[i] * g_master);
    out[i] = (int16_t)(v < -32768 ? -32768 : v > 32767 ? 32767 : v);
  }
  n2_video_mix(out, frames, (int)g_out_rate, g_master); /* the intro movie's sound, if it plays */
}

/* The runtime's start-up check of audout (two buffers of silence) would
 * compete with the mixer thread, which is already running by then. */
void port_audio_selftest(void) {}

int n2_audio_init(void) {
  mutexInit(&g_lock);
  condvarInit(&g_room);
  g_master = (float)dcr_config()->volume / 100.0f;
  if (rt_audout_open() != 0)
    return -1;
  g_out_rate = rt_audout_rate();
  if (rt_audout_pump_start(mix, NULL, 0x2A, -2) != 0) {
    debugPrintf("[audio] mixer thread -- no sound\n");
    return -1;
  }
  g_ready = 1;
  debugPrintf("[audio] AudioTrack output at %u Hz, volume %d%%\n", g_out_rate, dcr_config()->volume);
  return 0;
}

void n2_audio_shutdown(void) {
  if (!g_ready)
    return;
  mutexLock(&g_lock);
  g_cancel = 1;
  condvarWakeAll(&g_room);
  mutexUnlock(&g_lock);
  g_ready = 0;
  rt_audout_pump_stop();
  rt_audout_close();
}

void n2_audio_pause(int paused) {
  if (g_ready)
    rt_audout_pause(paused);
}

int n2_track_open(int rate, int channels, int bits) {
  if (rate < 4000 || rate > 96000)
    rate = 22050;
  mutexLock(&g_lock);
  int h = -1;
  for (int k = 0; k < MAX_TRACKS; k++)
    if (!g_tracks[k].used) {
      h = k;
      break;
    }
  if (h >= 0) {
    Track *t = &g_tracks[h];
    int16_t *ring = t->ring ? t->ring : malloc(RING_FRAMES * 2 * sizeof(int16_t));
    memset(t, 0, sizeof *t);
    t->ring = ring;
    t->used = t->ring != NULL;
    t->rate = rate, t->ch = channels == 2 ? 2 : 1, t->bits = bits == 8 ? 8 : 16;
    t->step = (double)rate / (double)g_out_rate;
    if (!t->used)
      h = -1;
  }
  mutexUnlock(&g_lock);
  return h;
}

void n2_track_play(int h, int playing) {
  if (h < 0 || h >= MAX_TRACKS)
    return;
  mutexLock(&g_lock);
  g_tracks[h].playing = playing;
  condvarWakeAll(&g_room);
  mutexUnlock(&g_lock);
}

void n2_track_flush(int h) {
  if (h < 0 || h >= MAX_TRACKS)
    return;
  mutexLock(&g_lock);
  g_tracks[h].rd = g_tracks[h].wr;
  g_tracks[h].frac = 0;
  condvarWakeAll(&g_room);
  mutexUnlock(&g_lock);
}

void n2_track_close(int h) {
  if (h < 0 || h >= MAX_TRACKS)
    return;
  mutexLock(&g_lock);
  Track *t = &g_tracks[h];
  debugPrintf("[audio] track %d closed: %lu frames written, %lu underruns\n", h, t->written, t->underruns);
  t->used = t->playing = 0;
  condvarWakeAll(&g_room);
  mutexUnlock(&g_lock);
}

/* AudioTrack.write: the PCM in, as stereo 16-bit frames; waits for room
 * while the track plays (a stopped track takes what fits and drops the rest,
 * as a phone's would return early). */
int n2_track_write(int h, const void *data, int bytes) {
  if (h < 0 || h >= MAX_TRACKS || bytes <= 0)
    return 0;
  Track *t = &g_tracks[h];
  const int fsize = t->ch * (t->bits / 8);
  const int frames = bytes / fsize;
  const uint8_t *p = data;
  int done = 0;
  mutexLock(&g_lock);
  while (done < frames && t->used && !g_cancel) {
    unsigned room = RING_FRAMES - 1 - fill_of(t);
    if (!room) {
      if (!t->playing || !g_ready)
        break;
      condvarWaitTimeout(&g_room, &g_lock, 100000000ll); /* 100 ms: never stuck for good */
      continue;
    }
    unsigned n = (unsigned)(frames - done);
    if (n > room)
      n = room;
    for (unsigned i = 0; i < n; i++, done++) {
      int16_t l, r;
      const uint8_t *s = p + (size_t)done * fsize;
      if (t->bits == 16) {
        l = (int16_t)(s[0] | (s[1] << 8));
        r = t->ch == 2 ? (int16_t)(s[2] | (s[3] << 8)) : l;
      } else {
        l = (int16_t)(((int)s[0] - 128) << 8);
        r = t->ch == 2 ? (int16_t)(((int)s[1] - 128) << 8) : l;
      }
      int16_t *d = &t->ring[(t->wr % RING_FRAMES) * 2];
      d[0] = l, d[1] = r;
      t->wr++;
    }
  }
  t->written += (unsigned long)done;
  mutexUnlock(&g_lock);
  if (dcr_config()->log_sound) {
    static unsigned long calls;
    if (calls++ < 8)
      debugPrintf("[audio] write(%d bytes) -> %d frames on track %d\n", bytes, done, h);
  }
  return done * fsize;
}
