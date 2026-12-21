#ifndef BOZ_GFX_DRIVER_H
#define BOZ_GFX_DRIVER_H

/* Abstract Client-Data-GPU contract for optional graphics drivers (e.g. libboz_glshim).
 *
 * The client loads the driver dynamically ONLY when Experimental Graphics is enabled.
 * All GL symbol resolution, logging, and external texture/PBR pack lookup flow through
 * this versioned C ABI so the driver stays decoupled from client internals and mod layout. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BOZ_GFX_DRIVER_ABI_VERSION 1u
#define BOZ_GFX_DRIVER_ENTRY_NAME "boz_gfx_driver_create"

#if defined(_WIN32)
#define BOZ_GFX_EXPORT __declspec(dllexport)
#else
#define BOZ_GFX_EXPORT __attribute__((visibility("default")))
#endif

enum boz_gfx_log_level {
    BOZ_GFX_LOG_INFO = 0,
    BOZ_GFX_LOG_WARN = 1,
    BOZ_GFX_LOG_ERROR = 2,
};

/* Services provided by the client runtime to the graphics driver. */
struct boz_gfx_host_api {
    uint32_t abi_version;
    uint32_t struct_size;
    const char *gfx_tier; /* "auto", "high", or "perf" */

    /* Resolves a GL function pointer from the underlying EGL/WGL/GLX/ANGLE/Mesa driver,
     * bypassing the shim so the driver never recurses into itself. */
    void *(*resolve_real_gl)(const char *symbol);

    /* Emits a formatted driver log message to the client's log stream. */
    void (*log_msg)(int level, const char *fmt, ...);

    /* Data contract: locates an optional texture override or companion map file (e.g.
     * "<hash>.png", "<hash>_n.png", "<hash>_s.png") across active mod/data packs in
     * priority order. Returns true and writes a NUL-terminated path into out_path on hit. */
    bool (*find_texture_file)(const char *filename, char *out_path, size_t out_size);

    /* Queries the current drawable surface dimensions in pixels (returns non-zero on success). */
    int (*get_drawable_size)(int *width, int *height);
};

/* Interface implemented and returned by the graphics driver plugin. */
struct boz_gfx_driver_api {
    uint32_t abi_version;
    uint32_t struct_size;
    const char *name;

    /* Returns a shim-intercepted GL function pointer for symbol, or NULL to pass through
     * directly to the underlying GL driver. */
    void *(*lookup_gl)(const char *symbol);

    /* Optional end-of-frame hook called after buffer swap to reset per-frame pass state
     * and resynchronize cached GL state with the underlying driver. May be NULL. */
    void (*on_frame_end)(void);

    /* Optional teardown hook called during client shutdown. May be NULL. */
    void (*shutdown)(void);
};

typedef bool (*boz_gfx_driver_create_fn)(const struct boz_gfx_host_api *host,
                                         struct boz_gfx_driver_api *out_driver);

#ifdef __cplusplus
}
#endif

#endif
