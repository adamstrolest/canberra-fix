#define _GNU_SOURCE
#include <stddef.h>
#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <pthread.h>
#include <stdio.h>
#include <errno.h>

/*
 * New shim: replaces libcanberra-pulse.so entirely.
 * Extracts sound filename from canberra proplist, resolves event IDs
 * via XDG sound theme lookup, then plays via pw-play (native PipeWire).
 */

/* ca_proplist_gets_unlocked: returns const char* or NULL */
typedef const char* (*ca_proplist_gets_unlocked_fn)(void *p, const char *key);
static ca_proplist_gets_unlocked_fn _ca_proplist_gets_unlocked = NULL;

static ca_proplist_gets_unlocked_fn get_proplist_gets(void) {
    if (!_ca_proplist_gets_unlocked) {
        void *lib = dlopen("libcanberra.so.0", RTLD_NOW | RTLD_NOLOAD);
        if (lib)
            _ca_proplist_gets_unlocked = (ca_proplist_gets_unlocked_fn)
                dlsym(lib, "ca_proplist_gets_unlocked");
    }
    return _ca_proplist_gets_unlocked;
}

static const char *proplist_gets(void *proplist, const char *key) {
    ca_proplist_gets_unlocked_fn fn = get_proplist_gets();
    if (fn && proplist)
        return fn(proplist, key);
    return NULL;
}

/* Resolve event ID + theme to a file path using XDG sound theme spec */
static char *resolve_sound(const char *event_id, const char *theme) {
    if (!event_id || !*event_id)
        return NULL;

    const char *xdg_data = getenv("XDG_DATA_DIRS");
    if (!xdg_data || !*xdg_data)
        xdg_data = "/usr/local/share:/usr/share";

    /* Build list of themes to search: requested theme -> inherited -> freedesktop */
    const char *themes[8];
    int nthemes = 0;
    if (theme && *theme)
        themes[nthemes++] = theme;
    themes[nthemes++] = "freedesktop";
    themes[nthemes] = NULL;

    const char *exts[] = { ".oga", ".ogg", ".wav", ".flac", NULL };

    /* For each XDG data dir */
    char *xdg_copy = strdup(xdg_data);
    char *saveptr = NULL;
    char *dir = strtok_r(xdg_copy, ":", &saveptr);

    while (dir) {
        for (int t = 0; themes[t]; t++) {
            for (int e = 0; exts[e]; e++) {
                char path[1024];
                snprintf(path, sizeof(path), "%s/sounds/%s/stereo/%s%s",
                         dir, themes[t], event_id, exts[e]);
                if (access(path, R_OK) == 0) {
                    free(xdg_copy);
                    return strdup(path);
                }
            }
        }
        dir = strtok_r(NULL, ":", &saveptr);
    }
    free(xdg_copy);
    return NULL;
}

struct play_args {
    pid_t pid;
    void *callback;
    unsigned int id;
    void *userdata;
};

static void *watcher_thread(void *arg) {
    struct play_args *a = (struct play_args *)arg;
    int status = 0;
    waitpid(a->pid, &status, 0);

    if (a->callback) {
        typedef void (*cb_fn)(void*, unsigned int, int, void*);
        cb_fn cb = (cb_fn)a->callback;
        int error = (WIFEXITED(status) && WEXITSTATUS(status) == 0) ? 0 : -1;
        cb(NULL, a->id, error, a->userdata);
    }

    free(a);
    return NULL;
}

static void play_file(const char *filename, void *callback, unsigned int id, void *userdata) {
    if (!filename || !*filename) {
        /* No file to play — call callback immediately so callers don't hang */
        if (callback) {
            typedef void (*cb_fn)(void*, unsigned int, int, void*);
            cb_fn cb = (cb_fn)callback;
            cb(NULL, id, 0, userdata);
        }
        return;
    }

    pid_t pid = fork();
    if (pid == 0) {
        setsid();
        execlp("pw-play", "pw-play", filename, NULL);
        _exit(127);
    }

    if (pid > 0 && callback) {
        struct play_args *a = malloc(sizeof(*a));
        if (a) {
            a->pid = pid;
            a->callback = callback;
            a->id = id;
            a->userdata = userdata;

            pthread_t t;
            pthread_attr_t attr;
            pthread_attr_init(&attr);
            pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
            pthread_create(&t, &attr, watcher_thread, a);
            pthread_attr_destroy(&attr);
        }
    } else if (pid > 0 && !callback) {
        /* No callback, just let pw-play run, reap later */
        waitpid(pid, NULL, 0);
    }
}

/* Shared play implementation for both pulse and alsa drivers */
static int driver_play(void *context, unsigned int id, void *proplist,
                       void *callback, void *userdata)
{
    (void)context;

    const char *filename = proplist_gets(proplist, "media.filename");
    if (!filename) {
        /* Resolve event ID + theme to file */
        const char *event_id = proplist_gets(proplist, "event.id");
        const char *theme = proplist_gets(proplist, "canberra.xdg-theme.name");
        if (event_id) {
            char *resolved = resolve_sound(event_id, theme);
            if (resolved) {
                play_file(resolved, callback, id, userdata);
                free(resolved);
                return 0;
            }
        }
        /* Nothing to play — still call callback */
        play_file(NULL, callback, id, userdata);
        return 0;
    }

    play_file(filename, callback, id, userdata);
    return 0;
}

/*
 * Pulse driver symbols — LTX-prefixed to shadow libcanberra-pulse.so
 */

__attribute__((visibility("default")))
int libcanberra_pulse_LTX_pulse_driver_open(void *context) { (void)context; return 0; }

__attribute__((visibility("default")))
int libcanberra_pulse_LTX_pulse_driver_destroy(void *context) { (void)context; return 0; }

__attribute__((visibility("default")))
int libcanberra_pulse_LTX_pulse_driver_change_device(void *context, void *device) {
    (void)context; (void)device; return 0;
}

__attribute__((visibility("default")))
int libcanberra_pulse_LTX_pulse_driver_change_props(void *context, void *proplist) {
    (void)context; (void)proplist; return 0;
}

__attribute__((visibility("default")))
int libcanberra_pulse_LTX_pulse_driver_play(
    void *context, unsigned int id, void *proplist,
    void *callback, void *userdata)
{
    return driver_play(context, id, proplist, callback, userdata);
}

__attribute__((visibility("default")))
int libcanberra_pulse_LTX_pulse_driver_cancel(void *context, unsigned int id) {
    (void)context; (void)id; return 0;
}

__attribute__((visibility("default")))
int libcanberra_pulse_LTX_pulse_driver_cache(void *context, void *proplist) {
    (void)context; (void)proplist; return 0;
}

__attribute__((visibility("default")))
int libcanberra_pulse_LTX_pulse_driver_playing(void *context, unsigned int id, int *playing) {
    (void)context; (void)id;
    if (playing) *playing = 0;
    return 0;
}

/* Unprefixed pulse symbols as fallback */
__attribute__((visibility("default")))
int pulse_driver_open(void *context) { (void)context; return 0; }

__attribute__((visibility("default")))
int pulse_driver_destroy(void *context) { (void)context; return 0; }

__attribute__((visibility("default")))
int pulse_driver_change_device(void *context, void *device) {
    (void)context; (void)device; return 0;
}

__attribute__((visibility("default")))
int pulse_driver_change_props(void *context, void *proplist) {
    (void)context; (void)proplist; return 0;
}

__attribute__((visibility("default")))
int pulse_driver_play(
    void *context, unsigned int id, void *proplist,
    void *callback, void *userdata)
{
    return driver_play(context, id, proplist, callback, userdata);
}

__attribute__((visibility("default")))
int pulse_driver_cancel(void *context, unsigned int id) {
    (void)context; (void)id; return 0;
}

__attribute__((visibility("default")))
int pulse_driver_cache(void *context, void *proplist) {
    (void)context; (void)proplist; return 0;
}

__attribute__((visibility("default")))
int pulse_driver_playing(void *context, unsigned int id, int *playing) {
    (void)context; (void)id;
    if (playing) *playing = 0;
    return 0;
}

/*
 * ALSA driver symbols — LTX-prefixed to shadow libcanberra-alsa.so
 */

__attribute__((visibility("default")))
int libcanberra_alsa_LTX_alsa_driver_open(void *context) { (void)context; return 0; }

__attribute__((visibility("default")))
int libcanberra_alsa_LTX_alsa_driver_destroy(void *context) { (void)context; return 0; }

__attribute__((visibility("default")))
int libcanberra_alsa_LTX_alsa_driver_change_device(void *context, void *device) {
    (void)context; (void)device; return 0;
}

__attribute__((visibility("default")))
int libcanberra_alsa_LTX_alsa_driver_change_props(void *context, void *proplist) {
    (void)context; (void)proplist; return 0;
}

__attribute__((visibility("default")))
int libcanberra_alsa_LTX_alsa_driver_play(
    void *context, unsigned int id, void *proplist,
    void *callback, void *userdata)
{
    return driver_play(context, id, proplist, callback, userdata);
}

__attribute__((visibility("default")))
int libcanberra_alsa_LTX_alsa_driver_cancel(void *context, unsigned int id) {
    (void)context; (void)id; return 0;
}

__attribute__((visibility("default")))
int libcanberra_alsa_LTX_alsa_driver_cache(void *context, void *proplist) {
    (void)context; (void)proplist; return 0;
}

__attribute__((visibility("default")))
int libcanberra_alsa_LTX_alsa_driver_playing(void *context, unsigned int id, int *playing) {
    (void)context; (void)id;
    if (playing) *playing = 0;
    return 0;
}
