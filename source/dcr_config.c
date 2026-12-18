/* dcr_config.c -- N.O.V.A. 2's settings: config.ini's
 * options, on the runtime's INI engine (runtime/source/rt_cfg.c).
 *
 * Written whole on the first start, the options a newer build adds appended at
 * the end. Booleans take true/false, yes/no, on/off, 1/0. Read once at
 * start-up: changes apply the next time the game starts. MIT.
 */
#include <switch.h>

#include "dcr_config.h"
#include "rt_cfg.h"
#include "util.h"

const char *const n2_language_codes[] = {"en", "fr", "de", "it", "es", "ja", "pt", "zh"};
const int n2_render_sizes[][2] = {{1280, 720}, {960, 540}, {854, 480}, {800, 480}};

static DcrConfig g_cfg = {
    .language = 0,
    .intro_video = 1,
    .fps60 = 1,
    .volume = 100,
    .render_size = 2,
    .game_w = 854,
    .game_h = 480,
    .touch = 1,
    .look_speed = 5,
    .res_w = 1280,
    .res_h = 720,
    .boost = 1,
};

const DcrConfig *dcr_config(void) { return &g_cfg; }

static const CfgOpt k_opts[] = {
    {"game", "language", "en",
     "The phone's language: en, fr, de, it, es, ja, pt or zh. The game takes it\n"
     "# when it has no settings yet; after that its own Options decide.",
     CFG_CHOICE, "en,fr,de,it,es,ja,pt,zh", &g_cfg.language},
    {"game", "intro_video", "true",
     "Play the intro movie (GLVideo.mp4 in your GloftN2HP folder). Any button or a\n"
     "# touch skips it. Off: the game goes straight on.",
     CFG_BOOL, NULL, &g_cfg.intro_video},
    {"game", "frame_rate", "60",
     "Frames a second at most: 60 or 30 (every second screen refresh).",
     CFG_CHOICE, "30,60", &g_cfg.fps60},
    {"sound", "volume", "100", "Sound volume, 0 to 100 (the console's volume applies too).",
     CFG_INT, NULL, &g_cfg.volume, 0, 100},
    {"graphics", "render_size", "854x480",
     "The phone screen the game is told it has, and the size it draws at (the\n"
     "# Switch scales it to the screen). The menus, loading screens and cutscene\n"
     "# pictures are laid out for 854x480 and fill the screen only there: bigger\n"
     "# sizes leave them in the top-left corner, 800x480 cuts their right edge.",
     CFG_CHOICE, "1280x720,960x540,854x480,800x480", &g_cfg.render_size},
    {"graphics", "atc_textures", "dxt",
     "The game's textures are AMD ATC, which the Switch's driver does not take:\n"
     "# dxt turns each into the S3TC format of the same size (fast, little memory),\n"
     "# rgba decodes them to plain pictures (4 to 8 times the memory).",
     CFG_CHOICE, "dxt,rgba", &g_cfg.atc_rgba},
    {"controls", "touch_screen", "true",
     "The touch screen plays the game (handheld mode).", CFG_BOOL, NULL, &g_cfg.touch},
    {"controls", "look_speed", "5",
     "How fast the right stick turns the view, 1 to 10.", CFG_INT, NULL, &g_cfg.look_speed, 1, 10},
    {"controls", "invert_y", "false",
     "The right stick looks down when pushed up.", CFG_BOOL, NULL, &g_cfg.invert_y},
    CFG_ROW_RESOLUTION("auto",
                       "Rendering resolution: 720, 1080 or auto (1080 if docked when the game\n"
                       "# starts). Not used: the game draws at render_size."),
    CFG_ROW_BOOST("CPU at 1785 MHz while the game starts (until its first picture).", &g_cfg.boost),
    CFG_ROW_GL_SELFTEST(&g_cfg.gl_selftest),
    CFG_ROW_BOOT_LOG("Show the start-up log on screen at every launch. Off: the log appears only\n"
                     "# while something is being set up (first launch, a new APK or NRO).",
                     &g_cfg.boot_log),
    CFG_ROW_LOG_JNI("Write every Java method the game calls to debug.log (for bug reports).", &g_cfg.log_jni),
    {"debug", "log_input", "false",
     "Write the game's touches and keys to debug.log (for bug reports).",
     CFG_BOOL, NULL, &g_cfg.log_input},
    {"debug", "log_sound", "false",
     "Write every sound the game loads and plays to debug.log (for bug reports).",
     CFG_BOOL, NULL, &g_cfg.log_sound},
    {"debug", "log_file_access", "false",
     "Write the game's file openings to debug.log, with the SD card path they became\n"
     "# (for bug reports; makes the log long).",
     CFG_BOOL, NULL, &g_cfg.log_files},
    {"debug", "gl_trace", "false",
     "Check every OpenGL call for errors and write the failing ones (their name and\n"
     "# arguments) to debug.log (for bug reports; it slows the game a little).",
     CFG_BOOL, NULL, &g_cfg.gl_trace},
    /* [config] version = 1: the engine's row, last (CfgTable.version) */
};

static void apply(void) {
  const RtConfig *rt = rt_config(); /* the resolution: rt_cfg.c sets the window to it */
  g_cfg.game_w = n2_render_sizes[g_cfg.render_size][0];
  g_cfg.game_h = n2_render_sizes[g_cfg.render_size][1];
  g_cfg.res_w = rt->res_w;
  g_cfg.res_h = rt->res_h;
  const int docked = appletGetOperationMode() == AppletOperationMode_Console;
  debugPrintf("[config] %dx%d (%s, %s); language %s, %s fps, render size %s, ATC as %s, touch %s, look speed %d%s, "
              "CPU boost %s\n",
              g_cfg.res_w, g_cfg.res_h, rt_config_get("display", "resolution"), docked ? "docked" : "handheld",
              n2_language_codes[g_cfg.language], g_cfg.fps60 ? "60" : "30", rt_config_get("graphics", "render_size"),
              g_cfg.atc_rgba ? "RGBA" : "DXT", g_cfg.touch ? "on" : "off", g_cfg.look_speed,
              g_cfg.invert_y ? " (inverted)" : "", g_cfg.boost ? "on" : "off");
}

static const CfgTable k_table = {
    .opts = k_opts,
    .nopts = CFG_COUNT(k_opts),
    .version = 1,
    .apply = apply,
};

void dcr_config_load(void) { rt_config_load(&k_table); }
