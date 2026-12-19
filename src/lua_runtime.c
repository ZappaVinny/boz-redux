/* Lua 5.4 runtime for code mods. One Lua state on the game thread; each enabled mod's
 * scripts/main.lua runs in its own environment (globals are per mod, the API is shared). The API
 * is documented in the SDK's docs/lua-api.md. */
#include "mod_runtime.h"
#include "native_input.h"

#include "gamedef.h"
#include "boz_api.h"
#include "mods.h"
#include "test_mode.h"
#include "branding.h"
#include "touch_screen.h"
#include "platform/platform.h"
#include "s3e_host_internal.h"

#include "lua_runtime_internal.h"

#include "lauxlib.h"
#include <pthread.h>
#include "lua.h"
#include "lualib.h"

enum {
    MAX_CALL_ARGS = 6,
    STRING_SLOTS = 4,
    STRING_SLOT_BYTES = 1024,
};

static lua_State *L;
static bool g_started, g_active;
static pthread_t g_lua_thread;
static int g_current_mod = -1;  /* mod whose code is running, for log lines and registrations */

const char *lua_runtime_mod_id(int index) {
    const struct mod_info *mod = mods_enabled_at(index);
    return mod ? mod->id : "?";
}

static void log_line(int mod, const char *text) {
    fprintf(stderr, "[lua] %s: %s\n", lua_runtime_mod_id(mod), text);
}

/* --- Calling Lua safely ------------------------------------------------------------------------ */

static int traceback(lua_State *state) {
    const char *message = lua_tostring(state, 1);
    luaL_traceback(state, state, message ? message : "(error object)", 1);
    return 1;
}

/* Calls the function under its nargs arguments; logs errors. Leaves nresults (or nils) on the stack. */
/* Errors already logged (registry LOGGED_KEY: "<mod>:<message>" -> true), at most this many. */
static const char LOGGED_KEY[] = "boz.logged";
enum { LOGGED_ERRORS_MAX = 256 };
static int g_logged_errors;

static bool protected_call(int mod, int nargs, int nresults) {
    int base = lua_gettop(L) - nargs;
    lua_pushcfunction(L, traceback);
    lua_insert(L, base);
    int saved = g_current_mod;
    g_current_mod = mod;
    int status = lua_pcall(L, nargs, nresults, base);
    g_current_mod = saved;
    lua_remove(L, base);
    if (status != LUA_OK) {
        /* Each error once: a handler that fails every frame keeps the log readable. */
        const char *message = lua_tostring(L, -1);
        lua_runtime_registry_table(L, LOGGED_KEY);
        lua_pushfstring(L, "%d:%s", mod, message ? message : "?");
        bool seen = lua_rawget(L, -2) != LUA_TNIL;
        lua_pop(L, 1);
        if (!seen) {
            g_logged_errors++;
            if (g_logged_errors <= LOGGED_ERRORS_MAX) {
                lua_pushfstring(L, "%d:%s", mod, message ? message : "?");
                lua_pushboolean(L, 1);
                lua_rawset(L, -3);
            }
            log_line(mod, message);
            if (g_logged_errors == LOGGED_ERRORS_MAX) {
                log_line(mod, "(more errors than this are logged each time they happen)");
            }
        }
        lua_pop(L, 1);
        test_mode_note_error(lua_runtime_mod_id(mod), lua_tostring(L, -1));
        lua_pop(L, 1);
        for (int i = 0; i < nresults; ++i) {
            lua_pushnil(L);
        }
        return false;
    }
    return true;
}

/* --- Events and key bindings ------------------------------------------------------------------- */

/* Registry tables: EVENTS[name] = { {fn, mod}, ... }, BINDS[key] = {fn, mod}. */
static const char EVENTS_KEY[] = "boz.events";
static const char BINDS_KEY[] = "boz.binds";
static const char ENVS_KEY[] = "boz.envs";   /* envs[mod index] = the mod's environment */

void lua_runtime_registry_table(lua_State *state, const char *key) {
    if (lua_getfield(state, LUA_REGISTRYINDEX, key) != LUA_TTABLE) {
        lua_pop(state, 1);
        lua_newtable(state);
        lua_pushvalue(state, -1);
        lua_setfield(state, LUA_REGISTRYINDEX, key);
    }
}

static void push_handler(lua_State *state, int fn_index) {
    lua_createtable(state, 0, 3);
    lua_pushvalue(state, fn_index);
    lua_setfield(state, -2, "fn");
    lua_pushinteger(state, g_current_mod);
    lua_setfield(state, -2, "mod");
}

static int api_events_on(lua_State *state) {
    const char *name = luaL_checkstring(state, 1);
    luaL_checktype(state, 2, LUA_TFUNCTION);
    lua_runtime_registry_table(state, EVENTS_KEY);
    if (lua_getfield(state, -1, name) != LUA_TTABLE) {
        lua_pop(state, 1);
        lua_newtable(state);
        lua_pushvalue(state, -1);
        lua_setfield(state, -3, name);
    }
    push_handler(state, 2);
    lua_rawseti(state, -2, (lua_Integer)lua_rawlen(state, -2) + 1);
    return 0;
}

static int api_events_off(lua_State *state) {
    const char *name = luaL_checkstring(state, 1);
    luaL_checktype(state, 2, LUA_TFUNCTION);
    lua_runtime_registry_table(state, EVENTS_KEY);
    if (lua_getfield(state, -1, name) != LUA_TTABLE) {
        return 0;
    }
    int count = (int)lua_rawlen(state, -1);
    for (int i = 1; i <= count; ++i) {
        lua_rawgeti(state, -1, i);
        lua_getfield(state, -1, "fn");
        bool same = lua_rawequal(state, -1, 2);
        lua_pop(state, 2);
        if (same) {
            /* table.remove(list, i) */
            for (int j = i; j < count; ++j) {
                lua_rawgeti(state, -1, j + 1);
                lua_rawseti(state, -2, j);
            }
            lua_pushnil(state);
            lua_rawseti(state, -2, count);
            break;
        }
    }
    return 0;
}

/* Calls one handler entry (at the stack top) with nargs arguments pushed by push_args. Returns
 * true when the handler returned true. A handler that raises an error stays on (one error is
 * no reason to stop a mod): the error is logged the first time it happens. */
static bool call_handler(void (*push_args)(void *), void *user, int nargs) {
    lua_getfield(L, -1, "mod");
    int mod = (int)lua_tointeger(L, -1);
    lua_pop(L, 1);
    lua_getfield(L, -1, "fn");
    push_args(user);
    bool ok = protected_call(mod, nargs, 1);
    bool used = ok && lua_toboolean(L, -1);
    lua_pop(L, 1);
    return used;
}

static bool dispatch_event(const char *name, void (*push_args)(void *), void *user, int nargs) {
    if (!L) {
        return false;
    }
    int top = lua_gettop(L);
    bool used = false;
    lua_runtime_registry_table(L, EVENTS_KEY);
    if (lua_getfield(L, -1, name) == LUA_TTABLE) {
        /* Copy the list so handlers may register or remove handlers while it runs. */
        int count = (int)lua_rawlen(L, -1);
        lua_createtable(L, count, 0);
        for (int i = 1; i <= count; ++i) {
            lua_rawgeti(L, -2, i);
            lua_rawseti(L, -2, i);
        }
        for (int i = 1; i <= count; ++i) {
            lua_rawgeti(L, -1, i);
            used |= call_handler(push_args, user, nargs);
            lua_pop(L, 1);
        }
    }
    lua_settop(L, top);
    return used;
}

static int api_input_bind(lua_State *state) {
    const char *key = luaL_checkstring(state, 1);
    lua_runtime_registry_table(state, BINDS_KEY);
    if (lua_isnoneornil(state, 2)) {
        lua_pushnil(state);
    } else {
        luaL_checktype(state, 2, LUA_TFUNCTION);
        push_handler(state, 2);
    }
    lua_setfield(state, -2, key);
    return 0;
}

/* input.send(action, down): the game action as is, without the "action" event. */
static int api_input_send(lua_State *state) {
    int action = native_input_action_from_name(luaL_checkstring(state, 1));
    if (action < 0) {
        return luaL_argerror(state, 1, "unknown action");
    }
    native_input_send((enum native_action)action, lua_isnone(state, 2) || lua_toboolean(state, 2));
    return 0;
}

/* input.down(action): whether the player holds the action's binding. */
static int api_input_down(lua_State *state) {
    int action = native_input_action_from_name(luaL_checkstring(state, 1));
    if (action < 0) {
        return luaL_argerror(state, 1, "unknown action");
    }
    lua_pushboolean(state, native_input_action_down((enum native_action)action));
    return 1;
}

static int api_input_aiming(lua_State *state) {
    lua_pushboolean(state, native_input_aiming());
    return 1;
}

static int api_input_native(lua_State *state) {
    lua_pushboolean(state, native_input_available());
    return 1;
}

static int api_input_unbind(lua_State *state) {
    lua_settop(state, 1);
    lua_pushnil(state);
    return api_input_bind(state);
}

/* --- Game definition (gamedef/ data: cvars and commands) ------------------------------------ */

static int api_gamedef_cvars(lua_State *state) {
    int count = gamedef_cvar_count();
    lua_createtable(state, count, 0);
    for (int i = 0; i < count; ++i) {
        const struct gamedef_cvar *cvar = gamedef_cvar_at(i);
        lua_createtable(state, 0, 3);
        lua_pushstring(state, cvar->name ? cvar->name : "");
        lua_setfield(state, -2, "name");
        lua_pushstring(state, cvar->type ? cvar->type : "");
        lua_setfield(state, -2, "type");
        lua_pushstring(state, cvar->def ? cvar->def : "");
        lua_setfield(state, -2, "default");
        if (cvar->used_by) {
            lua_pushstring(state, cvar->used_by);
            lua_setfield(state, -2, "used_by");
        }
        lua_pushboolean(state, cvar->lookup_only);
        lua_setfield(state, -2, "lookup_only");
        lua_rawseti(state, -2, i + 1);
    }
    return 1;
}

static int api_gamedef_commands(lua_State *state) {
    int count = gamedef_command_count();
    lua_createtable(state, count, 0);
    for (int i = 0; i < count; ++i) {
        const struct gamedef_command *command = gamedef_command_at(i);
        lua_createtable(state, 0, 2);
        lua_pushstring(state, command->name ? command->name : "");
        lua_setfield(state, -2, "name");
        lua_pushinteger(state, command->id);
        lua_setfield(state, -2, "id");
        if (command->owner) {
            lua_pushstring(state, command->owner);
            lua_setfield(state, -2, "owner");
        }
        lua_rawseti(state, -2, i + 1);
    }
    return 1;
}

/* --- Game memory and calls --------------------------------------------------------------------- */

static uint32_t check_address(lua_State *state, int index) {
    if (lua_type(state, index) == LUA_TSTRING) {
        const char *name = lua_tostring(state, index);
        uint32_t address = game_symbol_address(name);
        if (!address) {
            luaL_error(state, "unknown game symbol %s", name);
        }
        return address;
    }
    lua_Integer value = luaL_checkinteger(state, index);
    if (value < 0x10000 || value > 0xffffffffLL) {
        luaL_error(state, "bad game address 0x%I", (LUA_INTEGER)value);
    }
    return (uint32_t)value;
}

static int api_game_symbol(lua_State *state) {
    uint32_t address = game_symbol_address(luaL_checkstring(state, 1));
    if (!address) {
        lua_pushnil(state);
    } else {
        lua_pushinteger(state, address);
    }
    return 1;
}

static int api_game_base(lua_State *state) {
    lua_pushinteger(state, (lua_Integer)game_image_base());
    return 1;
}

static int api_game_read(lua_State *state) {
    const char *type = luaL_checkstring(state, 1);
    uint32_t address = check_address(state, 2);
    const volatile void *p = GUEST_POINTER(address);
    if (!strcmp(type, "u8")) {
        lua_pushinteger(state, *(const volatile uint8_t *)p);
    } else if (!strcmp(type, "i8")) {
        lua_pushinteger(state, *(const volatile int8_t *)p);
    } else if (!strcmp(type, "u16")) {
        lua_pushinteger(state, *(const volatile uint16_t *)p);
    } else if (!strcmp(type, "i16")) {
        lua_pushinteger(state, *(const volatile int16_t *)p);
    } else if (!strcmp(type, "u32") || !strcmp(type, "ptr")) {
        lua_pushinteger(state, *(const volatile uint32_t *)p);
    } else if (!strcmp(type, "i32")) {
        lua_pushinteger(state, *(const volatile int32_t *)p);
    } else if (!strcmp(type, "f32")) {
        lua_pushnumber(state, *(const volatile float *)p);
    } else if (!strcmp(type, "bool")) {
        lua_pushboolean(state, *(const volatile uint8_t *)p != 0);
    } else if (!strcmp(type, "string")) {
        lua_Integer limit = luaL_optinteger(state, 3, 256);
        const char *text = GUEST_POINTER(address);
        size_t length = 0;
        while ((lua_Integer)length < limit && text[length]) {
            ++length;
        }
        lua_pushlstring(state, text, length);
    } else {
        return luaL_error(state, "unknown type %s (u8 i8 u16 i16 u32 i32 f32 bool ptr string)", type);
    }
    return 1;
}

static int api_game_write(lua_State *state) {
    const char *type = luaL_checkstring(state, 1);
    uint32_t address = check_address(state, 2);
    volatile void *p = GUEST_POINTER(address);
    if (!strcmp(type, "f32")) {
        *(volatile float *)p = (float)luaL_checknumber(state, 3);
    } else if (!strcmp(type, "bool")) {
        *(volatile uint8_t *)p = lua_toboolean(state, 3) ? 1 : 0;
    } else {
        lua_Integer value = luaL_checkinteger(state, 3);
        if (!strcmp(type, "u8") || !strcmp(type, "i8")) {
            *(volatile uint8_t *)p = (uint8_t)value;
        } else if (!strcmp(type, "u16") || !strcmp(type, "i16")) {
            *(volatile uint16_t *)p = (uint16_t)value;
        } else if (!strcmp(type, "u32") || !strcmp(type, "i32") || !strcmp(type, "ptr")) {
            *(volatile uint32_t *)p = (uint32_t)value;
        } else {
            return luaL_error(state, "unknown type %s (u8 i8 u16 i16 u32 i32 f32 bool ptr)", type);
        }
    }
    return 0;
}

static int api_game_call(lua_State *state) {
    /* String arguments: copies the game can read (guest memory). */
    static char (*strings)[STRING_SLOT_BYTES];
    if (!strings && !(strings = guest_calloc(STRING_SLOTS, STRING_SLOT_BYTES))) {
        return luaL_error(state, "game.call: out of guest memory");
    }
    uint32_t target = check_address(state, 1);
    int argc = lua_gettop(state) - 1;
    if (argc > MAX_CALL_ARGS) {
        return luaL_error(state, "game.call takes at most %d arguments", MAX_CALL_ARGS);
    }
    uint32_t args[MAX_CALL_ARGS] = {0};
    int string_slot = 0;
    for (int i = 0; i < argc; ++i) {
        int index = i + 2;
        switch (lua_type(state, index)) {
        case LUA_TNIL:
            args[i] = 0;
            break;
        case LUA_TBOOLEAN:
            args[i] = lua_toboolean(state, index) ? 1 : 0;
            break;
        case LUA_TNUMBER:
            if (!lua_isinteger(state, index)) {
                return luaL_error(state, "argument %d: floats are not supported yet", i + 1);
            }
            args[i] = (uint32_t)lua_tointeger(state, index);
            break;
        case LUA_TSTRING:
            if (string_slot == STRING_SLOTS) {
                return luaL_error(state, "at most %d string arguments", STRING_SLOTS);
            }
            snprintf(strings[string_slot], STRING_SLOT_BYTES, "%s", lua_tostring(state, index));
            args[i] = GUEST_ADDRESS(strings[string_slot++]);
            break;
        default:
            return luaL_error(state, "argument %d: unsupported type %s", i + 1,
                              luaL_typename(state, index));
        }
    }
    uint32_t result = s3e_guest_call(target, MAX_CALL_ARGS, args[0],
                                     args[1], args[2], args[3], args[4], args[5]);
    lua_pushinteger(state, result);
    return 1;
}

static int api_game_alloc(lua_State *state) {
    lua_Integer size = luaL_checkinteger(state, 1);
    if (size < 1 || size > 16 * 1024 * 1024) {
        return luaL_error(state, "game.alloc: size must be 1 byte to 16 MB");
    }
    void *block = guest_calloc(1, (size_t)size);
    if (!block) {
        return luaL_error(state, "game.alloc: out of memory");
    }
    lua_pushinteger(state, (lua_Integer)GUEST_ADDRESS(block));
    return 1;
}

static int api_game_free(lua_State *state) {
    guest_free(GUEST_POINTER((uint32_t)luaL_checkinteger(state, 1)));
    return 0;
}

/* --- Logging and per-mod environments ---------------------------------------------------------- */

static int api_log(lua_State *state) {
    /* Count the arguments first: in Lua 5.4 luaL_buffinit pushes a placeholder onto the stack,
     * which would otherwise be printed as an extra "userdata: 0x..." value. */
    int count = lua_gettop(state);
    luaL_Buffer buffer;
    luaL_buffinit(state, &buffer);
    for (int i = 1; i <= count; ++i) {
        if (i > 1) {
            luaL_addchar(&buffer, ' ');
        }
        luaL_tolstring(state, i, NULL);
        luaL_addvalue(&buffer);
    }
    luaL_pushresult(&buffer);
    log_line(g_current_mod, lua_tostring(state, -1));
    return 0;
}

static void load_into_env(lua_State *state, const char *path, int env_index) {
    if (luaL_loadfilex(state, path, "t") != LUA_OK) {
        lua_error(state);
    }
    lua_pushvalue(state, env_index);
    lua_setupvalue(state, -2, 1); /* _ENV */
}

/* require(name) inside a mod: <mod>/scripts/<name with dots as slashes>.lua, else that folder's
 * init.lua (a package: require("boz") loads scripts/boz/init.lua), run once. */
static int api_require(lua_State *state) {
    const char *name = luaL_checkstring(state, 1);
    int mod = (int)lua_tointeger(state, lua_upvalueindex(1));
    lua_pushvalue(state, lua_upvalueindex(2)); /* env */
    int env = lua_gettop(state);
    lua_pushvalue(state, lua_upvalueindex(3)); /* loaded */
    int loaded = lua_gettop(state);
    if (lua_getfield(state, loaded, name) != LUA_TNIL) {
        return 1;
    }
    lua_pop(state, 1);
    const struct mod_info *info = mods_enabled_at(mod);
    char relative[256];
    snprintf(relative, sizeof(relative), "%s", name);
    for (char *c = relative; *c; ++c) {
        if (*c == '.') {
            *c = '/';
        }
    }
    if (strstr(relative, "..")) {
        return luaL_error(state, "bad module name %s", name);
    }
    char path[1400];
    snprintf(path, sizeof(path), "%s/scripts/%s.lua", info ? info->dir : ".", relative);
    FILE *probe = fopen(path, "rb");
    if (probe) {
        fclose(probe);
    } else {
        snprintf(path, sizeof(path), "%s/scripts/%s/init.lua", info ? info->dir : ".", relative);
    }
    load_into_env(state, path, env);
    lua_pushstring(state, name);
    lua_call(state, 1, 1);
    if (lua_isnil(state, -1)) {
        lua_pop(state, 1);
        lua_pushboolean(state, 1);
    }
    lua_pushvalue(state, -1);
    lua_setfield(state, loaded, name);
    return 1;
}

/* loadscript(name, env) inside a mod: <mod>/scripts/<name>.lua loaded (not run, not cached) with
 * env as its _ENV, so one script can run once per object with its own globals (boz.prefabs runs
 * a prefab's script for every prefab using it, each with its own self). */
static int api_loadscript(lua_State *state) {
    const char *name = luaL_checkstring(state, 1);
    luaL_checktype(state, 2, LUA_TTABLE);
    int mod = (int)lua_tointeger(state, lua_upvalueindex(1));
    const struct mod_info *info = mods_enabled_at(mod);
    char relative[256];
    snprintf(relative, sizeof(relative), "%s", name);
    for (char *c = relative; *c; ++c) {
        if (*c == '.') {
            *c = '/';
        }
    }
    if (strstr(relative, "..")) {
        return luaL_error(state, "bad script name %s", name);
    }
    char path[1400];
    snprintf(path, sizeof(path), "%s/scripts/%s.lua", info ? info->dir : ".", relative);
    load_into_env(state, path, 2);
    return 1;
}

static void add_functions(const char *name, const luaL_Reg *functions) {
    lua_newtable(L);
    luaL_setfuncs(L, functions, 0);
    lua_setglobal(L, name);
}

/* client: what runs the mods. version ("0.4.0-dev"), api (BOZ_LUA_API), arch ("x86", "x64",
 * "arm64"), platform ("windows", "linux", "android") and touch (true on phones: mods can pick
 * a layout for fingers). */
static void open_client_info(void) {
#if defined(__aarch64__)
    const char *arch = "arm64";
#elif defined(__x86_64__) || defined(_M_X64)
    const char *arch = "x64";
#else
    const char *arch = "x86";
#endif
#if defined(__ANDROID__)
    const char *platform = "android";
#elif defined(_WIN32)
    const char *platform = "windows";
#else
    const char *platform = "linux";
#endif
    lua_newtable(L);
    lua_pushstring(L, BOZ_VERSION);
    lua_setfield(L, -2, "version");
    lua_pushinteger(L, BOZ_LUA_API);
    lua_setfield(L, -2, "api");
    lua_pushstring(L, arch);
    lua_setfield(L, -2, "arch");
    lua_pushstring(L, platform);
    lua_setfield(L, -2, "platform");
    lua_pushboolean(L, touch_screen_mode());
    lua_setfield(L, -2, "touch");
    lua_setglobal(L, "client");
}

static void open_api(void) {
    luaL_requiref(L, LUA_GNAME, luaopen_base, 1);
    luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1);
    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1);
    luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1);
    luaL_requiref(L, LUA_UTF8LIBNAME, luaopen_utf8, 1);
    luaL_requiref(L, LUA_COLIBNAME, luaopen_coroutine, 1);
    luaL_requiref(L, LUA_OSLIBNAME, luaopen_os, 1);
    lua_pop(L, 7);
    /* os: keep the clock and time functions only. */
    lua_getglobal(L, "os");
    const char *removed[] = {"execute", "exit", "getenv", "remove", "rename", "tmpname", "setlocale"};
    for (size_t i = 0; i < sizeof(removed) / sizeof(removed[0]); ++i) {
        lua_pushnil(L);
        lua_setfield(L, -2, removed[i]);
    }
    lua_pop(L, 1);
    /* Loading code from files or strings goes through require; dofile/loadfile would escape
     * the mod's environment. */
    lua_pushnil(L);
    lua_setglobal(L, "dofile");
    lua_pushnil(L);
    lua_setglobal(L, "loadfile");

    lua_pushcfunction(L, api_log);
    lua_setglobal(L, "log");
    /* One table every mod sees (mods' own globals are separate), for code several mods carry,
     * like the standard lib, to coordinate. */
    lua_newtable(L);
    lua_setglobal(L, "shared");
    lua_pushcfunction(L, api_log);
    lua_setglobal(L, "print");
    open_client_info();

    static const luaL_Reg events[] = {{"on", api_events_on}, {"off", api_events_off}, {NULL, NULL}};
    static const luaL_Reg input[] = {{"bind", api_input_bind},     {"unbind", api_input_unbind},
                                     {"send", api_input_send},     {"down", api_input_down},
                                     {"aiming", api_input_aiming}, {"native", api_input_native},
                                     {NULL, NULL}};
    static const luaL_Reg gamedef[] = {{"cvars", api_gamedef_cvars},
                                       {"commands", api_gamedef_commands},
                                       {NULL, NULL}};
    static const luaL_Reg game[] = {{"symbol", api_game_symbol}, {"base", api_game_base},
                                    {"read", api_game_read},     {"write", api_game_write},
                                    {"call", api_game_call},     {"alloc", api_game_alloc},
                                    {"free", api_game_free},     {NULL, NULL}};
    add_functions("events", events);
    add_functions("input", input);
    add_functions("gamedef", gamedef);
    lua_settings_open(L);
    lua_assets_open(L);
    lua_network_open(L);
    add_functions("game", game);
    overlay_open_lua(L);
    lua_hooks_open(L);
}

static void run_mod(int index) {
    const struct mod_info *mod = mods_enabled_at(index);
    char path[1200];
    snprintf(path, sizeof(path), "%s/scripts/main.lua", mod->dir);
    FILE *file = fopen(path, "r");
    if (!file) {
        return;
    }
    fclose(file);

    /* env = setmetatable({mod = {...}, require = ...}, {__index = _G}) */
    lua_newtable(L);
    int env = lua_gettop(L);
    lua_createtable(L, 0, 5);
    lua_pushstring(L, mod->id);
    lua_setfield(L, -2, "id");
    lua_pushstring(L, mod->name);
    lua_setfield(L, -2, "name");
    lua_pushstring(L, mod->version);
    lua_setfield(L, -2, "version");
    lua_pushstring(L, mod->dir);
    lua_setfield(L, -2, "dir");
    lua_setfield(L, env, "mod");
    lua_pushinteger(L, index);
    lua_pushvalue(L, env);
    lua_newtable(L);
    lua_pushcclosure(L, api_require, 3);
    lua_setfield(L, env, "require");
    lua_pushinteger(L, index);
    lua_pushcclosure(L, api_loadscript, 1);
    lua_setfield(L, env, "loadscript");
    lua_createtable(L, 0, 1);
    lua_pushglobaltable(L);
    lua_setfield(L, -2, "__index");
    lua_setmetatable(L, env);

    /* Kept for a test script run in the mod's environment (test mode). */
    lua_runtime_registry_table(L, ENVS_KEY);
    lua_pushvalue(L, env);
    lua_rawseti(L, -2, index);
    lua_pop(L, 1);

    if (luaL_loadfilex(L, path, "t") != LUA_OK) {
        log_line(index, lua_tostring(L, -1));
        test_mode_note_error(mod->id, lua_tostring(L, -1));
        lua_settop(L, env - 1);
        return;
    }
    lua_pushvalue(L, env);
    lua_setupvalue(L, -2, 1);
    if (protected_call(index, 0, 0)) {
        fprintf(stderr, "[lua] started %s\n", mod->id);
        g_active = true;
    }
    lua_settop(L, env - 1);
}

/* --- BOZ Test (test mode: --test FILE) ------------------------------------------------------- */

/* test.finish(passed, json): the harness's end; writes the result and exits. */
static int api_test_finish(lua_State *state) {
    bool passed = lua_toboolean(state, 1);
    const char *json = luaL_optstring(state, 2, NULL);
    lua_settings_flush(L);
    test_mode_finish(passed ? TEST_EXIT_PASSED : TEST_EXIT_FAILED, json);
    return 0;
}

static int api_test_finger(lua_State *state) {
    int id = (int)luaL_checkinteger(state, 1);
    const char *action = luaL_checkstring(state, 2);
    float x = (float)luaL_checknumber(state, 3);
    float y = (float)luaL_checknumber(state, 4);
    if (!input_test_finger(id, action, x, y)) {
        static bool warned;
        if (!warned) {
            warned = true;
            log_line(g_current_mod, "test: fingers need touch-screen mode (\"--! touch: true\")");
        }
    }
    return 0;
}

/* test.move(x, y): hold the move stick (x right, y back, as the keys); test.move() lets go. */
static int api_test_move(lua_State *state) {
    if (lua_isnoneornil(state, 1)) {
        native_input_test_move(false, 0, 0);
    } else {
        native_input_test_move(true, (float)luaL_checknumber(state, 1), (float)luaL_checknumber(state, 2));
    }
    return 0;
}

static int api_test_screenshot(lua_State *state) {
    lua_pushboolean(state, test_mode_request_screenshot(luaL_checkstring(state, 1)));
    return 1;
}

static int api_test_errors(lua_State *state) {
    lua_pushinteger(state, test_mode_error_count());
    return 1;
}

/* The enabled mod a test belongs to: --test-mod, else the mod folder holding the file. */
static int test_mod_index(const struct test_options *options) {
    int count = mods_enabled_count();
    for (int i = 0; i < count; ++i) {
        const struct mod_info *mod = mods_enabled_at(i);
        if (options->mod && options->mod[0]) {
            if (!strcmp(mod->id, options->mod)) {
                return i;
            }
            continue;
        }
        size_t length = strlen(mod->dir);
        if (!strncmp(options->file, mod->dir, length) &&
            (options->file[length] == '/' || options->file[length] == '\\')) {
            return i;
        }
    }
    return -1;
}

static void run_test(void) {
    const struct test_options *options = test_mode_options();
    int index = test_mod_index(options);
    if (index < 0) {
        fprintf(stderr, "[test] no enabled mod %s for %s\n", options->mod ? options->mod : "holds",
                options->file);
        test_mode_finish(TEST_EXIT_ERROR, NULL);
        return;
    }
    int top = lua_gettop(L);
    /* env = setmetatable({test = {...}}, {__index = the mod's environment}) */
    lua_newtable(L);
    int env = lua_gettop(L);
    static const luaL_Reg functions[] = {{"finish", api_test_finish},
                                         {"finger", api_test_finger},
                                         {"move", api_test_move},
                                         {"screenshot", api_test_screenshot},
                                         {"errors", api_test_errors},
                                         {NULL, NULL}};
    lua_newtable(L);
    luaL_setfuncs(L, functions, 0);
    lua_pushstring(L, options->role);
    lua_setfield(L, -2, "role");
    lua_pushstring(L, options->file);
    lua_setfield(L, -2, "file");
    lua_pushstring(L, options->out);
    lua_setfield(L, -2, "out");
    lua_setfield(L, env, "test");
    lua_createtable(L, 0, 1);
    lua_runtime_registry_table(L, ENVS_KEY);
    if (lua_rawgeti(L, -1, index) != LUA_TTABLE) {
        /* The mod has no main.lua: its environment is made for the test. */
        lua_pop(L, 1);
        lua_pushglobaltable(L);
    }
    lua_remove(L, -2);
    lua_setfield(L, -2, "__index");
    lua_setmetatable(L, env);

    bool ok = luaL_loadbufferx(L, (const char *)TEST_HARNESS.data, TEST_HARNESS.size,
                               "=test_harness", "t") == LUA_OK;
    if (ok) {
        lua_pushvalue(L, env);
        lua_setupvalue(L, -2, 1);
        ok = protected_call(index, 0, 0);
    } else {
        log_line(index, lua_tostring(L, -1));
    }
    if (ok && luaL_loadfilex(L, options->file, "t") != LUA_OK) {
        log_line(index, lua_tostring(L, -1));
        ok = false;
    } else if (ok) {
        lua_pushvalue(L, env);
        lua_setupvalue(L, -2, 1);
        ok = protected_call(index, 0, 0);
    }
    lua_settop(L, top);
    if (!ok) {
        test_mode_finish(TEST_EXIT_ERROR, NULL);
    }
    g_active = true;
}

bool lua_runtime_start(void) {
    if (g_started) {
        return g_active;
    }
    g_started = true;
    int count = mods_enabled_count();
    bool any_script = false;
    for (int i = 0; i < count; ++i) {
        char path[1200];
        snprintf(path, sizeof(path), "%s/scripts/main.lua", mods_enabled_at(i)->dir);
        FILE *file = fopen(path, "r");
        if (file) {
            fclose(file);
            any_script = true;
        }
    }
    if (!any_script && !test_mode_active()) {
        return false;
    }
    g_lua_thread = pthread_self();
    L = luaL_newstate();
    if (!L) {
        fprintf(stderr, "[lua] cannot create the Lua state\n");
        return false;
    }
    open_api();
    for (int i = 0; i < count; ++i) {
        run_mod(i);
    }
    if (test_mode_active()) {
        run_test();
    }
    return g_active;
}

static void push_frame_args(void *user) {
    lua_pushnumber(L, *(const double *)user);
}

void lua_runtime_frame(double dt) {
    lua_runtime_start();
    if (!L) {
        return;
    }
    dispatch_event("frame", push_frame_args, &dt, 1);
    lua_network_poll(L);
    lua_settings_flush(L);
}

struct key_args {
    const char *name;
    bool down, repeat;
};

static void push_key_args(void *user) {
    const struct key_args *key = user;
    lua_pushstring(L, key->name);
    lua_pushboolean(L, key->down);
    lua_pushboolean(L, key->repeat);
}

static void push_nothing(void *user) {
    (void)user;
}

bool lua_runtime_key(const char *name, bool down, bool repeat) {
    if (!L || !name || !name[0]) {
        return false;
    }
    bool used = false;
    if (down && !repeat) {
        int top = lua_gettop(L);
        lua_runtime_registry_table(L, BINDS_KEY);
        if (lua_getfield(L, -1, name) == LUA_TTABLE) {
            call_handler(push_nothing, NULL, 0);
            used = true;
        }
        lua_settop(L, top);
    }
    struct key_args args = {name, down, repeat};
    used |= dispatch_event("key", push_key_args, &args, 3);
    return used;
}

struct action_args {
    const char *name;
    bool down;
};

static void push_action_args(void *user) {
    const struct action_args *action = user;
    lua_pushstring(L, action->name);
    lua_pushboolean(L, action->down);
}

bool lua_runtime_action(const char *name, bool down) {
    struct action_args args = {name, down};
    return dispatch_event("action", push_action_args, &args, 2);
}

lua_State *lua_runtime_state(void) {
    return L;
}

bool lua_runtime_on_lua_thread(void) {
    return L && pthread_equal(pthread_self(), g_lua_thread);
}

int lua_runtime_current_mod(void) {
    return g_current_mod;
}

bool lua_runtime_pcall(int mod, int nargs, int nresults) {
    return protected_call(mod, nargs, nresults);
}

void lua_runtime_log(int mod, const char *text) {
    log_line(mod, text);
}

bool lua_runtime_active(void) {
    return g_active;
}
