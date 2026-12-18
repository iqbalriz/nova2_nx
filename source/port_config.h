/* port_config.h -- N.O.V.A. 2's settings for the android32 runtime.
 *
 * Macros only: the runtime's C files, its assembly and the launcher all read
 * this (runtime/source/rt_settings.h). What each setting does is next to its
 * default in the runtime; runtime/docs/ lists them all. MIT.
 */
#ifndef PORT_CONFIG_H
#define PORT_CONFIG_H

/* ------------------------------------------------------------------ the game */
#define PORT_TITLE    "N.O.V.A. 2"
#define PORT_NAME     "nova2_nx"
#define PORT_PACKAGE  "com.gameloft.android.GAND.GloftN2HP"
#define PORT_BANNER   "nova2_nx: N.O.V.A. 2 HD (Gameloft, armeabi-v7a)"

#define PORT_ABI_DIR "lib/armeabi-v7a/"

/* libnova2.so is 7.5 MB on disk; each module is mapped into its own region,
 * its bss included */
#define PORT_SO_REGION_BYTES (48u * 1024 * 1024)

/* The APK, by what is in it: the game's library. Nothing else is loaded: the
 * Java (the installer, the licence checks, the stores) does not run. */
#define PORT_APK_DESC "N.O.V.A. 2 HD (lib/armeabi-v7a/libnova2.so)"
#define PORT_APK_ROLES                                                                       \
  {.what = "the game",                                                                       \
   .need = (const char *const[]){"lib/armeabi-v7a/libnova2.so", NULL},                      \
   .flags = RT_APK_HIGHEST_VERSION}

/* The game reads /sdcard/gameloft/games/GloftN2HP/: the player's own folder
 * from the phone, at <game folder>/gameloft/games/GloftN2HP (dcr_path.c).
 * Its saves go to /data/data/<package>/, which is <game folder>/data/. */
#define RT_PATH_SD_SUBDIRS "gameloft"
#define RT_PATH_EXTRA_DIRS "gameloft", "gameloft/games", "gameloft/games/GloftN2HP"

/* ------------------------------------------------------------------ launcher */
#define PORT_LAUNCHER_START_NOTE "(the first start unpacks the game's library from the APK)"
#define PORT_LAUNCHER_BYLINE     "by Iqbalriz (the Switch port); the game by Gameloft"

/* ------------------------------------------------------------------ frames, input */
#define RT_BOOST_WATCH_THREAD 1  /* boost the long (loading) frames */
#define RT_GL_BLIT            1  /* the intro movie (n2_video.c) */
#define RT_PAD_MAX_PLAYERS    8  /* every controller plays (n2_game.c merges them) */

#endif
