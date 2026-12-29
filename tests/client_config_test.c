#include "client_config.h"
#include "test_support.h"
#include "posix_compat.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void write_file(const char *path, const char *text) {
    FILE *file = fopen(path, "w");
    assert(file);
    fputs(text, file);
    fclose(file);
}

static void expect_env(const char *name, const char *value) {
    const char *actual = getenv(name);
    if (!value) {
        assert(!actual);
    } else {
        assert(actual && strcmp(actual, value) == 0);
    }
}

int main(void) {
    char root[1024];
    assert(test_temp_dir(root, sizeof(root), "client_config_test"));
    char path[256];
    snprintf(path, sizeof(path), "%s/client.ini", root);

    /* First run writes the default file, whose values match the built-in defaults. */
    unsetenv("BOZ_WINDOWED");
    unsetenv("BOZ_VSYNC");
    unsetenv("BOZ_FPS");
    unsetenv("BOZ_MOUSE_SENS");
    unsetenv("BOZ_TRACE_STATUS");
    unsetenv("BOZ_PERF_STATS");
    unsetenv("BOZ_TRACE_NET");
    unsetenv("BOZ_PLAYER_NAME");
    unsetenv("BOZ_FOV");
    unsetenv("BOZ_ADS_FOV_AFFECTED");
    unsetenv("BOZ_CTRL_LOOK_SENS");
    unsetenv("BOZ_CTRL_AIM_SENS");
    unsetenv("BOZ_CTRL_DEADZONE");
    unsetenv("BOZ_CTRL_INVERT_Y");
    unsetenv("BOZ_CTRL_SPRINT_TOGGLE");
    unsetenv("BOZ_CTRL_HOLD_AIM");
    client_config_load(root);
    assert(access(path, R_OK) == 0);
    expect_env("BOZ_FOV", NULL);   /* empty: each map's own field of view */
    expect_env("BOZ_ADS_FOV_AFFECTED", "0");
    expect_env("BOZ_CTRL_LOOK_SENS", "5.00");
    expect_env("BOZ_CTRL_AIM_SENS", "0.80");
    expect_env("BOZ_CTRL_DEADZONE", "18");
    expect_env("BOZ_CTRL_INVERT_Y", "0");
    expect_env("BOZ_CTRL_SPRINT_TOGGLE", "1");
    expect_env("BOZ_CTRL_HOLD_AIM", "1");
    expect_env("BOZ_WINDOWED", "0");
    expect_env("BOZ_VSYNC", "1");
    expect_env("BOZ_FPS", NULL);
    expect_env("BOZ_MOUSE_SENS", "12000");
    expect_env("BOZ_TRACE_STATUS", NULL);
    expect_env("BOZ_PERF_STATS", NULL);
    expect_env("BOZ_TRACE_NET", NULL);
    expect_env("BOZ_PLAYER_NAME", NULL);   /* empty: s3e_config.c picks a name per PC */
    for (int i = 0; i < CLIENT_BINDING_COUNT; ++i) {   /* every binding is in the file */
        assert(!strcmp(client_config_key_binding(CLIENT_BINDINGS[i].action), CLIENT_BINDINGS[i].defaults));
    }
    for (int i = 0; i < CLIENT_CONTROLLER_BINDING_COUNT; ++i) {
        assert(!strcmp(client_config_controller_binding(CLIENT_CONTROLLER_BINDINGS[i].action),
                       CLIENT_CONTROLLER_BINDINGS[i].defaults));
    }

    /* [display] fov: the game's number, 20-140; [network] servers is the launcher's list. */
    {
        float degrees = 0.0f;
        assert(fov_parse("90", &degrees) && degrees == 90.0f);
        assert(fov_parse("62.5", &degrees) && degrees == 62.5f);
        assert(!fov_parse("10", &degrees) && !fov_parse("141", &degrees));
        assert(!fov_parse("", &degrees) && !fov_parse("wide", &degrees) && !fov_parse("90x", &degrees));
        unsetenv("BOZ_FOV");
        unsetenv("BOZ_MULTIPLAYER_SERVER");
        write_file(path, "[display]\nfov = 85\n[network]\nserver = boz.example\nservers = boz.example,other.example\n");
        client_config_load(root);
        expect_env("BOZ_FOV", "85");
        expect_env("BOZ_MULTIPLAYER_SERVER", "boz.example");
        unsetenv("BOZ_FOV");
        write_file(path, "[display]\nfov = 400\n");
        client_config_load(root);
        expect_env("BOZ_FOV", NULL);   /* out of range: ignored */
    }

    /* File values apply; variables already set by the user win; comments and bad lines are
     * skipped. */
    unsetenv("BOZ_WINDOWED");
    unsetenv("BOZ_VSYNC");
    unsetenv("BOZ_DISPLAY");
    unsetenv("BOZ_STRETCH");
    unsetenv("BOZ_LOOK_MODE");
    unsetenv("BOZ_ADS_FOV_AFFECTED");
    unsetenv("BOZ_CTRL_LOOK_SENS");
    unsetenv("BOZ_CTRL_HOLD_AIM");
    setenv("BOZ_MOUSE_SENS", "500", 1);
    write_file(path, "[display]\n"
                     "fullscreen = false  # windowed\n"
                     "vsync = adaptive\n"
                     "fps_limit = 144\n"
                     "resolution = 1920x1080\n"
                     "scaling = stretch\n"
                     "ads_fov_affected = true\n"
                     "nonsense\n"
                     "[input]\n"
                     "mouse_sensitivity = 30000\n"
                     "look_mode = swipe\n"
                     "look_mode_typo = x\n"
                     "[keys]\n"
                     "crouch = C, Left Ctrl\n"
                     "melee =\n"
                     "[controller]\n"
                     "look_sensitivity = 9.50\n"
                     "hold_to_aim = false\n"
                     "melee = B\n"
                     "[performance]\n"
                     "stats = true\n"
                     "[debug]\n"
                     "status = true\n"
                     "log_network = true\n");
    client_config_load(root);
    expect_env("BOZ_WINDOWED", "1");
    expect_env("BOZ_VSYNC", "-1");
    expect_env("BOZ_FPS", "144");
    expect_env("BOZ_DISPLAY", "1920x1080");
    expect_env("BOZ_STRETCH", "1");
    expect_env("BOZ_MOUSE_SENS", "500");
    expect_env("BOZ_LOOK_MODE", "swipe");
    expect_env("BOZ_TRACE_STATUS", "1");
    expect_env("BOZ_PERF_STATS", "1");
    expect_env("BOZ_TRACE_NET", "1");
    expect_env("BOZ_ADS_FOV_AFFECTED", "1");
    expect_env("BOZ_CTRL_LOOK_SENS", "9.50");
    expect_env("BOZ_CTRL_HOLD_AIM", "0");
    assert(strcmp(client_config_key_binding("crouch"), "C, Left Ctrl") == 0);
    assert(strcmp(client_config_key_binding("melee"), "") == 0);
    assert(strcmp(client_config_key_binding("shoot"), "Mouse1") == 0); /* from the first load */
    assert(client_config_key_binding("jump") == NULL);
    assert(strcmp(client_config_controller_binding("melee"), "B") == 0);
    assert(strcmp(client_config_controller_binding("shoot"), "RT") == 0);

    unlink(path);
    rmdir(root);
    puts("ok client_config");
    return 0;
}
