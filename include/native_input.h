#ifndef BOZ_NATIVE_INPUT_H
#define BOZ_NATIVE_INPUT_H

/* Native PC controls: mouse look, movement and actions go straight to the game's player code
 * instead of through the emulated Xperia Play touchpads and keys. The addresses come from the
 * game definition (gamedef/); without them, or in Dead Ops Arcade, the client keeps using the
 * touchpads. Everything here runs on the game thread. */

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The game's button actions (CInputManager::OnInputAction). */
enum native_action {
    NATIVE_SHOOT,
    NATIVE_AIM,
    NATIVE_RELOAD,
    NATIVE_USE,
    NATIVE_MELEE,
    NATIVE_GRENADE,
    NATIVE_TACTICAL,
    NATIVE_CROUCH,
    NATIVE_FIRE_MODE,
    NATIVE_SWITCH_WEAPON,
    NATIVE_ACTION_COUNT,
};

enum native_match {
    NATIVE_MATCH_NONE,     /* menus, loading, or a match that is paused */
    NATIVE_MATCH_ZOMBIES,
    NATIVE_MATCH_DEAD_OPS,
};

/* Finds the game functions and installs the hooks. Call once on the game thread after the image
 * is mapped and gamedef is loaded. False when native controls are unavailable. */
bool native_input_init(void);
bool native_input_available(void);

/* Which match is running unpaused right now (its player update ran in the last moments). */
enum native_match native_input_match(void);

/* Mouse movement in counts since the last call; applied at the player's next update. */
void native_input_look(float dx, float dy);

/* Controller right stick look in [-1, 1] over dt_ms milliseconds; applied at the next FixedStep
 * using the [controller] sensitivity settings. */
void native_input_controller_look(float rx, float ry, uint64_t dt_ms);

/* The movement keys: x right, y back (forward is negative), length at most 1. Sent once per
 * frame while non-zero. */
void native_input_move(float x, float y, bool sprint);

/* Controller left stick movement in [-1, 1]; applied at FixedStep so it works on all Android HUD
 * schemes without blocking on-screen touch controls when idle. */
void native_input_controller_move(float x, float y, bool sprint);

/* BOZ Test: hold the move stick at x, y (as native_input_move) in place of the keys; off lets
 * the keys move again. */
void native_input_test_move(bool on, float x, float y);

/* Action names as Lua sees them ("shoot", "aim", ...), and back; -1 for an unknown name. */
const char *native_input_action_name(enum native_action action);
int native_input_action_from_name(const char *name);

/* A button changed. Repeated calls with the same state are ignored. Mods see it first (the Lua
 * "action" event) and may keep it from the game. */
void native_input_action(enum native_action action, bool down);
/* Sends an action to the game as is: no mod event, no repeat check (input.send). */
void native_input_send(enum native_action action, bool down);
bool native_input_action_down(enum native_action action);

/* True while the player is aiming down sights. */
bool native_input_aiming(void);

/* True while the player's weapon is currently reloading. */
bool native_input_reloading(void);

/* Lets go of everything held and drops pending look (leaving game mode). */
void native_input_release(void);

#ifdef __cplusplus
}
#endif

#endif
