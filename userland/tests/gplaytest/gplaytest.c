// gplaytest — /bin/gplay end to end on the clips that ship, each run with
// --check, which makes gplay itself judge its counts at the end (it played
// to the end, showed pictures, and every frame of sound it decoded was
// written or let go for a reason it counted) and exit 3 when one is wrong.
//
//   1. a file with both (bbb-480p-3s-av.mp4) plays to its end;
//   2. the same with the window covered for the whole clip (--cover): no
//      frame answer comes, the pictures are retired by the clock, and the
//      sound still plays to its end;
//   3. a file with no sound (bbb-480p-3s.mp4) plays on the monotonic clock;
//   4. a file with no picture (audio-tone.mp3) is refused with exit 2;
//   5. the sync clip with a script of keys: pause and resume, a seek each
//      way, mute and unmute, a resize, the readout, the sync dial both ways;
//   6. the sync clip with /dev/audio held by `play` at the start: gplay is
//      refused, plays on the monotonic clock, tries again and gets it
//      (--expect-refusal);
//   7. the sync clip covered and muted for its ten seconds: nobody asks
//      for a frame and nothing is heard, yet the player retires every
//      picture by the clock and drains its sound, and the end comes;
//   8. the file with no sound covered: the end comes on the clock alone;
//   9. a file that opens but is not media (a page) is refused with
//      exit 2: the player fails its probe and stays gplay's until closed;
//  10. the file with both again with --no-plane: the window paints every
//      picture, as with a plane refused. A covered window is answered no
//      frames and so shows nothing, so where a window is covered (a text
//      terminal holding the screen) the step is skipped and said, and the
//      run, every other step passed, is a skip;
//  11. the file with no sound covered with --no-plane: the end comes on the
//      clock alone with no thread of gplay's picking.
//
// Every --check run but steps 10 and 11 also has gplay judge that its plane
// was on to the end (VIDEO_PLANE.md § 6), so steps 1 to 8 prove the plane's
// path and steps 10 and 11 the window's.
//
// Step 11 is the player's promise that a caller who never asks for a frame
// does not stop it (os64/media_player.h § A picture nobody asks for): with
// no frame call and no plane there is no other thread to keep the queues
// moving. Steps 2, 7 and 8 are covered windows on a plane, where the show
// thread's waits end by their patience and it picks all the same.
//
// Timing is no result here: under QEMU's emulation the pictures fall behind
// and are dropped, skipped and resynced, which is the late policy working.
//
// Exit codes: 0x6F1A0000 success, 0x6F1A00NN the step that failed;
// 0x6F1A00FE skipped, because something can be heard (sound_guard.h), the
// boot has no desktop, or step 10's window would be covered (the line
// printed says which).

#include "../audiotest/sound_guard.h"
#include "os64/os64.h"
#include "os64/thread.h"
#include "os64/gui.h"
#include "os64/draw.h"

#define OK 0x6F1A0000
#define STEP(n) (0x6F1A0000 | (n))
#define AV "/tests/pages/bbb-480p-3s-av.mp4"
#define PICTURE_ONLY "/tests/pages/bbb-480p-3s.mp4"
#define SOUND_ONLY "/tests/pages/audio-tone.mp3"
#define SYNC "/tests/pages/sync-720p60.mp4"
#define PATIENCE_TURNS 2400               // 50 ms each: two minutes

typedef struct { int64_t kid; int32_t code; volatile bool gone; } waiter_t;

static int64_t collect(void *arg)
{
    waiter_t *w = arg;
    w->code = -1;
    os64_wait(w->kid, &w->code);
    __atomic_store_n(&w->gone, true, __ATOMIC_RELEASE);
    return 0;
}

// gplay with `argv`; its exit code, or -1 when it could not be run or had
// not ended within two minutes (it is killed then).
static int run(char *const argv[])
{
    waiter_t w = {0, -1, false};
    w.kid = os64_spawn_redirected("/bin/gplay", argv, -1, -1, -1, 0);
    if (w.kid < 0)
        return -1;
    int64_t thread = os64_thread(collect, &w);
    if (thread < 0)
        return -1;
    for (int turns = 0; turns < PATIENCE_TURNS; turns++) {
        if (__atomic_load_n(&w.gone, __ATOMIC_ACQUIRE)) {
            os64_thread_join((int32_t)thread, 0);
            return w.code;
        }
        os64_sleep(50);
    }
    char ctl[48];
    os64_snprintf(ctl, sizeof(ctl), "/proc/%ld/ctl", (long)w.kid);
    int64_t h = os64_open(ctl, "w");
    if (h >= 0) {
        os64_write((int32_t)h, "kill", 4);
        os64_close((int32_t)h);
    }
    os64_thread_join((int32_t)thread, 0);
    return -1;
}

static int expect(int step, char *const argv[], int want)
{
    int got = run(argv);
    if (got == want) {
        os64_printf("gplaytest: step %d ok\n", step);
        return 0;
    }
    os64_printf("gplaytest: FAIL step %d: gplay exited %d, want %d\n", step, got, want);
    return (int)STEP(step);
}

// Whether a window made now is shown: one is covered while a text terminal
// holds the screen, and a covered window is answered no frames, which is
// all step 10's window has to show its pictures with. (The plane steps
// show theirs all the same.) A window of its own, filled once, judged by
// the cover sweep, then gone.
static bool window_shown(void)
{
    int64_t win = os64_gui_window_create("gplaytest", 40, 40, 160, 90, 0);
    if (win <= 0)
        return false;
    os64_draw_ctx_t ctx;
    if (os64_draw_ctx_init(&ctx, win) == 0) {
        os64_draw_fill_rect(&ctx.surf, (os64_gui_rect_t){0, 0, (int32_t)ctx.surf.width, (int32_t)ctx.surf.height},
                            0xFF204060U);
        os64_draw_publish(&ctx, NULL);
    }
    os64_sleep(100);   // the cover sweep's verdict on the new window
    os64_gui_window_state_t st;
    bool shown = os64_gui_window_get_state(win, &st) == 0 && !(st.flags & OS64_GUI_WINDOW_COVERED);
    os64_gui_window_destroy(win);
    return shown;
}

// Set when step 10 could not be judged: the run is then a skip, not a pass.
static bool s_step10_skipped;

static int steps(void)
{
    int r;
    if ((r = expect(1, (char *[]){"/bin/gplay", "--check", AV, 0}, 0)) != 0)
        return r;
    if ((r = expect(2, (char *[]){"/bin/gplay", "--check", "--cover", AV, 0}, 0)) != 0)
        return r;
    if ((r = expect(3, (char *[]){"/bin/gplay", "--check", PICTURE_ONLY, 0}, 0)) != 0)
        return r;
    if ((r = expect(4, (char *[]){"/bin/gplay", "--check", SOUND_ONLY, 0}, 2)) != 0)
        return r;
    char *script = "300:pause,900:pause,1500:forward,2200:back,2700:mute,3300:mute,3800:resize=480x270,"
                   "4300:readout,4600:later,4700:earlier,5200:pause,5500:resize=640x360,5900:pause";
    if ((r = expect(5, (char *[]){"/bin/gplay", "--check", "--script", script, SYNC, 0}, 0)) != 0)
        return r;
    // The device busy at the start: play holds it for its two seconds, and
    // gplay plays on the monotonic clock, tries again, and gets it.
    int64_t quiet = os64_open("/dev/null", "w");
    int64_t holder = os64_spawn_redirected("/bin/play", (char *[]){"/bin/play", SOUND_ONLY, 0}, -1,
                                           (int32_t)quiet, (int32_t)quiet, 0);
    if (quiet >= 0)
        os64_close((int32_t)quiet);
    if (holder < 0) {
        os64_printf("gplaytest: FAIL step 6: play would not start\n");
        return (int)STEP(6);
    }
    os64_sleep(300);   // play has the device
    r = expect(6, (char *[]){"/bin/gplay", "--check", "--expect-refusal", SYNC, 0}, 0);
    int32_t code = 0;
    os64_wait(holder, &code);
    if (r != 0)
        return r;
    if ((r = expect(7, (char *[]){"/bin/gplay", "--check", "--cover", "--script", "100:mute", SYNC, 0}, 0)) != 0)
        return r;
    if ((r = expect(8, (char *[]){"/bin/gplay", "--check", "--cover", PICTURE_ONLY, 0}, 0)) != 0)
        return r;
    if ((r = expect(9, (char *[]){"/bin/gplay", "--check", "/tests/pages/audio.html", 0}, 2)) != 0)
        return r;
    if (!window_shown()) {
        os64_printf("gplaytest: SKIP step 10: a window is covered here (a text terminal holds the screen), "
                    "and without a plane a covered window shows nothing\n");
        s_step10_skipped = true;
    } else if ((r = expect(10, (char *[]){"/bin/gplay", "--check", "--no-plane", AV, 0}, 0)) != 0) {
        return r;
    }
    return expect(11, (char *[]){"/bin/gplay", "--check", "--cover", "--no-plane", PICTURE_ONLY, 0}, 0);
}

int main(void)
{
    char sink[32];
    if (sound_guard_audible(sink, sizeof(sink))) {
        os64_printf("gplaytest: SKIP: %s can be heard\n", sink);
        return (int)0x6F1A00FE;
    }
    uint32_t sw = 0, sh = 0;
    if (os64_gui_screen_info(&sw, &sh) < 0 || sw == 0) {
        os64_printf("gplaytest: SKIP: no desktop on this boot\n");
        return (int)0x6F1A00FE;
    }
    int volume = sound_guard_volume_get();
    int r = steps();
    if (volume >= 0)
        sound_guard_volume_set(volume);   // as found, whatever a step did to it
    if (r == 0 && s_step10_skipped) {
        os64_printf("gplaytest: SKIP: every other step passed; step 10 needs the desktop on the screen\n");
        return (int)0x6F1A00FE;
    }
    if (r == 0)
        os64_printf("gplaytest: PASS\n");
    return r == 0 ? OK : r;
}
