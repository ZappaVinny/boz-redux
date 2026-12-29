#include "s3e_host_internal.h"

#include "client_config.h"
#include "mod_runtime.h"
#include "native_input.h"
#include "touch_screen.h"

#include <strings.h>

#define ARRAY_SIZE(array) (sizeof(array) / sizeof((array)[0]))

enum {
    SDL_INIT_JOYSTICK = 0x00000200u,
    SDL_INIT_GAMECONTROLLER = 0x00002000u,
    SDL_FIRSTEVENT = 0,
    SDL_LASTEVENT = 0xffff,
};

enum {
    SDL_BUTTON_A = 0,
    SDL_BUTTON_B = 1,
    SDL_BUTTON_X = 2,
    SDL_BUTTON_Y = 3,
    SDL_BUTTON_BACK = 4,
    SDL_BUTTON_START = 6,
    SDL_BUTTON_LEFTSTICK = 7,
    SDL_BUTTON_RIGHTSTICK = 8,
    SDL_BUTTON_LEFTSHOULDER = 9,
    SDL_BUTTON_RIGHTSHOULDER = 10,
    SDL_BUTTON_DPAD_UP = 11,
    SDL_BUTTON_DPAD_DOWN = 12,
    SDL_BUTTON_DPAD_LEFT = 13,
    SDL_BUTTON_DPAD_RIGHT = 14,
};

enum {
    SDL_AXIS_LEFTX = 0,
    SDL_AXIS_LEFTY = 1,
    SDL_AXIS_RIGHTX = 2,
    SDL_AXIS_RIGHTY = 3,
    SDL_AXIS_TRIGGERLEFT = 4,
    SDL_AXIS_TRIGGERRIGHT = 5,
};

enum {
    SDL_HAT_UP = 0x01,
    SDL_HAT_RIGHT = 0x02,
    SDL_HAT_DOWN = 0x04,
    SDL_HAT_LEFT = 0x08,
};

enum {
    POINTER_STATE_UP = 0,
    POINTER_STATE_DOWN = 1,
    POINTER_STATE_PRESSED = 2,
    POINTER_STATE_RELEASED = 4,
};

enum {
    KEY_STATE_DOWN = 1,
    KEY_STATE_PRESSED = 2,
    KEY_STATE_RELEASED = 4,
};

enum {
    BINDING_KEY_SHOOT = 8,
    BINDING_KEY_CHANGE_WEAPON = 14,
    BINDING_KEY_CROUCH_PRONE = 48,
    BINDING_KEY_RELOAD = 40,
    BINDING_KEY_MELEE = 44,
    BINDING_KEY_ALTERNATE_FIRE = 18,
    BINDING_KEY_AIM = 100,
    BINDING_KEY_THROW_GRENADE = 29,
    BINDING_KEY_TACTICAL_GRENADE = 42,
    BINDING_KEY_ACTION_SPRINT = 28,
    BINDING_KEY_TOGGLE_FREE_MODE = 39,
    XPERIA_KEY_ALTERNATE_FIRE = 9,
    XPERIA_KEY_TACTICAL_GRENADE = 10,
    XPERIA_KEY_CHANGE_WEAPON = 11,
    XPERIA_KEY_CROUCH_PRONE = 12,
    XPERIA_KEY_AIM = 74,
    XPERIA_KEY_SHOOT = 75,
    XPERIA_KEY_ACTION_SPRINT = 78,
    XPERIA_KEY_MELEE = 89,
    XPERIA_KEY_THROW_GRENADE = 90,
    XPERIA_KEY_RELOAD = 126,
    XPERIA_KEY_PAUSE = 72,
    S3E_KEY_ABS_GAME_A = 200,
    S3E_KEY_ABS_GAME_B = 201,
    S3E_KEY_ABS_GAME_C = 202,
    S3E_KEY_ABS_GAME_D = 203,
    S3E_KEY_ABS_UP = 204,
    S3E_KEY_ABS_DOWN = 205,
    S3E_KEY_ABS_LEFT = 206,
    S3E_KEY_ABS_RIGHT = 207,
    S3E_KEY_ABS_OK = 208,
    S3E_KEY_ABS_ASK = 209,
    S3E_KEY_ABS_BSK = 210,
};

enum {
    KEYBOARD_KEY_COUNT = 256,
    TOUCHPAD_COUNT = 2,
    CONTROLLER_RESCAN_MS = 1000,
    AXIS_DEADZONE = 9000,
    XPERIA_AXIS_DEADZONE = 6000,
    TRIGGER_PRESS_THRESHOLD = 16384,
    TRIGGER_RELEASE_THRESHOLD = 12288,
};

enum trigger_id {
    TRIGGER_LEFT,
    TRIGGER_RIGHT,
    TRIGGER_COUNT,
};

enum {
    S3E_TOUCHPAD_RELEASED = 0,
    S3E_TOUCHPAD_PRESSED = 1,
};

struct key_map {
    const uint32_t *keys;
    size_t key_count;
};

struct sdl_input_api {
    int (*InitSubSystem)(uint32_t flags);
    void (*QuitSubSystem)(uint32_t flags);
    void (*PumpEvents)(void);
    void (*FlushEvents)(uint32_t min_type, uint32_t max_type);
    int (*NumJoysticks)(void);
    int (*IsGameController)(int joystick_index);
    const char *(*JoystickNameForIndex)(int joystick_index);
    const char *(*GameControllerNameForIndex)(int joystick_index);
    void *(*GameControllerOpen)(int joystick_index);
    void (*GameControllerClose)(void *gamecontroller);
    int (*GameControllerGetAttached)(void *gamecontroller);
    void *(*GameControllerGetJoystick)(void *gamecontroller);
    int (*JoystickNumHats)(void *joystick);
    uint8_t (*JoystickGetHat)(void *joystick, int hat);
    void (*GameControllerUpdate)(void);
    int16_t (*GameControllerGetAxis)(void *gamecontroller, int axis);
    uint8_t (*GameControllerGetButton)(void *gamecontroller, int button);
    const char *(*GetError)(void);
    uint32_t (*GetMouseState)(int *x, int *y);
    uint32_t (*GetRelativeMouseState)(int *x, int *y);
    const uint8_t *(*GetKeyboardState)(int *count);
    int (*SetRelativeMouseMode)(int enabled);
    void *(*GetMouseFocus)(void);
    void *(*GetKeyboardFocus)(void);
    int (*GetScancodeFromName)(const char *name);
    uint32_t (*GetWindowFlags)(void *window);
    int (*SetWindowFullscreen)(void *window, uint32_t flags);
    void (*GetWindowSize)(void *window, int *w, int *h);
    int (*HasEvent)(uint32_t type);
    int (*PollEvent)(void *event);
    const char *(*GetScancodeName)(int scancode);
    void (*StartTextInput)(void);
    void (*StopTextInput)(void);
    int (*GetDisplayDPI)(int display, float *ddpi, float *hdpi, float *vdpi);
};

static const uint32_t KEY_ACTION[] = {XPERIA_KEY_ACTION_SPRINT};
static const uint32_t KEY_RELOAD[] = {XPERIA_KEY_RELOAD};
static const uint32_t KEY_MELEE[] = {XPERIA_KEY_MELEE};
static const uint32_t KEY_GRENADE[] = {XPERIA_KEY_THROW_GRENADE};
static const uint32_t KEY_AIM[] = {XPERIA_KEY_AIM};
static const uint32_t KEY_SHOOT[] = {XPERIA_KEY_SHOOT};
static const uint32_t KEY_TACTICAL[] = {XPERIA_KEY_TACTICAL_GRENADE};
static const uint32_t KEY_CROUCH[] = {XPERIA_KEY_CROUCH_PRONE};
static const uint32_t KEY_ALT_FIRE[] = {XPERIA_KEY_ALTERNATE_FIRE};
static const uint32_t KEY_CHANGE_WEAPON[] = {XPERIA_KEY_CHANGE_WEAPON};
static const uint32_t KEY_START[] = {XPERIA_KEY_PAUSE};

#define KEY_MAP(keys) {keys, ARRAY_SIZE(keys)}

static const struct key_map KEYMAP_ACTION = KEY_MAP(KEY_ACTION);
static const struct key_map KEYMAP_RELOAD = KEY_MAP(KEY_RELOAD);
static const struct key_map KEYMAP_MELEE = KEY_MAP(KEY_MELEE);
static const struct key_map KEYMAP_GRENADE = KEY_MAP(KEY_GRENADE);
static const struct key_map KEYMAP_AIM = KEY_MAP(KEY_AIM);
static const struct key_map KEYMAP_SHOOT = KEY_MAP(KEY_SHOOT);
static const struct key_map KEYMAP_TACTICAL = KEY_MAP(KEY_TACTICAL);
static const struct key_map KEYMAP_CROUCH = KEY_MAP(KEY_CROUCH);
static const struct key_map KEYMAP_ALT_FIRE = KEY_MAP(KEY_ALT_FIRE);
static const struct key_map KEYMAP_CHANGE_WEAPON = KEY_MAP(KEY_CHANGE_WEAPON);
static const struct key_map KEYMAP_START = KEY_MAP(KEY_START);

#undef KEY_MAP

static void *g_sdl2;
static struct sdl_input_api g_sdl;
static void *g_controller;
static void *g_joystick;
static int g_sdl_tried;
static int g_sdl_initialized;
static int g_input_pumping;
static int g_prev_select;
static int g_prev_a;
static int g_prev_ctrl_sprint;
static int g_ctrl_sprint_toggled;
static int g_ctrl_aim_engaged;
static uint64_t g_ctrl_aim_last_toggle_ms;
static uint64_t g_input_last_ms;
static uint64_t g_controller_scan_ms;
static int g_last_joystick_count = -1;
static uint8_t g_hat_mask;
static uint8_t g_trigger_down[TRIGGER_COUNT];

static uint8_t g_keyboard_live[KEYBOARD_KEY_COUNT];
static uint8_t g_keyboard_published[KEYBOARD_KEY_COUNT];

static int g_touchpad_active[TOUCHPAD_COUNT];
static int32_t g_touchpad_x[TOUCHPAD_COUNT];
static int32_t g_touchpad_y[TOUCHPAD_COUNT];
static uint8_t g_touchpad_state[TOUCHPAD_COUNT];

static int sdl_load_symbol(void **slot, const char *name) {
    *slot = plat_lib_symbol(g_sdl2, name);
    return *slot != NULL;
}

static void sdl_load_optional_symbol(void **slot, const char *name) {
    *slot = plat_lib_symbol(g_sdl2, name);
}

static const char *input_joystick_name(int index) {
    const char *name = NULL;
    if (g_sdl.GameControllerNameForIndex) {
        name = g_sdl.GameControllerNameForIndex(index);
    }
    if (!name && g_sdl.JoystickNameForIndex) {
        name = g_sdl.JoystickNameForIndex(index);
    }
    return name ? name : "unknown";
}

static void input_scan_controllers(void) {
    int count = g_sdl.NumJoysticks();
    int report = count != g_last_joystick_count;
    g_last_joystick_count = count;

    for (int i = 0; i < count; ++i) {
        if (!g_sdl.IsGameController(i)) {
            if (report) {
                fprintf(stderr, "[input] joystick %d (%s) has no SDL controller mapping\n", i,
                        input_joystick_name(i));
            }
            continue;
        }

        g_controller = g_sdl.GameControllerOpen(i);
        if (!g_controller) {
            if (report) {
                const char *error = g_sdl.GetError ? g_sdl.GetError() : NULL;
                fprintf(stderr, "[input] could not open controller %d (%s): %s\n", i,
                        input_joystick_name(i), error ? error : "unknown");
            }
            continue;
        }

        g_joystick =
            g_sdl.GameControllerGetJoystick ? g_sdl.GameControllerGetJoystick(g_controller) : NULL;
        fprintf(stderr, "[input] using controller %d (%s)\n", i, input_joystick_name(i));
        return;
    }
}

static void input_open(void) {
    if (g_sdl_tried) {
        return;
    }
    g_sdl_tried = 1;

    const char *names[] = {BOZ_LIB_SDL2, NULL};
    g_sdl2 = open_first(names);
    if (!g_sdl2) {
        return;
    }

    int ok = 1;
    ok &= sdl_load_symbol((void **)&g_sdl.InitSubSystem, "SDL_InitSubSystem");
    ok &= sdl_load_symbol((void **)&g_sdl.QuitSubSystem, "SDL_QuitSubSystem");
    ok &= sdl_load_symbol((void **)&g_sdl.PumpEvents, "SDL_PumpEvents");
    ok &= sdl_load_symbol((void **)&g_sdl.FlushEvents, "SDL_FlushEvents");
    ok &= sdl_load_symbol((void **)&g_sdl.NumJoysticks, "SDL_NumJoysticks");
    ok &= sdl_load_symbol((void **)&g_sdl.IsGameController, "SDL_IsGameController");
    sdl_load_optional_symbol((void **)&g_sdl.JoystickNameForIndex, "SDL_JoystickNameForIndex");
    sdl_load_optional_symbol((void **)&g_sdl.GameControllerNameForIndex,
                             "SDL_GameControllerNameForIndex");
    ok &= sdl_load_symbol((void **)&g_sdl.GameControllerOpen, "SDL_GameControllerOpen");
    ok &= sdl_load_symbol((void **)&g_sdl.GameControllerClose, "SDL_GameControllerClose");
    ok &=
        sdl_load_symbol((void **)&g_sdl.GameControllerGetAttached, "SDL_GameControllerGetAttached");
    sdl_load_optional_symbol((void **)&g_sdl.GameControllerGetJoystick,
                             "SDL_GameControllerGetJoystick");
    sdl_load_optional_symbol((void **)&g_sdl.JoystickNumHats, "SDL_JoystickNumHats");
    sdl_load_optional_symbol((void **)&g_sdl.JoystickGetHat, "SDL_JoystickGetHat");
    ok &= sdl_load_symbol((void **)&g_sdl.GameControllerUpdate, "SDL_GameControllerUpdate");
    ok &= sdl_load_symbol((void **)&g_sdl.GameControllerGetAxis, "SDL_GameControllerGetAxis");
    ok &= sdl_load_symbol((void **)&g_sdl.GameControllerGetButton, "SDL_GameControllerGetButton");
    sdl_load_optional_symbol((void **)&g_sdl.GetError, "SDL_GetError");
    sdl_load_optional_symbol((void **)&g_sdl.GetMouseState, "SDL_GetMouseState");
    sdl_load_optional_symbol((void **)&g_sdl.GetRelativeMouseState, "SDL_GetRelativeMouseState");
    sdl_load_optional_symbol((void **)&g_sdl.GetKeyboardState, "SDL_GetKeyboardState");
    sdl_load_optional_symbol((void **)&g_sdl.SetRelativeMouseMode, "SDL_SetRelativeMouseMode");
    sdl_load_optional_symbol((void **)&g_sdl.GetMouseFocus, "SDL_GetMouseFocus");
    sdl_load_optional_symbol((void **)&g_sdl.GetKeyboardFocus, "SDL_GetKeyboardFocus");
    sdl_load_optional_symbol((void **)&g_sdl.GetScancodeFromName, "SDL_GetScancodeFromName");
    sdl_load_optional_symbol((void **)&g_sdl.GetWindowFlags, "SDL_GetWindowFlags");
    sdl_load_optional_symbol((void **)&g_sdl.SetWindowFullscreen, "SDL_SetWindowFullscreen");
    sdl_load_optional_symbol((void **)&g_sdl.GetWindowSize, "SDL_GetWindowSize");
    sdl_load_optional_symbol((void **)&g_sdl.HasEvent, "SDL_HasEvent");
    sdl_load_optional_symbol((void **)&g_sdl.PollEvent, "SDL_PollEvent");
    sdl_load_optional_symbol((void **)&g_sdl.GetScancodeName, "SDL_GetScancodeName");
    sdl_load_optional_symbol((void **)&g_sdl.StartTextInput, "SDL_StartTextInput");
    sdl_load_optional_symbol((void **)&g_sdl.StopTextInput, "SDL_StopTextInput");
    sdl_load_optional_symbol((void **)&g_sdl.GetDisplayDPI, "SDL_GetDisplayDPI");
    if (!ok || g_sdl.InitSubSystem(SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER) != 0) {
        if (!ok) {
            fprintf(stderr, "[input] SDL2 controller symbols unavailable\n");
        } else if (g_sdl.GetError) {
            const char *error = g_sdl.GetError();
            fprintf(stderr, "[input] SDL_InitSubSystem failed: %s\n", error ? error : "unknown");
        }
        return;
    }
    g_sdl_initialized = 1;
}

static uint8_t input_current_hat_mask(void) {
    uint8_t mask = 0;
    if (!g_joystick || !g_sdl.JoystickNumHats || !g_sdl.JoystickGetHat) {
        return 0;
    }

    int count = g_sdl.JoystickNumHats(g_joystick);
    for (int i = 0; i < count; ++i) {
        mask |= g_sdl.JoystickGetHat(g_joystick, i);
    }
    return mask;
}

static int input_button(int button) {
    if (!g_controller || !g_sdl.GameControllerGetButton || button < 0) {
        return 0;
    }
    return g_sdl.GameControllerGetButton(g_controller, button) != 0;
}

static int32_t input_axis_raw(int axis) {
    if (!g_controller || !g_sdl.GameControllerGetAxis) {
        return 0;
    }
    return g_sdl.GameControllerGetAxis(g_controller, axis);
}

static int input_trigger(int axis, enum trigger_id trigger) {
    int32_t value = input_axis_raw(axis);
    if (g_trigger_down[trigger]) {
        if (value < TRIGGER_RELEASE_THRESHOLD) {
            g_trigger_down[trigger] = 0;
        }
    } else if (value > TRIGGER_PRESS_THRESHOLD) {
        g_trigger_down[trigger] = 1;
    }
    return g_trigger_down[trigger];
}

static int input_hat(uint8_t mask) {
    return (g_hat_mask & mask) != 0;
}

static int input_dpad_up(void) {
    return input_button(SDL_BUTTON_DPAD_UP) || input_hat(SDL_HAT_UP);
}

static int input_dpad_down(void) {
    return input_button(SDL_BUTTON_DPAD_DOWN) || input_hat(SDL_HAT_DOWN);
}

static int input_dpad_left(void) {
    return input_button(SDL_BUTTON_DPAD_LEFT) || input_hat(SDL_HAT_LEFT);
}

static int input_dpad_right(void) {
    return input_button(SDL_BUTTON_DPAD_RIGHT) || input_hat(SDL_HAT_RIGHT);
}

static int32_t input_axis_deadzone(int axis, int32_t deadzone) {
    int32_t value = input_axis_raw(axis);
    return value < -deadzone || value > deadzone ? value : 0;
}

static int32_t input_axis(int axis) {
    return input_axis_deadzone(axis, AXIS_DEADZONE);
}

static int32_t input_xperia_axis(int axis) {
    return input_axis_deadzone(axis, XPERIA_AXIS_DEADZONE);
}

/* Configurable controller bindings ([controller] in client.ini), matching
 * CLIENT_CONTROLLER_BINDINGS order in src/client_config.c. */
enum ctrl_bind_id {
    CTRL_BIND_SHOOT,
    CTRL_BIND_AIM,
    CTRL_BIND_USE,
    CTRL_BIND_RELOAD,
    CTRL_BIND_SPRINT,
    CTRL_BIND_MELEE,
    CTRL_BIND_SWITCH_WEAPON,
    CTRL_BIND_GRENADE,
    CTRL_BIND_TACTICAL,
    CTRL_BIND_CROUCH,
    CTRL_BIND_ALT_FIRE,
    CTRL_BIND_PAUSE,
    CTRL_BIND_CURSOR_TOGGLE,
    CTRL_BIND_COUNT,
};

enum {
    CTRL_TOKEN_A = 1u << 0,
    CTRL_TOKEN_B = 1u << 1,
    CTRL_TOKEN_X = 1u << 2,
    CTRL_TOKEN_Y = 1u << 3,
    CTRL_TOKEN_LB = 1u << 4,
    CTRL_TOKEN_RB = 1u << 5,
    CTRL_TOKEN_LT = 1u << 6,
    CTRL_TOKEN_RT = 1u << 7,
    CTRL_TOKEN_L3 = 1u << 8,
    CTRL_TOKEN_R3 = 1u << 9,
    CTRL_TOKEN_DPAD_UP = 1u << 10,
    CTRL_TOKEN_DPAD_DOWN = 1u << 11,
    CTRL_TOKEN_DPAD_LEFT = 1u << 12,
    CTRL_TOKEN_DPAD_RIGHT = 1u << 13,
    CTRL_TOKEN_START = 1u << 14,
    CTRL_TOKEN_BACK = 1u << 15,
};

static uint32_t g_ctrl_masks[CTRL_BIND_COUNT];
static int g_ctrl_bindings_loaded;
static int32_t g_ctrl_deadzone = 5900; /* 18% of 32767 */
static int g_ctrl_sprint_toggle = 1;
static int g_ctrl_hold_aim = 1;

static uint32_t parse_ctrl_token(const char *token) {
    if (!strcasecmp(token, "A") || !strcasecmp(token, "Cross")) return CTRL_TOKEN_A;
    if (!strcasecmp(token, "B") || !strcasecmp(token, "Circle")) return CTRL_TOKEN_B;
    if (!strcasecmp(token, "X") || !strcasecmp(token, "Square")) return CTRL_TOKEN_X;
    if (!strcasecmp(token, "Y") || !strcasecmp(token, "Triangle")) return CTRL_TOKEN_Y;
    if (!strcasecmp(token, "LB") || !strcasecmp(token, "L1") ||
        !strcasecmp(token, "LeftShoulder")) return CTRL_TOKEN_LB;
    if (!strcasecmp(token, "RB") || !strcasecmp(token, "R1") ||
        !strcasecmp(token, "RightShoulder")) return CTRL_TOKEN_RB;
    if (!strcasecmp(token, "LT") || !strcasecmp(token, "L2") ||
        !strcasecmp(token, "LeftTrigger")) return CTRL_TOKEN_LT;
    if (!strcasecmp(token, "RT") || !strcasecmp(token, "R2") ||
        !strcasecmp(token, "RightTrigger")) return CTRL_TOKEN_RT;
    if (!strcasecmp(token, "L3") || !strcasecmp(token, "LS") ||
        !strcasecmp(token, "LeftStick")) return CTRL_TOKEN_L3;
    if (!strcasecmp(token, "R3") || !strcasecmp(token, "RS") ||
        !strcasecmp(token, "RightStick")) return CTRL_TOKEN_R3;
    if (!strcasecmp(token, "DPadUp") || !strcasecmp(token, "D-Pad Up") ||
        !strcasecmp(token, "Up")) return CTRL_TOKEN_DPAD_UP;
    if (!strcasecmp(token, "DPadDown") || !strcasecmp(token, "D-Pad Down") ||
        !strcasecmp(token, "Down")) return CTRL_TOKEN_DPAD_DOWN;
    if (!strcasecmp(token, "DPadLeft") || !strcasecmp(token, "D-Pad Left") ||
        !strcasecmp(token, "Left")) return CTRL_TOKEN_DPAD_LEFT;
    if (!strcasecmp(token, "DPadRight") || !strcasecmp(token, "D-Pad Right") ||
        !strcasecmp(token, "Right")) return CTRL_TOKEN_DPAD_RIGHT;
    if (!strcasecmp(token, "Start") || !strcasecmp(token, "Menu")) return CTRL_TOKEN_START;
    if (!strcasecmp(token, "Back") || !strcasecmp(token, "Select") ||
        !strcasecmp(token, "View")) return CTRL_TOKEN_BACK;
    return 0;
}

static void parse_ctrl_binding(enum ctrl_bind_id id, const char *text) {
    uint32_t mask = 0;
    if (!text || !*text || !strcasecmp(text, "None")) {
        g_ctrl_masks[id] = 0;
        return;
    }
    char copy[128];
    snprintf(copy, sizeof(copy), "%s", text);
    char *cursor = copy;
    while (cursor) {
        char *comma = strchr(cursor, ',');
        if (comma) {
            *comma = '\0';
        }
        char *item = cursor;
        cursor = comma ? comma + 1 : NULL;
        while (*item == ' ' || *item == '\t') {
            ++item;
        }
        char *end = item + strlen(item);
        while (end > item && (end[-1] == ' ' || end[-1] == '\t')) {
            *--end = '\0';
        }
        if (!*item || !strcasecmp(item, "None")) {
            continue;
        }
        uint32_t bit = parse_ctrl_token(item);
        if (bit) {
            mask |= bit;
        } else {
            fprintf(stderr, "[input] unknown controller button \"%s\" for %s\n", item,
                    CLIENT_CONTROLLER_BINDINGS[id].action);
        }
    }
    g_ctrl_masks[id] = mask;
}

static void load_controller_bindings(void) {
    if (g_ctrl_bindings_loaded) {
        return;
    }
    g_ctrl_bindings_loaded = 1;
    for (int id = 0; id < CTRL_BIND_COUNT && id < CLIENT_CONTROLLER_BINDING_COUNT; ++id) {
        const char *configured =
            client_config_controller_binding(CLIENT_CONTROLLER_BINDINGS[id].action);
        parse_ctrl_binding((enum ctrl_bind_id)id,
                           configured ? configured : CLIENT_CONTROLLER_BINDINGS[id].defaults);
    }
    const char *dz = getenv("BOZ_CTRL_DEADZONE");
    if (dz && dz[0]) {
        int pct = atoi(dz);
        if (pct < 5) pct = 5;
        if (pct > 40) pct = 40;
        g_ctrl_deadzone = (int32_t)(pct * 32767 / 100);
    }
    const char *st = getenv("BOZ_CTRL_SPRINT_TOGGLE");
    if (st && st[0]) {
        g_ctrl_sprint_toggle = strcmp(st, "0") != 0 && strcasecmp(st, "false") != 0;
    }
    const char *ha = getenv("BOZ_CTRL_HOLD_AIM");
    if (ha && ha[0]) {
        g_ctrl_hold_aim = strcmp(ha, "0") != 0 && strcasecmp(ha, "false") != 0;
    }
}

static uint32_t ctrl_current_mask(void) {
    uint32_t mask = 0;
    if (input_button(SDL_BUTTON_A)) mask |= CTRL_TOKEN_A;
    if (input_button(SDL_BUTTON_B)) mask |= CTRL_TOKEN_B;
    if (input_button(SDL_BUTTON_X)) mask |= CTRL_TOKEN_X;
    if (input_button(SDL_BUTTON_Y)) mask |= CTRL_TOKEN_Y;
    if (input_button(SDL_BUTTON_LEFTSHOULDER)) mask |= CTRL_TOKEN_LB;
    if (input_button(SDL_BUTTON_RIGHTSHOULDER)) mask |= CTRL_TOKEN_RB;
    if (input_trigger(SDL_AXIS_TRIGGERLEFT, TRIGGER_LEFT)) mask |= CTRL_TOKEN_LT;
    if (input_trigger(SDL_AXIS_TRIGGERRIGHT, TRIGGER_RIGHT)) mask |= CTRL_TOKEN_RT;
    if (input_button(SDL_BUTTON_LEFTSTICK)) mask |= CTRL_TOKEN_L3;
    if (input_button(SDL_BUTTON_RIGHTSTICK)) mask |= CTRL_TOKEN_R3;
    if (input_dpad_up()) mask |= CTRL_TOKEN_DPAD_UP;
    if (input_dpad_down()) mask |= CTRL_TOKEN_DPAD_DOWN;
    if (input_dpad_left()) mask |= CTRL_TOKEN_DPAD_LEFT;
    if (input_dpad_right()) mask |= CTRL_TOKEN_DPAD_RIGHT;
    if (input_button(SDL_BUTTON_START)) mask |= CTRL_TOKEN_START;
    if (input_button(SDL_BUTTON_BACK)) mask |= CTRL_TOKEN_BACK;
    return mask;
}

static int ctrl_action_down(uint32_t current_mask, enum ctrl_bind_id id) {
    return (current_mask & g_ctrl_masks[id]) != 0;
}

/* Rescaled analog axis in [-1.0, 1.0] with smooth zero start right outside the deadzone. */
static float input_axis_normalized(int axis) {
    int32_t raw = input_axis_raw(axis);
    int32_t dz = g_ctrl_deadzone;
    int32_t mag = raw < 0 ? -raw : raw;
    if (mag <= dz) {
        return 0.0f;
    }
    if (mag > 32767) {
        mag = 32767;
    }
    float scaled = (float)(mag - dz) / (float)(32767 - dz);
    return raw < 0 ? -scaled : scaled;
}

static void ctrl_reset_sprint_toggle(void) {
    g_ctrl_sprint_toggled = 0;
    g_prev_ctrl_sprint = 0;
    g_ctrl_aim_engaged = 0;
    g_ctrl_aim_last_toggle_ms = 0;
}

/* Hold-to-ADS on top of the game's toggle-only aim action (action id 8):
 * - Pressing/holding Aim toggles into ADS when not aiming (and not reloading).
 * - Releasing Aim toggles back out of ADS if we entered ADS with the controller.
 * - Short debounce prevents double-toggling before WM_AIMING updates, and leaves
 *   on-screen touch ADS untouched when the controller Aim button wasn't used. */
static void ctrl_update_aim(int aim_down, uint64_t now) {
    if (!g_ctrl_hold_aim) {
        g_ctrl_aim_engaged = 0;
        native_input_action(NATIVE_AIM, aim_down != 0);
        return;
    }
    bool aiming = native_input_aiming();
    bool reloading = native_input_reloading();
    if (aim_down) {
        g_ctrl_aim_engaged = 1;
        if (!aiming && !reloading &&
            (!g_ctrl_aim_last_toggle_ms || now - g_ctrl_aim_last_toggle_ms >= 140)) {
            native_input_send(NATIVE_AIM, true);
            g_ctrl_aim_last_toggle_ms = now;
        }
    } else if (g_ctrl_aim_engaged) {
        if (aiming) {
            if (!g_ctrl_aim_last_toggle_ms || now - g_ctrl_aim_last_toggle_ms >= 80) {
                native_input_send(NATIVE_AIM, true);
                g_ctrl_aim_last_toggle_ms = now;
            }
        } else if (!g_ctrl_aim_last_toggle_ms || now - g_ctrl_aim_last_toggle_ms >= 140) {
            /* Either ADS already exited or reload/melee/swap canceled it. */
            g_ctrl_aim_engaged = 0;
        }
    }
}

static int ctrl_update_sprint(uint32_t mask, float ly_norm) {
    int sprint_btn = ctrl_action_down(mask, CTRL_BIND_SPRINT);
    int moving_forward = ly_norm < -0.35f;
    int cancel = ctrl_action_down(mask, CTRL_BIND_AIM) ||
                 ctrl_action_down(mask, CTRL_BIND_SHOOT) ||
                 ctrl_action_down(mask, CTRL_BIND_CROUCH);
    if (g_ctrl_sprint_toggle) {
        int pressed = sprint_btn && !g_prev_ctrl_sprint;
        g_prev_ctrl_sprint = sprint_btn;
        if (pressed) {
            if (g_ctrl_sprint_toggled) {
                g_ctrl_sprint_toggled = 0;
            } else if (moving_forward && !cancel) {
                g_ctrl_sprint_toggled = 1;
            }
        }
        if (!moving_forward || cancel) {
            g_ctrl_sprint_toggled = 0;
        }
        return g_ctrl_sprint_toggled;
    }
    g_prev_ctrl_sprint = sprint_btn;
    g_ctrl_sprint_toggled = 0;
    return sprint_btn && moving_forward && !cancel;
}

static int32_t window_width(void) {
    return g_surface.width > 0 ? (int32_t)g_surface.width : 640;
}

static int32_t window_height(void) {
    return g_surface.height > 0 ? (int32_t)g_surface.height : 480;
}

static int32_t clamp_value(int32_t value, int32_t upper_exclusive) {
    if (value < 0) {
        return 0;
    }
    if (value >= upper_exclusive) {
        return upper_exclusive - 1;
    }
    return value;
}

static int32_t clamp_pointer_x(int32_t x) {
    return clamp_value(x, window_width());
}

static int32_t clamp_pointer_y(int32_t y) {
    return clamp_value(y, window_height());
}

/* Touch screens: Marmalade calls every callback registered for an event, and the game registers
 * pointer events from two places (the touch manager, then the UI). The first registration of each
 * event stays in g_pointer_callbacks; later, different ones go here and are called after it. On
 * a PC the last registration replaces the earlier one, as before (the UI gets the mouse). */
enum { POINTER_EXTRA_CALLBACKS = 3 };
static struct callback_slot g_pointer_extra[4][POINTER_EXTRA_CALLBACKS];

static void pointer_call(struct callback_slot *slot, void *event, size_t size) {
    if (!slot->callback) {
        return;
    }
    uint32_t data = guest_block_in(event, size);
    s3e_guest_call(GUEST_ADDRESS(slot->callback), 2, data, S3E_GUEST_ARG(slot->user_data));
    guest_block_out(event, data, size);
}

static void pointer_dispatch(uint32_t id, void *event, size_t size) {
    if (id >= ARRAY_SIZE(g_pointer_callbacks)) {
        return;
    }
    pointer_call(&g_pointer_callbacks[id], event, size);
    for (int i = 0; i < POINTER_EXTRA_CALLBACKS; ++i) {
        pointer_call(&g_pointer_extra[id][i], event, size);
    }
}

static void touchpad_dispatch(uint32_t id, void *event, size_t size) {
    if (id >= ARRAY_SIZE(g_touchpad_callbacks)) {
        return;
    }
    struct callback_slot *slot = &g_touchpad_callbacks[id];
    if (!slot->callback) {
        return;
    }
    uint32_t data = guest_block_in(event, size);
    s3e_guest_call(GUEST_ADDRESS(slot->callback), 2, data, S3E_GUEST_ARG(slot->user_data));
    guest_block_out(event, data, size);
}

/* A finger's polled press and release, one per s3ePointerUpdate, so each lasts a whole frame (a
 * finger lands between the game's reads). The press comes one update after the finger lands: the
 * Flash menus press the button the pointer was already over, as a mouse always is. */
enum { TOUCH_QUEUE = 16, TOUCH_HOVER = 0 };
static uint8_t g_touch_queue[TOUCH_QUEUE];
static int g_touch_queue_count;

static void touch_queue_push(uint8_t state) {
    if (g_touch_queue_count < TOUCH_QUEUE) {
        g_touch_queue[g_touch_queue_count++] = state;
    }
}

static void pointer_set_down(int down) {
    if (down) {
        g_pointer_states[0] = g_pointer_down ? POINTER_STATE_DOWN : POINTER_STATE_PRESSED;
        g_pointer_down = 1;
    } else {
        g_pointer_states[0] = g_pointer_down ? POINTER_STATE_RELEASED : POINTER_STATE_UP;
        g_pointer_down = 0;
    }
}

static void pointer_clear_transitions(void) {
    for (size_t i = 0; i < sizeof(g_pointer_states); ++i) {
        if (g_pointer_states[i] == POINTER_STATE_PRESSED) {
            g_pointer_states[i] = POINTER_STATE_DOWN;
        } else if (g_pointer_states[i] == POINTER_STATE_RELEASED) {
            g_pointer_states[i] = POINTER_STATE_UP;
        }
    }
    for (size_t i = 0; i < ARRAY_SIZE(g_touchpad_state); ++i) {
        if (g_touchpad_state[i] == POINTER_STATE_PRESSED) {
            g_touchpad_state[i] = POINTER_STATE_DOWN;
        } else if (g_touchpad_state[i] == POINTER_STATE_RELEASED) {
            g_touchpad_state[i] = POINTER_STATE_UP;
        }
    }
    if (g_touch_queue_count) {
        if (g_touch_queue[0] != TOUCH_HOVER) {
            g_pointer_states[0] = g_touch_queue[0];
        }
        memmove(g_touch_queue, g_touch_queue + 1, (size_t)--g_touch_queue_count);
    }
}

static void pointer_dispatch_button(uint32_t button, int32_t pressed) {
    struct s3e_pointer_button_event event = {
        .button = (int32_t)button,
        .pressed = pressed,
        .x = g_pointer_x,
        .y = g_pointer_y,
    };
    struct s3e_pointer_touch_event touch_event = {
        .touch_id = (int32_t)button,
        .pressed = pressed,
        .x = g_pointer_x,
        .y = g_pointer_y,
    };
    if (getenv("BOZ_TRACE_INPUT")) {
        fprintf(stderr, "[input] pointer %u %s at %d,%d\n", button, pressed ? "down" : "up",
                g_pointer_x, g_pointer_y);
    }
    pointer_dispatch(0, &event, sizeof(event));
    pointer_dispatch(2, &touch_event, sizeof(touch_event));
}

static void pointer_dispatch_motion(void) {
    struct s3e_pointer_motion_event event = {
        .x = g_pointer_x,
        .y = g_pointer_y,
    };
    struct s3e_pointer_touch_motion_event touch_event = {
        .touch_id = 0,
        .x = g_pointer_x,
        .y = g_pointer_y,
    };
    pointer_dispatch(1, &event, sizeof(event));
    pointer_dispatch(3, &touch_event, sizeof(touch_event));
}

static void input_release_pointer(void) {
    if (g_pointer_down) {
        pointer_set_down(0);
        pointer_dispatch_button(0, 0);
    }
}

static void keyboard_dispatch_event(uint32_t key, int32_t pressed) {
    struct s3e_keyboard_event event = {
        .key = (int32_t)key,
        .pressed = pressed ? 1 : 0,
    };

    for (size_t i = 0; i < ARRAY_SIZE(g_keyboard_callbacks); ++i) {
        struct keyboard_callback_slot *slot = &g_keyboard_callbacks[i];
        if (slot->callback && slot->id == 0) {
            uint32_t data = guest_block_in(&event, sizeof(event));
            s3e_guest_call(GUEST_ADDRESS(slot->callback), 2, data, S3E_GUEST_ARG(slot->user_data));
            guest_block_out(&event, data, sizeof(event));
        }
    }
}

static void keyboard_set_key(uint32_t key, int down, int dispatch_callback) {
    if (key >= KEYBOARD_KEY_COUNT) {
        return;
    }

    int was_down = (g_keyboard_live[key] & KEY_STATE_DOWN) != 0;
    if (was_down == down) {
        return;
    }

    if (down) {
        g_keyboard_live[key] |= KEY_STATE_DOWN | KEY_STATE_PRESSED;
    } else {
        g_keyboard_live[key] &= (uint8_t)~KEY_STATE_DOWN;
        g_keyboard_live[key] |= KEY_STATE_RELEASED;
    }
    if (dispatch_callback) {
        keyboard_dispatch_event(key, down);
    }
}

static void keyboard_set_keys(const uint32_t *keys, size_t count, int down, int dispatch_callback) {
    for (size_t i = 0; i < count; ++i) {
        keyboard_set_key(keys[i], down, dispatch_callback);
    }
}

static void keyboard_publish(void) {
    memcpy(g_keyboard_published, g_keyboard_live, sizeof(g_keyboard_published));
    for (size_t key = 0; key < ARRAY_SIZE(g_keyboard_live); ++key) {
        g_keyboard_live[key] &= (uint8_t)~(KEY_STATE_PRESSED | KEY_STATE_RELEASED);
    }
}

static uint32_t keyboard_abs_target(uint32_t key) {
    switch (key) {
    case S3E_KEY_ABS_GAME_A:
        return BINDING_KEY_ACTION_SPRINT;
    case S3E_KEY_ABS_GAME_B:
        return BINDING_KEY_RELOAD;
    case S3E_KEY_ABS_GAME_C:
        return BINDING_KEY_THROW_GRENADE;
    case S3E_KEY_ABS_GAME_D:
        return BINDING_KEY_MELEE;
    case S3E_KEY_ABS_UP:
        return BINDING_KEY_TACTICAL_GRENADE;
    case S3E_KEY_ABS_DOWN:
        return BINDING_KEY_CROUCH_PRONE;
    case S3E_KEY_ABS_LEFT:
        return BINDING_KEY_ALTERNATE_FIRE;
    case S3E_KEY_ABS_RIGHT:
        return BINDING_KEY_CHANGE_WEAPON;
    case S3E_KEY_ABS_OK:
        return BINDING_KEY_ACTION_SPRINT;
    case S3E_KEY_ABS_ASK:
        return XPERIA_KEY_PAUSE;
    case S3E_KEY_ABS_BSK:
        return BINDING_KEY_RELOAD;
    default:
        return key;
    }
}

static void game_action_apply(int down, const struct key_map *keys) {
    keyboard_set_keys(keys->keys, keys->key_count, down, 1);
}

static void keyboard_release_all(void) {
    for (uint32_t key = 0; key < KEYBOARD_KEY_COUNT; ++key) {
        if (g_keyboard_live[key] & KEY_STATE_DOWN) {
            keyboard_set_key(key, 0, 1);
        }
    }
}

static void input_reset_triggers(void) {
    memset(g_trigger_down, 0, sizeof(g_trigger_down));
}

static void touchpad_dispatch_button(uint32_t id, int32_t pressed, int32_t x, int32_t y) {
    struct s3e_touchpad_button_event event = {
        .id = (int32_t)id,
        .pressed = pressed,
        .x = x,
        .y = y,
    };
    touchpad_dispatch(0, &event, sizeof(event));
}

static void touchpad_dispatch_motion(uint32_t id, int32_t x, int32_t y) {
    struct s3e_touchpad_motion_event event = {
        .id = (int32_t)id,
        .x = x,
        .y = y,
    };
    touchpad_dispatch(1, &event, sizeof(event));
}

static void touchpad_release(uint32_t id) {
    if (id >= TOUCHPAD_COUNT || !g_touchpad_active[id]) {
        return;
    }
    g_touchpad_active[id] = 0;
    g_touchpad_state[id] = POINTER_STATE_RELEASED;
    touchpad_dispatch_button(id, S3E_TOUCHPAD_RELEASED, g_touchpad_x[id], g_touchpad_y[id]);
}

static void touchpad_release_all(void) {
    for (uint32_t id = 0; id < TOUCHPAD_COUNT; ++id) {
        touchpad_release(id);
    }
}

static int32_t touchpad_x_from_axis(int32_t center, int32_t radius, int32_t axis) {
    return clamp_value(center + (int32_t)((int64_t)axis * radius / 32767), XPERIA_TOUCHPAD_WIDTH);
}

static int32_t touchpad_y_from_axis(int32_t center, int32_t radius, int32_t axis) {
    return clamp_value(center + (int32_t)((int64_t)axis * radius / 32767), XPERIA_TOUCHPAD_HEIGHT);
}

static void touchpad_update_stick(uint32_t id, int32_t x_axis, int32_t y_axis, int32_t center_x,
                                  int32_t center_y, int32_t radius_x, int32_t radius_y) {
    if (id >= TOUCHPAD_COUNT) {
        return;
    }

    if (!x_axis && !y_axis) {
        touchpad_release(id);
        return;
    }

    int32_t x = touchpad_x_from_axis(center_x, radius_x, x_axis);
    int32_t y = touchpad_y_from_axis(center_y, radius_y, y_axis);

    if (!g_touchpad_active[id]) {
        g_touchpad_active[id] = 1;
        g_touchpad_x[id] = x;
        g_touchpad_y[id] = y;
        g_touchpad_state[id] = POINTER_STATE_PRESSED;
        touchpad_dispatch_motion(id, x, y);
        touchpad_dispatch_button(id, S3E_TOUCHPAD_PRESSED, x, y);
        return;
    }

    if (g_touchpad_x[id] != x || g_touchpad_y[id] != y) {
        g_touchpad_x[id] = x;
        g_touchpad_y[id] = y;
        touchpad_dispatch_motion(id, g_touchpad_x[id], g_touchpad_y[id]);
    }
}

static void input_update_cursor(uint64_t dt) {
    int32_t x_axis = input_axis(SDL_AXIS_LEFTX);
    int32_t y_axis = input_axis(SDL_AXIS_LEFTY);
    if (input_dpad_left()) {
        x_axis = -32767;
    } else if (input_dpad_right()) {
        x_axis = 32767;
    }
    if (input_dpad_up()) {
        y_axis = -32767;
    } else if (input_dpad_down()) {
        y_axis = 32767;
    }
    if (x_axis || y_axis) {
        int32_t old_x = g_pointer_x;
        int32_t old_y = g_pointer_y;
        const int32_t x_speed = (int32_t)((int64_t)900 * window_width() / 640);
        const int32_t y_speed = (int32_t)((int64_t)900 * window_height() / 480);
        g_pointer_x = clamp_pointer_x(
            g_pointer_x + (int32_t)((int64_t)x_axis * (int64_t)dt * x_speed / 32767 / 1000));
        g_pointer_y = clamp_pointer_y(
            g_pointer_y + (int32_t)((int64_t)y_axis * (int64_t)dt * y_speed / 32767 / 1000));
        if (g_pointer_x != old_x || g_pointer_y != old_y) {
            pointer_dispatch_motion();
        }
    }

    int a = input_button(SDL_BUTTON_A);
    if (a != g_prev_a) {
        pointer_set_down(a);
        pointer_dispatch_button(0, a ? 1 : 0);
    }
    g_prev_a = a;
}

static void input_update_game_keys(uint32_t mask, int sprinting) {
    g_prev_a = input_button(SDL_BUTTON_A);

    game_action_apply(sprinting || ctrl_action_down(mask, CTRL_BIND_USE), &KEYMAP_ACTION);
    game_action_apply(ctrl_action_down(mask, CTRL_BIND_MELEE), &KEYMAP_MELEE);
    /* Never send XPERIA_KEY_RELOAD (126 = s3eKeyBack) in Android touch_screen_mode: the game
     * binds s3eKeyBack to DeviceBack (pause menu) on non-Xperia devices. */
    if (!touch_screen_mode()) {
        game_action_apply(ctrl_action_down(mask, CTRL_BIND_RELOAD), &KEYMAP_RELOAD);
    }
    game_action_apply(ctrl_action_down(mask, CTRL_BIND_TACTICAL), &KEYMAP_TACTICAL);
    game_action_apply(ctrl_action_down(mask, CTRL_BIND_GRENADE), &KEYMAP_GRENADE);
    game_action_apply(ctrl_action_down(mask, CTRL_BIND_AIM), &KEYMAP_AIM);
    game_action_apply(ctrl_action_down(mask, CTRL_BIND_SHOOT), &KEYMAP_SHOOT);
    game_action_apply(ctrl_action_down(mask, CTRL_BIND_PAUSE), &KEYMAP_START);
    game_action_apply(ctrl_action_down(mask, CTRL_BIND_CROUCH), &KEYMAP_CROUCH);
    game_action_apply(ctrl_action_down(mask, CTRL_BIND_ALT_FIRE), &KEYMAP_ALT_FIRE);
    game_action_apply(ctrl_action_down(mask, CTRL_BIND_SWITCH_WEAPON), &KEYMAP_CHANGE_WEAPON);
}

/* Zombies match controller update through native_input: direct yaw/pitch with custom launcher
 * sensitivity, direct SendAnalogStick with console-style L3 toggle sprint, and direct
 * OnInputAction / ON_RELOAD_BUTTON so Reload never sends s3eKeyBack (126) and never pauses. */
static void input_update_controller_native(uint32_t mask, uint64_t dt, uint64_t now) {
    g_prev_a = input_button(SDL_BUTTON_A);
    float lx = input_axis_normalized(SDL_AXIS_LEFTX);
    float ly = input_axis_normalized(SDL_AXIS_LEFTY);
    float rx = input_axis_normalized(SDL_AXIS_RIGHTX);
    float ry = input_axis_normalized(SDL_AXIS_RIGHTY);
    int sprinting = ctrl_update_sprint(mask, ly);

    native_input_controller_move(lx, ly, sprinting != 0);
    native_input_controller_look(rx, ry, dt);

    native_input_action(NATIVE_SHOOT, ctrl_action_down(mask, CTRL_BIND_SHOOT) != 0);
    ctrl_update_aim(ctrl_action_down(mask, CTRL_BIND_AIM), now);
    native_input_action(NATIVE_USE, ctrl_action_down(mask, CTRL_BIND_USE) != 0);
    native_input_action(NATIVE_RELOAD, ctrl_action_down(mask, CTRL_BIND_RELOAD) != 0);
    native_input_action(NATIVE_MELEE, ctrl_action_down(mask, CTRL_BIND_MELEE) != 0);
    native_input_action(NATIVE_GRENADE, ctrl_action_down(mask, CTRL_BIND_GRENADE) != 0);
    native_input_action(NATIVE_TACTICAL, ctrl_action_down(mask, CTRL_BIND_TACTICAL) != 0);
    native_input_action(NATIVE_CROUCH, ctrl_action_down(mask, CTRL_BIND_CROUCH) != 0);
    native_input_action(NATIVE_FIRE_MODE, ctrl_action_down(mask, CTRL_BIND_ALT_FIRE) != 0);
    native_input_action(NATIVE_SWITCH_WEAPON, ctrl_action_down(mask, CTRL_BIND_SWITCH_WEAPON) != 0);

    /* Pause still uses XperiaPause (key 72 = 'H'), never key 126 (s3eKeyBack). */
    game_action_apply(ctrl_action_down(mask, CTRL_BIND_PAUSE), &KEYMAP_START);
}

static void input_update_game_touchpads(void) {
    int32_t width = XPERIA_TOUCHPAD_WIDTH;
    int32_t height = XPERIA_TOUCHPAD_HEIGHT;
    int32_t center_y = height / 2;
    int32_t look_radius = width / 8;
    touchpad_update_stick(0, input_xperia_axis(SDL_AXIS_LEFTX), input_xperia_axis(SDL_AXIS_LEFTY),
                          width / 5, center_y, width / 5, height / 2);
    touchpad_update_stick(1, input_xperia_axis(SDL_AXIS_RIGHTX), input_xperia_axis(SDL_AXIS_RIGHTY),
                          (width * 4) / 5, center_y, look_radius, look_radius);
}

enum {
    SDL_QUIT_EVENT = 0x100,
    SC_RETURN = 40,
    SC_LALT = 226,
    SC_RALT = 230,
    MOUSE_LEFT = 1u << 0,
};

/* Desktop bindings: [keys] in client.ini, each a comma-separated list of SDL key names or
 * Mouse1..Mouse5. */
enum binding_id {
    BIND_MOVE_FORWARD,
    BIND_MOVE_BACK,
    BIND_MOVE_LEFT,
    BIND_MOVE_RIGHT,
    BIND_SHOOT,
    BIND_AIM,
    BIND_RELOAD,
    BIND_ACTION,
    BIND_SPRINT,
    BIND_MELEE,
    BIND_GRENADE,
    BIND_TACTICAL,
    BIND_CROUCH,
    BIND_ALT_FIRE,
    BIND_SWITCH_WEAPON,
    BIND_PAUSE,
    BIND_TOGGLE_MODE,
    BIND_FULLSCREEN,
    BIND_COUNT,
    BIND_MAX_KEYS = 6,
};


static struct {
    int scancodes[BIND_MAX_KEYS];
    int scancode_count;
    uint32_t mouse_mask;
} g_bindings[BIND_COUNT];
static int g_bindings_loaded;
static uint32_t g_mouse_buttons;

static void parse_binding(enum binding_id id, const char *text) {
    char copy[128];
    snprintf(copy, sizeof(copy), "%s", text);
    for (char *item = strtok(copy, ","); item; item = strtok(NULL, ",")) {
        while (*item == ' ' || *item == '\t') {
            ++item;
        }
        char *end = item + strlen(item);
        while (end > item && (end[-1] == ' ' || end[-1] == '\t')) {
            *--end = '\0';
        }
        if (!*item) {
            continue;
        }
        if ((item[0] == 'M' || item[0] == 'm') && !strncasecmp(item, "mouse", 5) && item[5] >= '1' &&
            item[5] <= '5' && !item[6]) {
            g_bindings[id].mouse_mask |= 1u << (item[5] - '1');
            continue;
        }
        int scancode = g_sdl.GetScancodeFromName ? g_sdl.GetScancodeFromName(item) : 0;
        if (scancode <= 0) {
            fprintf(stderr, "[input] unknown key \"%s\" for %s\n", item,
                    CLIENT_BINDINGS[id].action);
        } else if (g_bindings[id].scancode_count < BIND_MAX_KEYS) {
            g_bindings[id].scancodes[g_bindings[id].scancode_count++] = scancode;
        }
    }
}

static void load_bindings(void) {
    if (g_bindings_loaded) {
        return;
    }
    g_bindings_loaded = 1;
    for (int id = 0; id < BIND_COUNT; ++id) {
        const char *configured = client_config_key_binding(CLIENT_BINDINGS[id].action);
        parse_binding((enum binding_id)id, configured ? configured : CLIENT_BINDINGS[id].defaults);
    }
}

static int binding_down(const uint8_t *keys, int count, enum binding_id id) {
    if (g_bindings[id].mouse_mask & g_mouse_buttons) {
        return 1;
    }
    for (int i = 0; keys && i < g_bindings[id].scancode_count; ++i) {
        int scancode = g_bindings[id].scancodes[i];
        if (scancode < count && keys[scancode]) {
            return 1;
        }
    }
    return 0;
}

static int g_desktop_game_mode;
static int g_pause_blocked; /* the pause key held across a mode switch counts only once */
static int g_prev_tab;
static int g_prev_fullscreen_key;
static int g_prev_mouse_left;
static float g_look_x;
static float g_look_y;
static float g_swipe_x;
static float g_swipe_y;
static uint64_t g_swipe_idle_ms;

static int desktop_available(void) {
    return g_sdl.GetMouseState && g_sdl.GetKeyboardState && g_sdl.GetMouseFocus &&
           g_sdl.GetWindowSize;
}

static int desktop_key(const uint8_t *keys, int count, int scancode) {
    return scancode < count && keys[scancode];
}

static void desktop_set_game_mode(int enabled) {
    if (enabled == g_desktop_game_mode) {
        return;
    }
    g_desktop_game_mode = enabled;
    g_pause_blocked = 1;
    g_look_x = 0;
    g_look_y = 0;
    if (enabled) {
        input_release_pointer();
    } else {
        touchpad_release_all();
        keyboard_release_all();
        native_input_release();
    }
    if (g_sdl.SetRelativeMouseMode) {
        g_sdl.SetRelativeMouseMode(enabled);
    }
    if (g_sdl.GetRelativeMouseState) {
        g_sdl.GetRelativeMouseState(NULL, NULL);
    }
    fprintf(stderr, "[input] %s mode\n", enabled ? "game (mouse captured)" : "menu (mouse pointer)");
}

/* The left button went down on a clickable mod window (overlay_point_clickable). */
static int g_window_click;

static void desktop_update_menu(void *window) {
    int mx = 0, my = 0, ww = 0, wh = 0;
    uint32_t buttons = g_sdl.GetMouseState(&mx, &my);
    g_sdl.GetWindowSize(window, &ww, &wh);
    if (ww <= 0 || wh <= 0) {
        return;
    }
    int32_t rect[4];
    present_rect(ww, wh, rect);
    if (rect[2] <= 0 || rect[3] <= 0) {
        return;
    }
    int32_t x = clamp_pointer_x((int32_t)((int64_t)(mx - rect[0]) * window_width() / rect[2]));
    int32_t y = clamp_pointer_y((int32_t)((int64_t)(my - rect[1]) * window_height() / rect[3]));
    if (x != g_pointer_x || y != g_pointer_y) {
        g_pointer_x = x;
        g_pointer_y = y;
        pointer_dispatch_motion();
    }
    int left = (buttons & MOUSE_LEFT) != 0 && !g_window_click;
    if (left != g_prev_mouse_left) {
        pointer_set_down(left);
        pointer_dispatch_button(0, left ? 1 : 0);
    }
    g_prev_mouse_left = left;
}

static int pause_down(const uint8_t *keys, int count) {
    int down = binding_down(keys, count, BIND_PAUSE);
    if (!down) {
        g_pause_blocked = 0;
    }
    return down && !g_pause_blocked;
}

static int32_t desktop_axis(int negative, int positive) {
    return negative == positive ? 0 : negative ? -32767 : 32767;
}

static void desktop_update_game(const uint8_t *keys, int count, uint64_t dt) {
    int dx = 0, dy = 0;
    if (g_sdl.GetRelativeMouseState) {
        g_sdl.GetRelativeMouseState(&dx, &dy);
    }
    float sensitivity = 12000.0f;
    const char *env = getenv("BOZ_MOUSE_SENS");
    if (env) {
        sensitivity = strtof(env, NULL);
    }
    float scale = dt ? sensitivity / (float)dt : 0.0f;
    g_look_x = g_look_x * 0.5f + (float)dx * scale * 0.5f;
    g_look_y = g_look_y * 0.5f + (float)dy * scale * 0.5f;
    if (g_look_x > 32767.0f) g_look_x = 32767.0f;
    if (g_look_x < -32767.0f) g_look_x = -32767.0f;
    if (g_look_y > 32767.0f) g_look_y = 32767.0f;
    if (g_look_y < -32767.0f) g_look_y = -32767.0f;

    int32_t width = XPERIA_TOUCHPAD_WIDTH;
    int32_t height = XPERIA_TOUCHPAD_HEIGHT;
    int32_t look_center = (width * 4) / 5;
    int32_t look_radius = width - 1 - look_center;
    const char *radius_env = getenv("BOZ_LOOK_RADIUS");
    if (radius_env && atoi(radius_env) > 0 && atoi(radius_env) < look_radius) {
        look_radius = atoi(radius_env);
    }
    touchpad_update_stick(0, desktop_axis(binding_down(keys, count, BIND_MOVE_LEFT),
                                          binding_down(keys, count, BIND_MOVE_RIGHT)),
                          desktop_axis(binding_down(keys, count, BIND_MOVE_FORWARD),
                                       binding_down(keys, count, BIND_MOVE_BACK)),
                          width / 5, height / 2, width / 5, height / 2);
    const char *mode = getenv("BOZ_LOOK_MODE");
    if (mode && strcmp(mode, "swipe") == 0) {
        float gain = 2.0f;
        const char *gain_env = getenv("BOZ_SWIPE_GAIN");
        if (gain_env) {
            gain = strtof(gain_env, NULL);
        }
        if (dx || dy) {
            g_swipe_idle_ms = 0;
            if (!g_touchpad_active[1]) {
                g_swipe_x = (float)look_center;
                g_swipe_y = (float)(height / 2);
                g_touchpad_active[1] = 1;
                g_touchpad_x[1] = look_center;
                g_touchpad_y[1] = height / 2;
                g_touchpad_state[1] = POINTER_STATE_PRESSED;
                touchpad_dispatch_motion(1, g_touchpad_x[1], g_touchpad_y[1]);
                touchpad_dispatch_button(1, S3E_TOUCHPAD_PRESSED, g_touchpad_x[1], g_touchpad_y[1]);
            }
            g_swipe_x += (float)dx * gain;
            g_swipe_y += (float)dy * gain;
            if (g_swipe_x < (float)(width / 2) || g_swipe_x > (float)(width - 1) || g_swipe_y < 0.0f ||
                g_swipe_y > (float)(height - 1)) {
                touchpad_release(1);
            } else {
                g_touchpad_x[1] = (int32_t)g_swipe_x;
                g_touchpad_y[1] = (int32_t)g_swipe_y;
                touchpad_dispatch_motion(1, g_touchpad_x[1], g_touchpad_y[1]);
            }
        } else if (g_touchpad_active[1]) {
            g_swipe_idle_ms += dt;
            if (g_swipe_idle_ms > 120) {
                touchpad_release(1);
            }
        }
    } else {
        touchpad_update_stick(1, (int32_t)g_look_x, (int32_t)g_look_y, look_center, height / 2,
                              look_radius, look_radius);
    }

    game_action_apply(binding_down(keys, count, BIND_SHOOT), &KEYMAP_SHOOT);
    game_action_apply(binding_down(keys, count, BIND_AIM), &KEYMAP_AIM);
    game_action_apply(binding_down(keys, count, BIND_RELOAD), &KEYMAP_RELOAD);
    game_action_apply(binding_down(keys, count, BIND_ACTION) || binding_down(keys, count, BIND_SPRINT),
                      &KEYMAP_ACTION);
    game_action_apply(binding_down(keys, count, BIND_MELEE), &KEYMAP_MELEE);
    game_action_apply(binding_down(keys, count, BIND_GRENADE), &KEYMAP_GRENADE);
    game_action_apply(binding_down(keys, count, BIND_TACTICAL), &KEYMAP_TACTICAL);
    game_action_apply(binding_down(keys, count, BIND_CROUCH), &KEYMAP_CROUCH);
    game_action_apply(binding_down(keys, count, BIND_ALT_FIRE), &KEYMAP_ALT_FIRE);
    game_action_apply(binding_down(keys, count, BIND_SWITCH_WEAPON), &KEYMAP_CHANGE_WEAPON);
    game_action_apply(pause_down(keys, count), &KEYMAP_START);
}

/* Game mode in a Zombies match with native controls: the mouse turns the player directly, the
 * movement keys and buttons go to the game's own input functions (native_input.c). Only pause
 * still goes through the Xperia Play key. */
static void desktop_update_native(const uint8_t *keys, int count) {
    static const struct {
        enum binding_id binding;
        enum native_action action;
    } BUTTONS[] = {
        {BIND_SHOOT, NATIVE_SHOOT},       {BIND_AIM, NATIVE_AIM},
        {BIND_RELOAD, NATIVE_RELOAD},     {BIND_ACTION, NATIVE_USE},
        {BIND_MELEE, NATIVE_MELEE},       {BIND_GRENADE, NATIVE_GRENADE},
        {BIND_TACTICAL, NATIVE_TACTICAL}, {BIND_CROUCH, NATIVE_CROUCH},
        {BIND_ALT_FIRE, NATIVE_FIRE_MODE}, {BIND_SWITCH_WEAPON, NATIVE_SWITCH_WEAPON},
    };
    int dx = 0, dy = 0;
    if (g_sdl.GetRelativeMouseState) {
        g_sdl.GetRelativeMouseState(&dx, &dy);
    }
    native_input_look((float)dx, (float)dy);
    float x = (float)(binding_down(keys, count, BIND_MOVE_RIGHT) - binding_down(keys, count, BIND_MOVE_LEFT));
    float y = (float)(binding_down(keys, count, BIND_MOVE_BACK) - binding_down(keys, count, BIND_MOVE_FORWARD));
    native_input_move(x, y, binding_down(keys, count, BIND_SPRINT) != 0);
    for (size_t i = 0; i < ARRAY_SIZE(BUTTONS); ++i) {
        native_input_action(BUTTONS[i].action, binding_down(keys, count, BUTTONS[i].binding) != 0);
    }
    game_action_apply(pause_down(keys, count), &KEYMAP_START);
}

/* F11 or Alt+Enter switches between a window and borderless fullscreen. */
static void desktop_toggle_fullscreen(void) {
    enum { FULLSCREEN_DESKTOP = 0x00001001u, FULLSCREEN_ANY = 0x00000001u };
    void *window = g_sdl.GetKeyboardFocus ? g_sdl.GetKeyboardFocus() : NULL;
    if (!window || !g_sdl.GetWindowFlags || !g_sdl.SetWindowFullscreen) {
        return;
    }
    int fullscreen = (g_sdl.GetWindowFlags(window) & FULLSCREEN_ANY) != 0;
    if (g_sdl.SetWindowFullscreen(window, fullscreen ? 0 : FULLSCREEN_DESKTOP) != 0) {
        fprintf(stderr, "[input] fullscreen toggle failed: %s\n",
                g_sdl.GetError ? g_sdl.GetError() : "?");
        return;
    }
    fprintf(stderr, "[input] %s\n", fullscreen ? "windowed" : "fullscreen");
}

/* Menu or game mode. With native controls the mode follows the game: game mode (mouse captured)
 * while a match runs unpaused and the window has focus, menu mode (mouse pointer) otherwise, so
 * pausing frees the mouse. The toggle key frees the mouse during a match until pressed again.
 * Without native controls the toggle key switches modes by hand. */
static int g_mouse_freed;

static void desktop_update(uint64_t dt) {
    if (!desktop_available() || touch_screen_mode()) {
        return; /* touch screens: fingers reach the game as touches (touch_screen_event) */
    }
    load_bindings();
    void *window = g_sdl.GetMouseFocus();
    if (!window && g_sdl.GetKeyboardFocus) {
        /* Touch screens: SDL drops the mouse focus when the finger lifts, so the release would
         * never be seen through it. */
        window = g_sdl.GetKeyboardFocus();
    }
    int count = 0;
    const uint8_t *keys = g_sdl.GetKeyboardState(&count);
    g_mouse_buttons = g_sdl.GetMouseState(NULL, NULL);
    int fullscreen_key =
        keys && (binding_down(keys, count, BIND_FULLSCREEN) ||
                 (desktop_key(keys, count, SC_RETURN) &&
                  (desktop_key(keys, count, SC_LALT) || desktop_key(keys, count, SC_RALT))));
    if (fullscreen_key && !g_prev_fullscreen_key) {
        desktop_toggle_fullscreen();
    }
    g_prev_fullscreen_key = fullscreen_key;
    int tab = binding_down(keys, count, BIND_TOGGLE_MODE);
    int tab_pressed = tab && !g_prev_tab;
    g_prev_tab = tab;

    enum native_match match = native_input_match();
    if (native_input_available()) {
        if (match == NATIVE_MATCH_NONE) {
            g_mouse_freed = 0;
        } else if (tab_pressed) {
            g_mouse_freed = !g_mouse_freed;
        }
        int focused = g_sdl.GetKeyboardFocus ? g_sdl.GetKeyboardFocus() != NULL : 1;
        desktop_set_game_mode(match != NATIVE_MATCH_NONE && !g_mouse_freed && focused);
    } else if (tab_pressed) {
        desktop_set_game_mode(!g_desktop_game_mode);
    }

    if (g_desktop_game_mode) {
        if (!keys) {
            return;
        }
        if (match == NATIVE_MATCH_ZOMBIES) {
            touchpad_release_all();
            desktop_update_native(keys, count);
        } else {
            native_input_release();
            desktop_update_game(keys, count, dt);
        }
    } else if (window) {
        desktop_update_menu(window);
        /* Escape in the pause menu resumes, as the pause key does on the phone. */
        game_action_apply(keys && pause_down(keys, count), &KEYMAP_START);
    }
}

static void input_close_controller(void) {
    input_release_pointer();
    touchpad_release_all();
    keyboard_release_all();
    native_input_release();
    input_reset_triggers();
    ctrl_reset_sprint_toggle();
    g_prev_select = 0;
    g_prev_a = 0;
    g_input_last_ms = 0;
    g_hat_mask = 0;

    if (g_controller && g_sdl.GameControllerClose) {
        g_sdl.GameControllerClose(g_controller);
    }
    g_controller = NULL;
    g_joystick = NULL;
}

static void input_refresh_controller(uint64_t now) {
    if (g_controller && !g_sdl.GameControllerGetAttached(g_controller)) {
        fprintf(stderr, "[input] controller disconnected\n");
        input_close_controller();
        g_controller_scan_ms = 0;
        g_last_joystick_count = -1;
    }

    if (!g_controller &&
        (!g_controller_scan_ms || now - g_controller_scan_ms >= CONTROLLER_RESCAN_MS)) {
        g_controller_scan_ms = now;
        input_scan_controllers();
    }
}

/* Code mods: SDL events go to the overlay and to Lua key handlers. While a mod has the overlay
 * take input, the game gets no input at all. SDL_Event layouts are those of SDL 2.0.18+. */
enum {
    SDL_KEYDOWN_EVENT = 0x300,
    SDL_KEYUP_EVENT = 0x301,
    SDL_TEXTINPUT_EVENT = 0x303,
    SDL_MOUSEMOTION_EVENT = 0x400,
    SDL_MOUSEBUTTONDOWN_EVENT = 0x401,
    SDL_MOUSEBUTTONUP_EVENT = 0x402,
    SDL_MOUSEWHEEL_EVENT = 0x403,
    SDL_FINGERDOWN_EVENT = 0x700,
    SDL_FINGERUP_EVENT = 0x701,
    SDL_FINGERMOTION_EVENT = 0x702,
    SDL_EVENT_BYTES = 56,
};

static int g_overlay_captured;
static int g_suppress_text;

static void mod_mouse_scale(float *sx, float *sy) {
    *sx = *sy = 1.0f;
    void *window = g_sdl.GetMouseFocus ? g_sdl.GetMouseFocus() : NULL;
    int ww = 0, wh = 0, dw = 0, dh = 0;
    if (window && g_sdl.GetWindowSize) {
        g_sdl.GetWindowSize(window, &ww, &wh);
    }
    if (ww > 0 && wh > 0 && egl_backend_drawable_size(&dw, &dh) && dw > 0 && dh > 0) {
        *sx = (float)dw / (float)ww;
        *sy = (float)dh / (float)wh;
    }
}

/* Touch screens: every finger is one of the game's touches (s3ePointer touch events, the
 * multi-touch API it uses on phones), as Marmalade delivered them. The first finger also moves
 * the polled pointer. While a mod's window takes input the fingers go to it instead (SDL's mouse
 * copies of the fingers drive the overlay). Three fingers held for a second press F1 for mods,
 * which open their menus with keys a phone does not have (held, so play never opens it). */
enum { TOUCH_SLOTS = 10, TOUCH_MENU_HOLD_MS = 1000 };
static uint64_t g_touch_three_since; /* when the third finger went down; 0 = fewer than three */
static int g_touch_menu_pressed;
static struct {
    int64_t finger;
    int active;
} g_touch_slots[TOUCH_SLOTS];

static int touch_slot_for(int64_t finger, int create) {
    for (int i = 0; i < TOUCH_SLOTS; ++i) {
        if (g_touch_slots[i].active && g_touch_slots[i].finger == finger) {
            return i;
        }
    }
    if (!create) {
        return -1;
    }
    for (int i = 0; i < TOUCH_SLOTS; ++i) {
        if (!g_touch_slots[i].active) {
            g_touch_slots[i].active = 1;
            g_touch_slots[i].finger = finger;
            return i;
        }
    }
    return -1;
}

static int touch_fingers_down(void) {
    int count = 0;
    for (int i = 0; i < TOUCH_SLOTS; ++i) {
        count += g_touch_slots[i].active;
    }
    return count;
}

/* An SDL finger position (0..1 in the window) in the game's pointer coordinates. */
static int touch_game_position(float nx, float ny, int32_t *x, int32_t *y) {
    void *window = g_sdl.GetKeyboardFocus ? g_sdl.GetKeyboardFocus() : NULL;
    if (!window && g_sdl.GetMouseFocus) {
        window = g_sdl.GetMouseFocus();
    }
    int ww = 0, wh = 0;
    if (!window || !g_sdl.GetWindowSize) {
        return 0;
    }
    g_sdl.GetWindowSize(window, &ww, &wh);
    int32_t rect[4];
    present_rect(ww, wh, rect);
    if (ww <= 0 || wh <= 0 || rect[2] <= 0 || rect[3] <= 0) {
        return 0;
    }
    *x = clamp_pointer_x((int32_t)((nx * (float)ww - (float)rect[0]) * (float)window_width() / (float)rect[2]));
    *y = clamp_pointer_y((int32_t)((ny * (float)wh - (float)rect[1]) * (float)window_height() / (float)rect[3]));
    return 1;
}

static void touch_dispatch(int slot, int kind, int32_t x, int32_t y) {
    if (slot != 0) {
        if (kind == SDL_FINGERMOTION_EVENT) {
            struct s3e_pointer_touch_motion_event event = {.touch_id = slot, .x = x, .y = y};
            pointer_dispatch(3, &event, sizeof(event));
        } else {
            struct s3e_pointer_touch_event event = {
                .touch_id = slot, .pressed = kind == SDL_FINGERDOWN_EVENT, .x = x, .y = y};
            pointer_dispatch(2, &event, sizeof(event));
        }
        return;
    }
    /* The first finger is also the pointer (motion and button events) and touch 0. */
    if (x != g_pointer_x || y != g_pointer_y) {
        g_pointer_x = x;
        g_pointer_y = y;
        if (kind == SDL_FINGERDOWN_EVENT) {
            struct s3e_pointer_motion_event event = {.x = x, .y = y}; /* touch 0 is not down yet */
            pointer_dispatch(1, &event, sizeof(event));
        } else {
            pointer_dispatch_motion();
        }
    }
    if (kind != SDL_FINGERMOTION_EVENT) {
        int down = kind == SDL_FINGERDOWN_EVENT;
        /* The polled state goes through the queue; g_pointer_down belongs to the controller's
         * cursor, which releases it every frame it is not in use. */
        if (down) {
            touch_queue_push(TOUCH_HOVER);
        }
        touch_queue_push(down ? POINTER_STATE_PRESSED : POINTER_STATE_RELEASED);
        pointer_dispatch_button(0, down);
    }
}

/* Lifts every finger the game holds (a mod window took the input). */
static void touch_release_all(void) {
    for (int i = 0; i < TOUCH_SLOTS; ++i) {
        if (g_touch_slots[i].active) {
            g_touch_slots[i].active = 0;
            touch_dispatch(i, SDL_FINGERUP_EVENT, i == 0 ? g_pointer_x : 0, i == 0 ? g_pointer_y : 0);
        }
    }
}

static void touch_finger(uint32_t type, int64_t finger, float nx, float ny);

static void touch_screen_event(uint32_t type, const uint8_t *ev) {
    if (type != SDL_FINGERDOWN_EVENT && type != SDL_FINGERUP_EVENT && type != SDL_FINGERMOTION_EVENT) {
        return;
    }
    int64_t finger;
    float nx, ny;
    memcpy(&finger, ev + 16, 8); /* SDL_TouchFingerEvent: fingerId, x, y */
    memcpy(&nx, ev + 24, 4);
    memcpy(&ny, ev + 28, 4);
    touch_finger(type, finger, nx, ny);
}

/* Test fingers get ids far from SDL's. */
enum { TEST_FINGER_BASE = 0x7e570000 };

int input_test_finger(int id, const char *action, float x, float y) {
    if (!touch_screen_mode() || id < 0 || id > 9 || !action) {
        return 0;
    }
    uint32_t type = !strcmp(action, "down") ? SDL_FINGERDOWN_EVENT
                    : !strcmp(action, "up") ? SDL_FINGERUP_EVENT
                    : !strcmp(action, "move") ? SDL_FINGERMOTION_EVENT : 0;
    if (!type) {
        return 0;
    }
    touch_finger(type, TEST_FINGER_BASE + id, x, y);
    /* As SDL does on a phone, the first finger down is also the mouse (mod windows use it). */
    static int mouse_finger = -1;
    if (type == SDL_FINGERDOWN_EVENT && mouse_finger < 0) {
        mouse_finger = id;
    }
    int dw = 0, dh = 0;
    if (id == mouse_finger && egl_backend_drawable_size(&dw, &dh) && dw > 0 && dh > 0) {
        struct overlay_event out;
        memset(&out, 0, sizeof(out));
        out.kind = OVERLAY_MOUSE_MOVE;
        out.x = x * (float)dw;
        out.y = y * (float)dh;
        overlay_event(&out);
        if (type != SDL_FINGERMOTION_EVENT) {
            out.kind = OVERLAY_MOUSE_BUTTON;
            out.button = 0;
            out.down = type == SDL_FINGERDOWN_EVENT;
            overlay_event(&out);
        }
        if (type == SDL_FINGERUP_EVENT) {
            mouse_finger = -1;
        }
    }
    return 1;
}

/* Fingers that went down on a clickable mod window: theirs until lifted, never the game's. */
static int64_t g_window_fingers[8];
static int g_window_finger_count;

static bool finger_on_window(uint32_t type, int64_t finger, float nx, float ny) {
    for (int i = 0; i < g_window_finger_count; ++i) {
        if (g_window_fingers[i] == finger) {
            if (type == SDL_FINGERUP_EVENT) {
                g_window_fingers[i] = g_window_fingers[--g_window_finger_count];
            }
            return true;
        }
    }
    int dw = 0, dh = 0;
    if (type != SDL_FINGERDOWN_EVENT || !egl_backend_drawable_size(&dw, &dh) || dw <= 0 || dh <= 0 ||
        !overlay_point_clickable(nx * (float)dw, ny * (float)dh)) {
        return false;
    }
    if (g_window_finger_count < (int)ARRAY_SIZE(g_window_fingers)) {
        g_window_fingers[g_window_finger_count++] = finger;
    }
    return true;
}

static void touch_finger(uint32_t type, int64_t finger, float nx, float ny) {
    if (overlay_capturing()) {
        touch_release_all();
        return;
    }
    if (finger_on_window(type, finger, nx, ny)) {
        return;
    }
    int slot = touch_slot_for(finger, type == SDL_FINGERDOWN_EVENT);
    int32_t x = 0, y = 0;
    int mapped = slot >= 0 && touch_game_position(nx, ny, &x, &y);
    if (getenv("BOZ_TRACE_INPUT")) {
        fprintf(stderr, "[input] finger %lld %s at %.3f,%.3f: slot %d, game %d,%d%s\n",
                (long long)finger, type == SDL_FINGERDOWN_EVENT ? "down" : type == SDL_FINGERUP_EVENT ? "up" : "move",
                nx, ny, slot, x, y, mapped ? "" : " (not mapped)");
    }
    if (!mapped) {
        return;
    }
    if (type == SDL_FINGERUP_EVENT) {
        g_touch_slots[slot].active = 0;
    }
    touch_dispatch(slot, (int)type, x, y);
    if (touch_fingers_down() != 3) {
        g_touch_three_since = 0;
    } else if (type == SDL_FINGERDOWN_EVENT) {
        g_touch_three_since = monotonic_ms();
        g_touch_menu_pressed = 0;
    }
}

/* F1 once three fingers have stayed down for TOUCH_MENU_HOLD_MS. */
static void touch_menu_hold(void) {
    if (g_touch_three_since && !g_touch_menu_pressed &&
        monotonic_ms() - g_touch_three_since >= TOUCH_MENU_HOLD_MS) {
        g_touch_menu_pressed = 1;
        lua_runtime_key("F1", true, false);
        lua_runtime_key("F1", false, false);
    }
}

/* The on-screen keyboard while a mod's text field has the focus. */
float input_display_dpi(void) {
    float dpi = 0.0f;
    if (!g_sdl.GetDisplayDPI || g_sdl.GetDisplayDPI(0, &dpi, NULL, NULL) != 0) {
        return 0.0f;
    }
    return dpi;
}

static void touch_screen_keyboard(void) {
    static bool shown;
    bool want = overlay_wants_text_input();
    if (want != shown && g_sdl.StartTextInput && g_sdl.StopTextInput) {
        shown = want;
        if (want) {
            g_sdl.StartTextInput();
        } else {
            g_sdl.StopTextInput();
        }
    }
}

static void mod_handle_event(const uint8_t *ev) {
    uint32_t type;
    memcpy(&type, ev, 4);
    struct overlay_event out;
    memset(&out, 0, sizeof(out));
    if (touch_screen_mode()) {
        touch_screen_event(type, ev);
    }
    switch (type) {
    case SDL_KEYDOWN_EVENT:
    case SDL_KEYUP_EVENT: {
        int32_t scancode;
        uint16_t mod;
        memcpy(&scancode, ev + 16, 4);
        memcpy(&mod, ev + 24, 2);
        out.kind = OVERLAY_KEY;
        out.scancode = scancode;
        out.down = type == SDL_KEYDOWN_EVENT;
        out.modifiers = ((mod & 0x00c0) ? 1 : 0) | ((mod & 0x0003) ? 2 : 0) | ((mod & 0x0300) ? 4 : 0) |
                        ((mod & 0x0c00) ? 8 : 0);
        overlay_event(&out);
        const char *name = g_sdl.GetScancodeName ? g_sdl.GetScancodeName(scancode) : NULL;
        if (lua_runtime_key(name, out.down, ev[13] != 0) && out.down) {
            g_suppress_text = 1; /* the key a mod used should not also type its character */
        } else if (out.down) {
            g_suppress_text = 0;
        }
        break;
    }
    case SDL_TEXTINPUT_EVENT: {
        char text[33];
        memcpy(text, ev + 12, 32);
        text[32] = '\0';
        if (g_suppress_text) {
            g_suppress_text = 0;
            break;
        }
        out.kind = OVERLAY_TEXT;
        out.text = text;
        overlay_event(&out);
        break;
    }
    case SDL_MOUSEMOTION_EVENT: {
        int32_t x, y;
        float sx, sy;
        memcpy(&x, ev + 20, 4);
        memcpy(&y, ev + 24, 4);
        mod_mouse_scale(&sx, &sy);
        out.kind = OVERLAY_MOUSE_MOVE;
        out.x = (float)x * sx;
        out.y = (float)y * sy;
        overlay_event(&out);
        break;
    }
    case SDL_MOUSEBUTTONDOWN_EVENT:
    case SDL_MOUSEBUTTONUP_EVENT: {
        static const int buttons[] = {-1, 0, 2, 1}; /* SDL left, middle, right -> ImGui 0, 2, 1 */
        uint8_t button = ev[16];
        int32_t x, y;
        float sx, sy;
        memcpy(&x, ev + 20, 4);
        memcpy(&y, ev + 24, 4);
        mod_mouse_scale(&sx, &sy);
        out.kind = OVERLAY_MOUSE_MOVE;
        out.x = (float)x * sx;
        out.y = (float)y * sy;
        overlay_event(&out);
        if (button == 1 && type == SDL_MOUSEBUTTONDOWN_EVENT && !overlay_capturing() &&
            overlay_point_clickable(out.x, out.y)) {
            g_window_click = 1;  /* a clickable mod window's: the game's menu does not see it */
        } else if (button == 1 && type == SDL_MOUSEBUTTONUP_EVENT) {
            g_window_click = 0;
        }
        if (button >= 1 && button <= 3) {
            out.kind = OVERLAY_MOUSE_BUTTON;
            out.button = buttons[button];
            out.down = type == SDL_MOUSEBUTTONDOWN_EVENT;
            overlay_event(&out);
        }
        break;
    }
    case SDL_MOUSEWHEEL_EVENT: {
        uint32_t direction;
        float px, py;
        memcpy(&direction, ev + 24, 4);
        memcpy(&px, ev + 28, 4);
        memcpy(&py, ev + 32, 4);
        out.kind = OVERLAY_MOUSE_WHEEL;
        out.wheel_x = direction == 1 ? px : -px;
        out.wheel_y = direction == 1 ? -py : py;
        overlay_event(&out);
        break;
    }
    default:
        break;
    }
}

/* Returns true while the overlay owns input (the game gets none this frame). */
static int mod_overlay_input(void) {
    int capturing = overlay_capturing();
    if (capturing != g_overlay_captured) {
        g_overlay_captured = capturing;
        native_input_release();
        touchpad_release_all();
        keyboard_release_all();
        input_release_pointer();
        input_reset_triggers();
        if (g_sdl.SetRelativeMouseMode) {
            g_sdl.SetRelativeMouseMode(capturing ? 0 : g_desktop_game_mode);
        }
        if (g_sdl.GetRelativeMouseState) {
            g_sdl.GetRelativeMouseState(NULL, NULL);
        }
    }
    return capturing;
}

/* The crosshair pointer is drawn for controllers, and for the mouse only when [display]
 * software_cursor is on (otherwise the system pointer shows). */
int input_draw_software_cursor(void) {
    static int setting = -1;
    if (setting < 0) {
        const char *value = getenv("BOZ_SOFTWARE_CURSOR");
        setting = value && value[0] && strcmp(value, "0") != 0;
    }
    return g_cursor_active && (g_controller != NULL || setting);
}

void input_pump(void) {
    if (g_input_pumping) {
        return;
    }
    g_input_pumping = 1;

    input_open();
    if (!g_sdl_initialized) {
        goto out;
    }

    /* The game polls controller state and has no SDL event consumer. */
    g_sdl.PumpEvents();
    if (g_sdl.HasEvent && g_sdl.HasEvent(SDL_QUIT_EVENT)) {
        static uint64_t quit_ms;
        if (!quit_ms) {
            quit_ms = monotonic_ms();
            fprintf(stderr, "[input] window close requested\n");
            s3eDeviceRequestQuit();
        } else if (monotonic_ms() - quit_ms > 3000) {
            fprintf(stderr, "[input] game did not exit after close request, exiting\n");
            _Exit(0);
        }
    }
    if (g_sdl.PollEvent) {
        uint8_t event[SDL_EVENT_BYTES + 8];
        while (g_sdl.PollEvent(event)) {
            mod_handle_event(event);
        }
        if (touch_screen_mode()) {
            touch_screen_keyboard();
            touch_menu_hold();
        }
    } else {
        g_sdl.FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    }

    uint64_t now = monotonic_ms();
    if (mod_overlay_input()) {
        g_input_last_ms = now;
        goto out;
    }
    input_refresh_controller(now);
    if (!g_input_last_ms) {
        g_input_last_ms = now;
    }
    uint64_t dt = now - g_input_last_ms;
    g_input_last_ms = now;
    if (dt > 50) {
        dt = 50;
    }
    if (!g_controller) {
        desktop_update(dt);
        goto out;
    }
    g_sdl.GameControllerUpdate();
    g_hat_mask = input_current_hat_mask();
    load_controller_bindings();
    uint32_t ctrl_mask = ctrl_current_mask();

    int select = ctrl_action_down(ctrl_mask, CTRL_BIND_CURSOR_TOGGLE);
    if (select && !g_prev_select) {
        if (g_cursor_active) {
            input_release_pointer();
        } else {
            touchpad_release_all();
            keyboard_release_all();
            native_input_release();
            input_reset_triggers();
            ctrl_reset_sprint_toggle();
        }
        g_cursor_active = !g_cursor_active;
    }
    g_prev_select = select;

    if (g_cursor_active) {
        touchpad_release_all();
        keyboard_release_all();
        native_input_release();
        input_reset_triggers();
        ctrl_reset_sprint_toggle();
        input_update_cursor(dt);
    } else {
        input_release_pointer();
        enum native_match match = native_input_match();
        if (native_input_available() && match == NATIVE_MATCH_ZOMBIES) {
            touchpad_release_all();
            /* Release any non-pause Xperia keys that may have been down outside a match. */
            game_action_apply(0, &KEYMAP_ACTION);
            game_action_apply(0, &KEYMAP_RELOAD);
            game_action_apply(0, &KEYMAP_MELEE);
            game_action_apply(0, &KEYMAP_TACTICAL);
            game_action_apply(0, &KEYMAP_GRENADE);
            game_action_apply(0, &KEYMAP_AIM);
            game_action_apply(0, &KEYMAP_SHOOT);
            game_action_apply(0, &KEYMAP_CROUCH);
            game_action_apply(0, &KEYMAP_ALT_FIRE);
            game_action_apply(0, &KEYMAP_CHANGE_WEAPON);
            input_update_controller_native(ctrl_mask, dt, now);
        } else {
            native_input_release();
            if (!native_input_available() || match == NATIVE_MATCH_DEAD_OPS) {
                float ly = input_axis_normalized(SDL_AXIS_LEFTY);
                int sprinting = ctrl_update_sprint(ctrl_mask, ly);
                input_update_game_touchpads();
                input_update_game_keys(ctrl_mask, sprinting);
            } else {
                /* Menus or paused: keep pause/resume working, never emit s3eKeyBack (126). */
                ctrl_reset_sprint_toggle();
                touchpad_release_all();
                game_action_apply(0, &KEYMAP_ACTION);
                game_action_apply(0, &KEYMAP_RELOAD);
                game_action_apply(0, &KEYMAP_MELEE);
                game_action_apply(0, &KEYMAP_TACTICAL);
                game_action_apply(0, &KEYMAP_GRENADE);
                game_action_apply(0, &KEYMAP_AIM);
                game_action_apply(0, &KEYMAP_SHOOT);
                game_action_apply(0, &KEYMAP_CROUCH);
                game_action_apply(0, &KEYMAP_ALT_FIRE);
                game_action_apply(0, &KEYMAP_CHANGE_WEAPON);
                game_action_apply(ctrl_action_down(ctrl_mask, CTRL_BIND_PAUSE), &KEYMAP_START);
            }
        }
    }

out:
    g_input_pumping = 0;
}

void input_shutdown(void) {
    input_close_controller();
    if (g_sdl2) {
        if (g_sdl_initialized && g_sdl.QuitSubSystem) {
            g_sdl.QuitSubSystem(SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER);
        }
        plat_lib_close(g_sdl2);
        g_sdl2 = NULL;
    }
    memset(&g_sdl, 0, sizeof(g_sdl));
    g_sdl_tried = 0;
    g_sdl_initialized = 0;
    g_input_pumping = 0;
    g_controller_scan_ms = 0;
    g_last_joystick_count = -1;
}

int32_t s3eKeyboardRegister(uint32_t id, void *callback, void *user_data) {
    struct keyboard_callback_slot *free_slot = NULL;
    for (size_t i = 0; i < ARRAY_SIZE(g_keyboard_callbacks); ++i) {
        struct keyboard_callback_slot *slot = &g_keyboard_callbacks[i];
        if (slot->callback == callback && slot->id == id) {
            slot->user_data = user_data;
            return 0;
        }
        if (!slot->callback && !free_slot) {
            free_slot = slot;
        }
    }
    if (free_slot) {
        free_slot->id = id;
        free_slot->callback = callback;
        free_slot->user_data = user_data;
    }
    return 0;
}

int32_t s3eKeyboardUnRegister(uint32_t id, void *callback) {
    for (size_t i = 0; i < ARRAY_SIZE(g_keyboard_callbacks); ++i) {
        struct keyboard_callback_slot *slot = &g_keyboard_callbacks[i];
        if (slot->callback && slot->id == id && (!callback || callback == slot->callback)) {
            slot->callback = NULL;
            slot->user_data = NULL;
        }
    }
    return 0;
}

int32_t s3eKeyboardUpdate(void) {
    input_pump();
    keyboard_publish();
    dispatch_due_timers();
    return 0;
}

int32_t s3eKeyboardGetState(uint32_t key) {
    uint32_t target = keyboard_abs_target(key);
    return target < KEYBOARD_KEY_COUNT ? g_keyboard_published[target] : 0;
}

int32_t s3eKeyboardAnyKey(void) {
    for (size_t i = 0; i < ARRAY_SIZE(g_keyboard_published); ++i) {
        if (g_keyboard_published[i] & KEY_STATE_PRESSED) {
            return (int32_t)i;
        }
    }
    return 0;
}

int32_t s3eKeyboardGetInt(uint32_t key) {
    switch (key) {
    case 0:
    case 2:
        return 1;
    case 1:
    case 4:
    case 5:
    case 6:
        return 0;
    default:
        return -1;
    }
}

int32_t s3eKeyboardSetInt(uint32_t key, int32_t value) {
    (void)key;
    (void)value;
    return 0;
}

const char *s3eKeyboardGetDisplayName(uint32_t key) {
    switch (key) {
    case BINDING_KEY_SHOOT:
        return "BindingShoot";
    case BINDING_KEY_CHANGE_WEAPON:
        return "BindingChangeWeapon";
    case BINDING_KEY_CROUCH_PRONE:
        return "BindingCrouchProne";
    case BINDING_KEY_RELOAD:
        return "BindingReload";
    case BINDING_KEY_MELEE:
        return "BindingMelee";
    case BINDING_KEY_ALTERNATE_FIRE:
        return "BindingAlternateFire";
    case BINDING_KEY_AIM:
        return "BindingAim";
    case BINDING_KEY_THROW_GRENADE:
        return "BindingThrowGrenade";
    case BINDING_KEY_TACTICAL_GRENADE:
        return "BindingTacticalGrenade";
    case BINDING_KEY_ACTION_SPRINT:
        return "BindingActionSprint";
    case BINDING_KEY_TOGGLE_FREE_MODE:
        return "BindingToggleFreeMode";
    case XPERIA_KEY_ALTERNATE_FIRE:
        return "XperiaAlternateFire";
    case XPERIA_KEY_TACTICAL_GRENADE:
        return "XperiaTacticalGrenade";
    case XPERIA_KEY_CHANGE_WEAPON:
        return "XperiaChangeWeapon";
    case XPERIA_KEY_CROUCH_PRONE:
        return "XperiaCrouchProne";
    case XPERIA_KEY_AIM:
        return "XperiaAim";
    case XPERIA_KEY_SHOOT:
        return "XperiaShoot";
    case XPERIA_KEY_ACTION_SPRINT:
        return "XperiaActionSprint";
    case XPERIA_KEY_MELEE:
        return "XperiaMelee";
    case XPERIA_KEY_THROW_GRENADE:
        return "XperiaThrowGrenade";
    case XPERIA_KEY_RELOAD:
        return "XperiaReload";
    case XPERIA_KEY_PAUSE:
        return "XperiaPause";
    case S3E_KEY_ABS_GAME_A:
        return "KeyAbsGameA";
    case S3E_KEY_ABS_GAME_B:
        return "KeyAbsGameB";
    case S3E_KEY_ABS_GAME_C:
        return "KeyAbsGameC";
    case S3E_KEY_ABS_GAME_D:
        return "KeyAbsGameD";
    case S3E_KEY_ABS_UP:
        return "KeyAbsUp";
    case S3E_KEY_ABS_DOWN:
        return "KeyAbsDown";
    case S3E_KEY_ABS_LEFT:
        return "KeyAbsLeft";
    case S3E_KEY_ABS_RIGHT:
        return "KeyAbsRight";
    case S3E_KEY_ABS_OK:
        return "KeyAbsOk";
    case S3E_KEY_ABS_ASK:
        return "KeyAbsASK";
    case S3E_KEY_ABS_BSK:
        return "KeyAbsBSK";
    default:
        return "";
    }
}

void s3eKeyboardClearState(void) {
    memset(g_keyboard_live, 0, sizeof(g_keyboard_live));
    memset(g_keyboard_published, 0, sizeof(g_keyboard_published));
    input_reset_triggers();
}

int32_t s3ePointerRegister(uint32_t id, void *callback, void *user_data) {
    if (id >= ARRAY_SIZE(g_pointer_callbacks) || !callback) {
        return 0;
    }
    struct callback_slot *first = &g_pointer_callbacks[id];
    if (!touch_screen_mode() || !first->callback || first->callback == callback) {
        first->callback = callback;
        first->user_data = user_data;
        return 0;
    }
    struct callback_slot *free_slot = NULL;
    for (int i = 0; i < POINTER_EXTRA_CALLBACKS; ++i) {
        struct callback_slot *slot = &g_pointer_extra[id][i];
        if (slot->callback == callback) {
            slot->user_data = user_data;
            return 0;
        }
        if (!slot->callback && !free_slot) {
            free_slot = slot;
        }
    }
    if (!free_slot) {
        fprintf(stderr, "[input] too many callbacks for pointer event %u\n", id);
        return 1;
    }
    free_slot->callback = callback;
    free_slot->user_data = user_data;
    return 0;
}

int32_t s3ePointerUnRegister(uint32_t id, void *callback) {
    if (id >= ARRAY_SIZE(g_pointer_callbacks)) {
        return 0;
    }
    for (int i = 0; i < POINTER_EXTRA_CALLBACKS; ++i) {
        struct callback_slot *slot = &g_pointer_extra[id][i];
        if (slot->callback && (!callback || slot->callback == callback)) {
            slot->callback = NULL;
            slot->user_data = NULL;
        }
    }
    if (!callback || callback == g_pointer_callbacks[id].callback) {
        g_pointer_callbacks[id].callback = NULL;
        g_pointer_callbacks[id].user_data = NULL;
    }
    return 0;
}

int32_t s3ePointerUpdate(void) {
    pointer_clear_transitions();
    input_pump();
    dispatch_due_timers();
    return 0;
}

int32_t s3ePointerGetInt(uint32_t key) {
    input_pump();
    switch (key) {
    case 0:
        return 1;
    case 1:
        return g_pointer_x;
    case 2:
        return g_pointer_y;
    case 4: /* S3E_POINTER_MULTI_TOUCH_AVAILABLE: the game then reads touches by finger */
        return touch_screen_mode() ? 1 : 0;
    default:
        return 0;
    }
}

int32_t s3ePointerSetInt(uint32_t key, int32_t value) {
    (void)key;
    (void)value;
    return 0;
}

int32_t s3ePointerGetState(uint32_t button) {
    input_pump();
    return button < sizeof(g_pointer_states) ? g_pointer_states[button] : 0;
}

int32_t s3ePointerGetX(void) {
    input_pump();
    return g_pointer_x;
}

int32_t s3ePointerGetY(void) {
    input_pump();
    return g_pointer_y;
}

int32_t s3ePointerGetTouchState(uint32_t touch_id) {
    input_pump();
    if (g_cursor_active) {
        return touch_id == 0 ? g_pointer_states[0] : 0;
    }
    return 0;
}

int32_t s3ePointerGetTouchX(uint32_t touch_id) {
    input_pump();
    if (g_cursor_active) {
        return touch_id == 0 ? g_pointer_x : 0;
    }
    return 0;
}

int32_t s3ePointerGetTouchY(uint32_t touch_id) {
    input_pump();
    if (g_cursor_active) {
        return touch_id == 0 ? g_pointer_y : 0;
    }
    return 0;
}

int32_t s3ePointerGetPressure(uint32_t button) {
    input_pump();
    return button == 0 && g_pointer_down ? 1 : 0;
}

int32_t s3ePointerGetTouchPressure(uint32_t touch_id) {
    input_pump();
    if (g_cursor_active) {
        return touch_id == 0 && g_pointer_down ? 1 : 0;
    }
    return 0;
}

int32_t s3ePointerGetError(void) {
    return 0;
}

const char *s3ePointerGetErrorString(void) {
    return "S3E_POINTER_ERR_NONE";
}
