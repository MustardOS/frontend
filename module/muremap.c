#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <time.h>
#include <common/compat/sdl.h>

#define GCB_PATH_MAIN "/usr/lib/gamecontrollerdb.txt"
#define GCB_PATH_USER "/opt/muos/share/info/gamecontrollerdb/user.txt"

#define SLOT_COUNT     23
#define AXIS_THRESHOLD 16384

typedef struct {
    const char *gc_key;
    const char *label;
    int is_axis;
} slot_def;

static const slot_def slots[SLOT_COUNT] = {
    {"a", "A", 0},
    {"b", "B", 0},
    {"c", "C", 0},
    {"x", "X", 0},
    {"y", "Y", 0},
    {"z", "Z", 0},
    {"leftshoulder", "L1", 0},
    {"rightshoulder", "R1", 0},
    {"lefttrigger", "L2", 0},
    {"righttrigger", "R2", 0},
    {"leftstick", "L3", 0},
    {"rightstick", "R3", 0},
    {"start", "Start", 0},
    {"back", "Select", 0},
    {"guide", "Menu", 0},
    {"dpup", "DPAD Up", 0},
    {"dpdown", "DPAD Down", 0},
    {"dpleft", "DPAD Left", 0},
    {"dpright", "DPAD Right", 0},
    {"leftx", "Left X", 1},
    {"lefty", "Left Y", 1},
    {"rightx", "Right X", 1},
    {"righty", "Right Y", 1},
};

static char phys[SLOT_COUNT][32];
static volatile sig_atomic_t quit = 0;
static volatile sig_atomic_t skip = 0;
static volatile time_t last_interrupt = 0;

static void handle_signal(const int sig) {
    if (sig != SIGINT) {
        quit = 1;
        return;
    }

    const time_t now = time(NULL);

    if (last_interrupt != 0 && now - last_interrupt <= 1) {
        quit = 1;
    } else {
        skip = 1;
    }

    last_interrupt = now;
}

static int capture_event(const int slot_idx, char *out) {
    printf("  >> Press the physical input for [%s]  (or Ctrl-C to skip)... ", slots[slot_idx].label);
    fflush(stdout);

    SDL_Event ev;
    while (!quit && !skip) {
        if (!SDL_WaitEventTimeout(&ev, 250)) continue;

        switch (ev.type) {
            case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
                snprintf(out, 32, "b%d", ev.jbutton.button);
                printf("b%d\n", ev.jbutton.button);
                return 1;
            case SDL_EVENT_JOYSTICK_HAT_MOTION:
                if (ev.jhat.value == SDL_HAT_CENTERED) continue;
                snprintf(out, 32, "h%d.%d", ev.jhat.hat, ev.jhat.value);
                printf("h%d.%d\n", ev.jhat.hat, ev.jhat.value);
                return 1;
            case SDL_EVENT_JOYSTICK_AXIS_MOTION: {
                const int16_t val = ev.jaxis.value;
                if (val < -AXIS_THRESHOLD || val > AXIS_THRESHOLD) {
                    const int axis = ev.jaxis.axis;
                    if (slots[slot_idx].is_axis) {
                        snprintf(out, 32, "a%d", axis);
                        printf("a%d\n", axis);
                    } else {
                        snprintf(out, 32, "%sa%d", val > 0 ? "+" : "-", axis);
                        printf("%sa%d\n", val > 0 ? "+" : "-", axis);
                    }
                    return 1;
                }
                break;
            }
            case SDL_EVENT_QUIT:
                quit = 1;
                break;
            default:
                break;
        }
    }

    skip = 0;
    printf("%s\n", quit ? "(stopping)" : "(skipped)");

    return 0;
}

static void build_mapping_line(const char *guid, const char *name, char *buf) {
    int n = snprintf(buf, 4096, "%s,%s", guid, name);

    for (int i = 0; i < SLOT_COUNT; i++) {
        if (phys[i][0]) n += snprintf(buf + n, 4096 - (size_t) n, ",%s:%s", slots[i].gc_key, phys[i]);
    }

    snprintf(buf + n, 4096 - (size_t) n, ",platform:Linux,");
}

int main(const int argc, char **argv) {
    const char *output_file = NULL;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--output") == 0 && i + 1 < argc) {
            output_file = argv[++i];
        } else {
            fprintf(stderr, "Usage: muremap [--output <file>]\n");
            return 1;
        }
    }

    signal(SIGINT, handle_signal);
    signal(SIGTERM, handle_signal);

    if (!SDL_Init(SDL_INIT_JOYSTICK | SDL_INIT_GAMEPAD)) {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    SDL_AddGamepadMappingsFromFile(GCB_PATH_MAIN);
    SDL_AddGamepadMappingsFromFile(GCB_PATH_USER);

    SDL_SetJoystickEventsEnabled(true);
    SDL_PumpEvents();
    SDL_UpdateJoysticks();

    int num = 0;
    SDL_JoystickID *ids = SDL_GetJoysticks(&num);
    if (!ids || num <= 0) {
        SDL_free(ids);
        fprintf(stderr, "No joystick/controller detected.\n");
        SDL_Quit();
        return 1;
    }

    SDL_Joystick *joy = SDL_OpenJoystick(ids[0]);
    SDL_free(ids);
    if (!joy) {
        fprintf(stderr, "Failed to open joystick: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    char guid[64];
    const SDL_GUID joy_guid = SDL_GetJoystickGUID(joy);
    SDL_GUIDToString(joy_guid, guid, sizeof(guid));

    const char *name = SDL_GetJoystickName(joy);
    if (!name) name = "Unknown";

    printf("muremap - MustardOS Input Remap Tool\n");
    printf("================================\n");
    printf("Device : %s\n", name);
    printf("GUID   : %s\n", guid);
    printf(
        "Axes   : %d   Buttons: %d   Hats: %d\n\n", SDL_GetNumJoystickAxes(joy), SDL_GetNumJoystickButtons(joy),
        SDL_GetNumJoystickHats(joy)
    );
    printf("Press each physical input when prompted.\n");
    printf("Press Ctrl-C during a prompt to skip that slot.\n");
    printf("Press it twice in a row to stop and print what you have.\n\n");

    memset(phys, 0, sizeof(phys));

    for (int i = 0; i < SLOT_COUNT && !quit; i++) {
        capture_event(i, phys[i]);
    }

    char mapping[4096];
    build_mapping_line(guid, name, mapping);

    printf("\n── Result ──────────────────────────────────────────────────────\n");
    printf("%s\n", mapping);
    printf("────────────────────────────────────────────────────────────────\n\n");

    if (output_file) {
        FILE *f = fopen(output_file, "w");
        if (!f) {
            perror(output_file);
        } else {
            fprintf(f, "# muremap output\n%s\n", mapping);
            fclose(f);
            printf("Written to: %s\n", output_file);
        }
    }

    SDL_CloseJoystick(joy);
    SDL_Quit();

    return 0;
}
