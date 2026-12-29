#include "s3e_host_internal.h"
#include "mod_runtime.h"
#include "native_input.h"

#include "test_support.h"
#include "guest_memory.h"

#include <dirent.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

char *test_temp_dir(char *out, size_t size, const char *name) {
    const char *base = getenv("TEMP");
    base = base ? base : getenv("TMP");
    base = base ? base : getenv("TMPDIR");
    snprintf(out, size, "%s/%s.XXXXXX", base ? base : "/tmp", name);
    return mkdtemp(out);
}

void test_remove_tree(const char *path) {
    DIR *dir = opendir(path);
    if (dir) {
        struct dirent *entry;
        while ((entry = readdir(dir)) != NULL) {
            if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) {
                continue;
            }
            char child[1200];
            snprintf(child, sizeof(child), "%s/%s", path, entry->d_name);
            struct stat info;
            if (stat(child, &info) == 0 && S_ISDIR(info.st_mode)) {
                test_remove_tree(child);
            } else {
                remove(child);
            }
        }
        closedir(dir);
    }
    rmdir(path);
}

/* Tests call the "guest" callbacks natively. In guest-base builds the client hands them guest
 * addresses (offsets into the guest space): turn those back into host pointers, as the game's
 * own code would read them through the space. Small values (handles, flags) pass unchanged. */
uint32_t s3e_guest_call(uint32_t fn, int argc, ...) {
    uintptr_t a[6] = {0};
    va_list ap;
    va_start(ap, argc);
    for (int i = 0; i < argc && i < 6; ++i) {
        a[i] = (uintptr_t)GUEST_POINTER(va_arg(ap, uint32_t));
    }
    va_end(ap);
    typedef uint32_t (*native6_fn)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);
    return ((native6_fn)GUEST_POINTER(fn))(a[0], a[1], a[2], a[3], a[4], a[5]);
}

__attribute__((weak)) void present_rect(int32_t width, int32_t height, int32_t *rect) {
    rect[0] = 0;
    rect[1] = 0;
    rect[2] = width;
    rect[3] = height;
}

__attribute__((weak)) int32_t s3eDeviceRequestQuit(void) {
    return 0;
}

/* Mod runtime hooks used by s3e_input.c; tests run without mods. */
__attribute__((weak)) void overlay_event(const struct overlay_event *event) {
    (void)event;
}

__attribute__((weak)) bool overlay_wants_text_input(void) {
    return false;
}

__attribute__((weak)) bool overlay_capturing(void) {
    return false;
}

__attribute__((weak)) bool overlay_point_clickable(float x, float y) {
    (void)x;
    (void)y;
    return false;
}

__attribute__((weak)) bool lua_runtime_key(const char *name, bool down, bool repeat) {
    (void)name;
    (void)down;
    (void)repeat;
    return false;
}

__attribute__((weak)) int egl_backend_drawable_size(int *width, int *height) {
    (void)width;
    (void)height;
    return 0;
}

/* Native controls need the game; tests use the touchpad path. */
__attribute__((weak)) bool native_input_available(void) {
    return false;
}

__attribute__((weak)) enum native_match native_input_match(void) {
    return NATIVE_MATCH_NONE;
}

__attribute__((weak)) void native_input_look(float dx, float dy) {
    (void)dx;
    (void)dy;
}

__attribute__((weak)) void native_input_controller_look(float rx, float ry, uint64_t dt_ms) {
    (void)rx;
    (void)ry;
    (void)dt_ms;
}

__attribute__((weak)) void native_input_move(float x, float y, bool sprint) {
    (void)x;
    (void)y;
    (void)sprint;
}

__attribute__((weak)) void native_input_controller_move(float x, float y, bool sprint) {
    (void)x;
    (void)y;
    (void)sprint;
}

__attribute__((weak)) void native_input_action(enum native_action action, bool down) {
    (void)action;
    (void)down;
}

__attribute__((weak)) void native_input_release(void) {}

__attribute__((weak)) bool lua_runtime_action(const char *name, bool down) {
    (void)name;
    (void)down;
    return false;
}

__attribute__((weak)) int native_input_action_from_name(const char *name) {
    (void)name;
    return -1;
}

__attribute__((weak)) void native_input_send(enum native_action action, bool down) {
    (void)action;
    (void)down;
}

__attribute__((weak)) bool native_input_action_down(enum native_action action) {
    (void)action;
    return false;
}

__attribute__((weak)) bool native_input_aiming(void) {
    return false;
}

__attribute__((weak)) bool native_input_reloading(void) {
    return false;
}

__attribute__((weak)) void native_input_test_move(bool on, float x, float y) {
    (void)on;
    (void)x;
    (void)y;
}

/* No CPU in these tests: host functions are called directly, at their own address. */
uint32_t arm_emu_guest_fn(const void *fn) {
    return (uint32_t)(uintptr_t)fn;
}

void test_sleep_ms(int ms) {
#if defined(_WIN32)
    Sleep((DWORD)ms);
#else
    struct timespec wait = {ms / 1000, (long)(ms % 1000) * 1000000L};
    nanosleep(&wait, NULL);
#endif
}
