#ifndef CLIENT_CONFIG_H
#define CLIENT_CONFIG_H

#include <stdbool.h>
#include <stdlib.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Reads <root>/client.ini (writing a default one if missing) into the BOZ_* settings. */
void client_config_load(const char *root);
/* Reads this file instead of <root>/client.ini (BOZ Test runs; NULL: the default). */
void client_config_set_path(const char *path);

/* A raw value from the [keys] section, or NULL when the file does not set it. */
const char *client_config_key_binding(const char *action);

/* A raw value from the [controller] section for a button action, or NULL when unset. */
const char *client_config_controller_binding(const char *action);

/* The raw [mods] order and disabled lists (comma-separated mod ids); empty when unset. */
const char *client_config_mods_order(void);
const char *client_config_mods_disabled(void);

/* The [keys] actions in the order the input code numbers them: name in client.ini, the
 * launcher's label, the default keys, and the comment written above it (or NULL). */
struct client_binding {
    const char *action;
    const char *label;
    const char *defaults;
    const char *comment;
};
extern const struct client_binding CLIENT_BINDINGS[];
extern const int CLIENT_BINDING_COUNT;

/* The [controller] button actions in the order the input code numbers them. */
extern const struct client_binding CLIENT_CONTROLLER_BINDINGS[];
extern const int CLIENT_CONTROLLER_BINDING_COUNT;

/* [display] fov: the game's own field-of-view number (50 in most maps). */
enum { FOV_MIN = 20, FOV_MAX = 140, FOV_GAME_DEFAULT = 50 };

/* True for a whole or decimal number in FOV_MIN..FOV_MAX; *out gets it. */
static inline bool fov_parse(const char *text, float *out) {
    if (!text || !text[0]) {
        return false;
    }
    char *end = NULL;
    double value = strtod(text, &end);
    if (end == text || *end || value < (double)(int)FOV_MIN || value > (double)(int)FOV_MAX) {
        return false;
    }
    *out = (float)value;
    return true;
}

/* Writes the commented default client.ini to path. */
bool client_config_write_default(const char *path);

#ifdef __cplusplus
}
#endif

#endif
