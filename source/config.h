/* config.h -- N.O.V.A. 2's own constants (the runtime's settings are in
 * port_config.h).
 *
 * com.gameloft.android.GAND.GloftN2HP 1.0.5 ("HD"), lib/armeabi-v7a:
 * libnova2.so is the whole game (Gameloft's Glitch engine with its OpenGL ES 2
 * driver, Lua, the vox sound engine). Its Java is a GLSurfaceView activity
 * (GLGame); what the library asks of it -- the sound output
 * (android.media.AudioTrack), the buffer swap during loading, the keyboard and
 * a few activity methods -- is done here. MIT.
 */
#ifndef N2_CONFIG_H
#define N2_CONFIG_H

#include "rt_settings.h"

#define N2_LIB "libnova2.so"
#define N2_PACKAGE PORT_PACKAGE

/* The Java classes whose natives the library exports */
#define N2_PKG "com/gameloft/android/GAND/GloftN2HP/"
#define N2_CLS_GAME     N2_PKG "GLGame"
#define N2_CLS_RENDERER N2_PKG "GameRenderer"
#define N2_CLS_VIEW     N2_PKG "GameGLSurfaceView"
#define N2_CLS_MEDIA    N2_PKG "GLMediaPlayer"
#define N2_CLS_RES      N2_PKG "GLResLoader"
#define N2_CLS_DEVICE   N2_PKG "GLUtils/Device"
#define N2_CLS_MUSIC    N2_PKG "Musicplayer"
#define N2_CLS_VIDEO    N2_PKG "MyVideoView"
#define N2_CLS_AUDIOTRACK "android/media/AudioTrack"

/* The phone the game runs on: its screen in pixels (Display.getWidth /
 * getHeight, handed to GameRenderer.nativeInit). The game's touches are in
 * the same pixels. [graphics] render_size picks it (dcr_config.c); this is
 * the default. */
#define N2_DEF_W 854
#define N2_DEF_H 480
extern int g_game_w, g_game_h; /* the size in use (n2_game.c) */
#define N2_GAME_W g_game_w
#define N2_GAME_H g_game_h

/* Where the player's files are, as the game names them (dcr_path.c maps it
 * to <game folder>/gameloft/games/GloftN2HP) */
#define N2_DATA_DIR "/sdcard/gameloft/games/GloftN2HP"
/* The intro movie GameRenderer.onSurfaceCreated hands MyVideoView */
#define N2_INTRO_MOVIE N2_DATA_DIR "/GLVideo.mp4"

/* The APK's res/raw files (GLResLoader reads them through Resources): copied
 * to <game folder>/res_raw on the first start (n2_main.c) */
#define N2_RES_DIR "res_raw"

#endif /* N2_CONFIG_H */
