/* dcr_config.h -- the user's settings, from <game folder>/config.ini (dcr_config.c). */
#ifndef DCR_USER_CONFIG_H
#define DCR_USER_CONFIG_H

typedef struct {
  int language;      /* [game] language: index into n2_language_codes[] */
  int intro_video;   /* [game] intro_video: play the game's movies */
  int fps60;         /* [game] frame_rate: 0 = 30, 1 = 60 */
  int volume;        /* [sound] volume, 0..100 */
  int render_size;   /* [graphics] render_size: index into n2_render_sizes[] */
  int game_w, game_h; /* the phone screen the game is told it has (from render_size) */
  int touch;         /* [controls] touch_screen */
  int look_speed;    /* [controls] look_speed, 1..10: the right stick's turn rate */
  int invert_y;      /* [controls] invert_y */
  int atc_rgba;      /* [graphics] atc_textures: 0 = dxt (transcoded), 1 = rgba (decoded) */
  int res_w, res_h;  /* [display] resolution */
  int boost;         /* [performance] boost_cpu_when_loading */
  int gl_selftest;   /* [debug] gl_selftest */
  int boot_log;      /* [debug] boot_log_on_screen */
  int log_jni;       /* [debug] log_java_calls */
  int log_input;     /* [debug] log_input */
  int log_sound;     /* [debug] log_sound */
  int log_files;     /* [debug] log_file_access */
  int gl_trace;      /* [debug] gl_trace */
} DcrConfig;

/* The options' language codes, in their order; n2_language() turns one into
 * the game's own number (what GLGame.getLanguage() returns). */
extern const char *const n2_language_codes[];
/* [graphics] render_size's choices, w and h */
extern const int n2_render_sizes[][2];

/* Read config.ini (writing it with the defaults, or adding missing options,
 * first). Early in main(); the defaults hold until then. */
void dcr_config_load(void);
const DcrConfig *dcr_config(void);

#endif
