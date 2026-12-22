/*
 * see_through — DJI's camera view (Real View) while OpenOFDM runs (Goggles 3, fw 01.00.1600).
 *
 * A double tap on the goggles (UserInputManager::handleUserInput) calls VirtualLvManager::triggerVirtualToggleRequestByIMU
 * (the cameras with the aircraft's video in a corner, vst type 1) or VstManager::triggerNormalVstToggleRequest (the
 * cameras alone). DJI's view needs VIDEO0, the viewer's plane (view/camera_view.h says what went wrong without it). So a
 * tap that would open the view while the viewer runs is held here, the viewer is asked to give the screen up, and the tap
 * goes on to DJI once it has; the tap that closes the view goes through at once, and the viewer takes the screen back
 * when the view is closed. Taps while the view opens or closes are dropped: they would undo it halfway.
 *
 * What the view does is what VstManager pushes to the UI (pushVstStateToEW: 0 = OFF), and what getVstState says, in
 * case a push went by unseen. The Analog mod hooks the same functions; each passes the calls on (RTLD_NEXT), so both see
 * them. All are exported by libapp_util.so and called through its PLT.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <dlfcn.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>

#include "see_through.h"
#include "view/camera_view.h"

#define VLV_TOGGLE "_ZN16VirtualLvManager32triggerVirtualToggleRequestByIMUEv"
#define VST_TOGGLE "_ZN10VstManager29triggerNormalVstToggleRequestEv"
#define VST_PUSH   "_ZN10VstManager16pushVstStateToEWE20LIVEVIEW_VST_STATE_t19VST_SWITCH_RESULT_E"
#define VST_INSTANCE "_ZN10VstManager11getInstanceEv"
#define VST_STATE    "_ZNK10VstManager11getVstStateEv"
#define VLV_INSTANCE "_ZN16VirtualLvManager11getInstanceEv"

static const tg_host *H;
static char g_want_path[256], g_ack_path[256];
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static cv_t g_cv;                       /* under g_mu */
static int g_written = -1;              /* what CAMVIEW_FILE says; under g_mu */
static int g_held_vlv;                  /* the held tap's kind and manager; under g_mu */
static void *g_held_self;
static volatile int g_viewer;           /* the entry worker's last look */
static void *(*g_vst_instance)(void);
static int (*g_vst_state)(void *);

static int64_t mono_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* Under g_mu */
static void tell(void)
{
    const int want = cv_want(&g_cv);
    if (want == g_written || !g_want_path[0]) return;
    if (cv_write(g_want_path, want) == 0) g_written = want;
}

static void (*g_toggle[2])(void *);

static void (*next_toggle(int vlv))(void *)
{
    if (!g_toggle[vlv]) g_toggle[vlv] = (void (*)(void *))dlsym(RTLD_NEXT, vlv ? VLV_TOGGLE : VST_TOGGLE);
    return g_toggle[vlv];
}

static const char *kind(int vlv) { return vlv ? "camera view with the video in a corner" : "camera view"; }

static void tap(int vlv, void *self)
{
    if (!H || !g_want_path[0]) {                        /* before the start: as without the mod */
        void (*next)(void *) = next_toggle(vlv);
        if (next) next(self);
        return;
    }
    const int viewer = __atomic_load_n(&g_viewer, __ATOMIC_RELAXED);
    pthread_mutex_lock(&g_mu);
    const int was = g_cv.st, act = cv_tap(&g_cv, viewer, mono_ms());
    if (act == CV_HOLD) { g_held_vlv = vlv; g_held_self = self; }
    tell();
    const int id = g_cv.id;
    pthread_mutex_unlock(&g_mu);
    if (act == CV_HOLD) TG_LOG(H, TG_INFO, "a tap for DJI's %s: OpenOFDM gives the screen up first (%d)", kind(vlv), id);
    else if (act == CV_DROP) TG_LOG(H, TG_INFO, "a tap for DJI's %s ignored: the view is still %s", kind(vlv),
                                    was == CV_CLOSING ? "closing" : "opening");
    if (act != CV_PASS) return;
    if (viewer) TG_LOG(H, TG_INFO, "a tap for DJI's %s: %s", kind(vlv), was == CV_OPEN ? "closing it" : "passed");
    void (*next)(void *) = next_toggle(vlv);
    if (next) next(self);
}

/* VirtualLvManager::triggerVirtualToggleRequestByIMU() */
__attribute__((visibility("default")))
void _ZN16VirtualLvManager32triggerVirtualToggleRequestByIMUEv(void *self) { tap(1, self); }

/* VstManager::triggerNormalVstToggleRequest() */
__attribute__((visibility("default")))
void _ZN10VstManager29triggerNormalVstToggleRequestEv(void *self) { tap(0, self); }

/* VstManager::pushVstStateToEW(LIVEVIEW_VST_STATE_t, VST_SWITCH_RESULT_E); the return type is not known: x0 passes as a long */
__attribute__((visibility("default")))
long _ZN10VstManager16pushVstStateToEWE20LIVEVIEW_VST_STATE_t19VST_SWITCH_RESULT_E(void *self, int state, int result)
{
    static long (*real)(void *, int, int);
    if (!real) real = (long (*)(void *, int, int))dlsym(RTLD_NEXT, VST_PUSH);
    if (H && g_want_path[0]) {
        pthread_mutex_lock(&g_mu);
        const int was = g_cv.st;
        cv_state(&g_cv, state != 0, mono_ms());
        const int st = g_cv.st;
        tell();
        pthread_mutex_unlock(&g_mu);
        if (st != was) TG_LOG(H, TG_INFO, "DJI's camera view %s (state %d, result %d)", st == CV_OPEN ? "is open" : "closed", state, result);
    }
    return real ? real(self, state, result) : 0;
}

/* -1: not known */
static int vst_open(void)
{
    void *v = g_vst_instance && g_vst_state ? g_vst_instance() : NULL;
    return v ? (g_vst_state(v) & 1) : -1;
}

void ofdm_see_through_step(int viewer)
{
    if (!H || !g_want_path[0]) return;
    __atomic_store_n(&g_viewer, viewer, __ATOMIC_RELAXED);
    const int ack = cv_read(g_ack_path), open = vst_open();
    pthread_mutex_lock(&g_mu);
    const int was = g_cv.st, act = cv_step(&g_cv, ack, viewer, open, mono_ms());
    const int vlv = g_held_vlv, id = g_cv.id;
    void *self = g_held_self;
    if (act != CV_NOTHING) g_held_self = NULL;
    tell();
    const int st = g_cv.st;
    pthread_mutex_unlock(&g_mu);
    if (act == CV_TOGGLE) {
        if (!self) {                                    /* (a tap always brings its manager) */
            void *(*instance)(void) = (void *(*)(void))dlsym(RTLD_DEFAULT, vlv ? VLV_INSTANCE : VST_INSTANCE);
            self = instance ? instance() : NULL;
        }
        TG_LOG(H, TG_INFO, "OpenOFDM gave the screen up (%d): DJI's %s opens", id, kind(vlv));
        void (*next)(void *) = next_toggle(vlv);
        if (next && self) next(self);
    } else if (act == CV_GIVE_UP) {
        TG_LOG(H, TG_WARN, "a tap for DJI's %s ignored: OpenOFDM %s", kind(vlv),
               ack == -id ? "cannot give the screen up now (DJI's recording runs with the panel at the camera's rate)"
                          : "did not give the screen up in time");
    } else if (st != was) {
        TG_LOG(H, st == CV_IDLE && was == CV_OPENING ? TG_WARN : TG_INFO, "DJI's camera view: %s", st == CV_OPEN ? "open" :
               st == CV_CLOSING ? "closed (seen by its state)" : was == CV_OPENING ? "did not open" :
               viewer ? "closed, OpenOFDM takes the screen back" : "closed");
    }
}

void ofdm_see_through_start(const tg_host *host, const char *run)
{
    if (!run || !run[0]) return;
    snprintf(g_ack_path, sizeof g_ack_path, "%.200s/%s", run, CAMVIEW_ACK);
    *(void **)&g_vst_instance = dlsym(RTLD_DEFAULT, VST_INSTANCE);
    *(void **)&g_vst_state = dlsym(RTLD_DEFAULT, VST_STATE);
    pthread_mutex_lock(&g_mu);
    snprintf(g_want_path, sizeof g_want_path, "%.200s/%s", run, CAMVIEW_FILE);
    tell();                             /* the UI starts with the view closed: a viewer left away comes back */
    pthread_mutex_unlock(&g_mu);
    H = host;
}
