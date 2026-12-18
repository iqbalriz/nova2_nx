/* n2_main.c -- N.O.V.A. 2's part of the boot: the runtime's main()
 * (runtime/source/main.c) does the rest -- the log, config.ini, the APK found
 * by what it holds -- and calls these.
 *
 * The first launch (runtime/source/dcr_setup.c, from the plan below):
 * libnova2.so out of lib/armeabi-v7a/ and classes.txt (the Java class names
 * the dex defines), made again whenever the APK changes (.setup stamps); the
 * APK's res/raw files (GLResLoader's, a few hundred KB) copied to res_raw/.
 * The game's data is the player's own folder, /sdcard/gameloft/games/GloftN2HP
 * from the phone, as gameloft/games/GloftN2HP in the game folder. The bar, in
 * permille:
 *     0- 200  (the APK found and checked: the runtime's main())
 *   200- 800  the library unpacked (by bytes written)
 *   800- 950  the Java class list
 *   950- 990  res/raw
 *        1000 the game starts
 * MIT.
 */
#include <stdio.h>
#include <string.h>

#include "config.h"
#include "dcr_path.h"
#include "dcr_setup.h"
#include "error.h"
#include "n2.h"
#include "rt_boot.h"
#include "util.h"

static const char *const k_libs[] = {N2_LIB};

/* res/raw/<name> -> <game folder>/res_raw/<name>, written only when it
 * changed (this runs at every start: the files are small) */
static void copy_res_raw(RtSetupCtx *ctx) {
  const mz_uint n = mz_zip_reader_get_num_files(ctx->apk);
  int copied = 0, written = 0;
  for (mz_uint i = 0; i < n; i++) {
    char name[256];
    if (!mz_zip_reader_get_filename(ctx->apk, i, name, sizeof name) || strncmp(name, "res/raw/", 8) != 0 ||
        !name[8] || strchr(name + 8, '/'))
      continue;
    size_t len = 0;
    void *buf = mz_zip_reader_extract_to_heap(ctx->apk, i, &len, 0);
    if (!buf)
      continue;
    char rel[300], dst[400];
    snprintf(rel, sizeof rel, N2_RES_DIR "/%s", name + 8);
    rt_root_path(dst, sizeof dst, rel);
    rt_mkdirs_for(dst);
    const int rc = rt_write_if_changed(dst, buf, len);
    mz_free(buf);
    copied++;
    written += rc > 0;
  }
  if (written)
    debugPrintf("[setup] res/raw: %d file(s), %d written\n", copied, written);
}

static const RtSetupStep k_steps[] = {
    {"res/raw", RT_STEP_WITH_ZIP, 950, 990, copy_res_raw},
};

const RtSetupPlan port_setup_plan = {
    .libs = k_libs,
    .nlibs = 1,
    .libs_what = "Unpacking the game's library",
    .apk_requirement = "This port needs N.O.V.A. 2 HD\n"
                       "(com.gameloft.android.GAND.GloftN2HP): the APK of your own copy.",
    .libs_p0 = 200,
    .libs_p1 = 800,
    .classes_p0 = 800,
    .classes_p1 = 950,
    .steps = k_steps,
    .nsteps = sizeof k_steps / sizeof k_steps[0],
};

/* From the APK to the game's first code: the library and classes.txt (again
 * when the APK changed), then the module loaded, relocated, resolved against
 * the shims and mapped as code. */
int port_load(const char *apk) {
  dcr_setup_from_apk(apk);
  n2_stacks_init(); /* before the heap is used much (n2_stacks.c) */
  /* The sound output's thread first: its stack is taken from the heap before
   * the library's staging copy is. Started after it, the stack could share a
   * page with the end of that copy, which is mapped as code by then, and the
   * thread is refused (0xd401, InvalidCurrentMemory: seen in Eden). */
  n2_audio_init();
  if (n2_load_engine() != 0)
    fatal_error("Could not load the game engine from %s/" N2_LIB ".\n\n"
                "It is unpacked from the APK (lib/armeabi-v7a/) on launch: delete\n" N2_LIB
                " and .setup there to unpack it again. See debug.log.",
                dcr_game_root());
  return 0;
}

/* System.loadLibrary: the library's constructors; then the activity. */
void port_run(void) {
  n2_run_constructors();
  n2_game_run();
}

/* For the error screens. */
const char *port_apk_help(void) {
  return "Copy the APK of your own N.O.V.A. 2 HD into\n"
         "/switch/" PORT_NAME ". Any file name ending in .apk works. The game's data\n"
         "is the phone's /sdcard/gameloft/games/GloftN2HP folder:\n"
         "copy it to /switch/" PORT_NAME "/gameloft/games/GloftN2HP.";
}
