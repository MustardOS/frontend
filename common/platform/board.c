#include <fcntl.h>
#include <linux/input.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <common/platform/board.h>
#include <common/platform/device.h>
#include <common/runtime/log.h>

#define BOARD_TITLE_FILE "/run/muos/board_title"

#define NO_EVENT_OFFSET {board_event_offset_none, nop, 0}

#define TOUCH_EVENT_OFFSET(FROM, ADD) {board_event_offset_touch, FROM, ADD}

static const board_info_t board_table[] = {
    {"MustardOS QEMU", "qemu-x86_64", board_special_none, nop, nop, nop, NO_EVENT_OFFSET, regular},

    {"Generic H36S", "gcs-h36s", board_special_none, nop, nop, nop, NO_EVENT_OFFSET, regular},
    {"Generic L35", "rk-l35", board_special_none, nop, ev0, nop, NO_EVENT_OFFSET, regular},
    {"MagicX Zero28", "mgx-zero28", board_special_none, nop, nop, nop, NO_EVENT_OFFSET, regular},
    {"Miyoo A30", "miyoo-a30", board_special_none, nop, ev0, nop, NO_EVENT_OFFSET, regular},
    {"Miyoo Flip", "miyoo-flip", board_special_none, nop, ev2, ev1, NO_EVENT_OFFSET, regular},
    {"Miyoo Mini", "miyoo-mini", board_special_none, nop, by_name, nop, NO_EVENT_OFFSET, regular},
    {"Miyoo Mini v4", "miyoo-mini-v4", board_special_none, nop, by_name, nop, NO_EVENT_OFFSET, regular},
    {"Miyoo Mini Plus", "miyoo-mini-plus", board_special_none, nop, by_name, nop, NO_EVENT_OFFSET, regular},
    {"Miyoo Mini Flip", "miyoo-mini-flip", board_special_none, nop, by_name, ev1, NO_EVENT_OFFSET, regular},

    {"Anbernic RG28-H", "rg28xx-h", board_special_h700, nop, ev0, nop, NO_EVENT_OFFSET, regular},
    {"Anbernic RG34-H", "rg34xx-h", board_special_h700, nop, ev0, nop, NO_EVENT_OFFSET, regular},
    {"Anbernic RG34-SP", "rg34xx-sp", board_special_h700, nop, ev0, ev0, NO_EVENT_OFFSET, regular},

    {"Anbernic RG35-2024", "rg35xx-2024", board_special_h700, nop, ev0, nop, NO_EVENT_OFFSET, regular},
    {"Anbernic RG35-H", "rg35xx-h", board_special_h700, nop, ev0, nop, NO_EVENT_OFFSET, regular},
    {"Anbernic RG35-OG", "rg35xx-og", board_special_none, nop, ev0, nop, NO_EVENT_OFFSET, regular},
    {"Anbernic RG35-PLUS", "rg35xx-plus", board_special_h700, nop, ev0, nop, NO_EVENT_OFFSET, regular},
    {"Anbernic RG35-PRO", "rg35xx-pro", board_special_h700, nop, ev0, nop, NO_EVENT_OFFSET, regular},
    {"Anbernic RG35-SP", "rg35xx-sp", board_special_h700, nop, ev0, ev0, NO_EVENT_OFFSET, regular},

    {"Anbernic RG40-H", "rg40xx-h", board_special_h700, nop, ev0, nop, NO_EVENT_OFFSET, regular},
    {"Anbernic RG40-V", "rg40xx-v", board_special_h700, nop, ev0, nop, NO_EVENT_OFFSET, regular},

    {"Anbernic RGCUBE-H", "rgcubexx-h", board_special_h700, nop, ev0, nop, NO_EVENT_OFFSET, regular},
    {"Anbernic RGSP", "rgsp", board_special_h700, nop, ev0, ev0, NO_EVENT_OFFSET, regular},
    {"Anbernic RG300X", "rg300x", board_special_none, ev3, ev3, nop, NO_EVENT_OFFSET, regular},
    {"Anbernic RG ARC-D", "rg-arc-d", board_special_none, nop, ev0, nop, NO_EVENT_OFFSET, regular},
    {"Anbernic Vita Pro", "rg-vita-pro", board_special_vita_pro, ev7, ev0, nop, TOUCH_EVENT_OFFSET(ev7, 1), regular},

    {"Batlexp G350", "rk-g350-v", board_special_g350, ev3, ev0, nop, NO_EVENT_OFFSET, regular},
    {"GKD Bubble", "rk-bubble", board_special_none, ev1, ev0, nop, NO_EVENT_OFFSET, regular},
    {"MagicX XU Mini M", "rk-xu-mini-m", board_special_none, ev4, ev0, nop, NO_EVENT_OFFSET, regular},
    {"GKD Pixel 2", "rk-pixel-2", board_special_pixel_2, ev1, nop, nop, NO_EVENT_OFFSET, regular},

    {"Powkiddy RGB20 Pro", "pwk-rgb20pro", board_special_none, ev1, ev0, nop, NO_EVENT_OFFSET, regular},
    {"Powkiddy RGB30", "pwk-rgb30", board_special_none, nop, ev0, nop, NO_EVENT_OFFSET, regular},
    {"Powkiddy V10", "pwk-v10", board_special_none, nop, ev0, nop, NO_EVENT_OFFSET, regular},
    {"Powkiddy V20", "pwk-v20", board_special_none, nop, nop, nop, NO_EVENT_OFFSET, regular},
    {"Powkiddy V90S", "pwk-v90s", board_special_none, nop, nop, nop, NO_EVENT_OFFSET, regular},
    {"Powkiddy X55", "pwk-x55", board_special_none, nop, ev0, nop, NO_EVENT_OFFSET, regular},

    {"TrimUI Brick", "tui-brick", board_special_tui_brick, nop, ev1, nop, NO_EVENT_OFFSET, goofy},
    {"TrimUI Brick Pro", "tui-brick-pro", board_special_tui_brick_pro, nop, ev1, nop, NO_EVENT_OFFSET, goofy},
    {"TrimUI Smart Pro", "tui-spoon", board_special_tui_spoon, ev0, ev1, nop, NO_EVENT_OFFSET, goofy},
    {"TrimUI Smart Pro S", "tui-smpro-s", board_special_tui_smpro_s, ev0, ev2, nop, NO_EVENT_OFFSET, goofy},
};

#define BOARD_TABLE_SIZE (sizeof(board_table) / sizeof(board_table[0]))

static const board_info_t *current_board = NULL;

static int board_event_offset_enabled(const board_event_offset_t *event_offset) {
    switch (event_offset->condition) {
        case board_event_offset_touch:
            return device.board.has_touch != 0;
        case board_event_offset_none:
        default:
            return 0;
    }
}

static int board_adjust_event_index(const int event_index) {
    if (event_index == nop) return event_index;

    const board_event_offset_t *event_offset = &current_board->event_offset;

    if (!board_event_offset_enabled(event_offset)) return event_index;
    if (event_offset->from_event == nop) return event_index;
    if (event_index < event_offset->from_event) return event_index;

    return event_index + event_offset->offset;
}

void board_init(const char *code) {
    current_board = NULL;

    for (size_t i = 0; i < BOARD_TABLE_SIZE; i++) {
        if (strcmp(code, board_table[i].code) == 0) {
            current_board = &board_table[i];
            break;
        }
    }

    if (!current_board) {
        LOG_WARN("board", "Unknown Board: %s", code);
        return;
    }

    LOG_INFO(
        "board", "Detected Board: %s (%s) (Special: %d)", current_board->name, current_board->code,
        current_board->special
    );

    if (access(BOARD_TITLE_FILE, F_OK) == 0) return;

    FILE *title = fopen(BOARD_TITLE_FILE, "w");
    if (!title) return;

    fprintf(title, "%s\n", current_board->name);
    fclose(title);
}

const board_info_t *board_current(void) {
    return current_board;
}

const char *board_name(void) {
    return current_board ? current_board->name : "Unknown";
}

board_special_t board_special(void) {
    return current_board ? current_board->special : board_special_none;
}

int board_is(const board_special_t type) {
    return board_special() == type;
}

int board_is_special(void) {
    return board_special() != board_special_none;
}

int board_layout_map_swap(void) {
    return current_board ? current_board->layout_map_swap : 0;
}

#define KEY_EVENT_SCAN 32

static int volume_event_probed = 0;
static int volume_event_cached = nop;

static int board_key_bit_set(const unsigned long *bits, const int bit) {
    const int word = bit / (int) (8 * sizeof(unsigned long));
    const int off = bit % (int) (8 * sizeof(unsigned long));

    return (bits[word] >> off) & 1UL;
}

/*
 * The volume keys do not live on a stable event node. On the GKD Pixel 2 the
 * gpio-keys and joypad drivers probe about 20 ms apart, so event0 and event1
 * swap between boots and a hardcoded index is right only some of the time.
 *
 * A device that needs this names its volume input in board/vol_name. Find the
 * node by that name instead, and confirm it really carries both volume keys
 * before trusting it. Anything unexpected falls back to the board table.
 */
static int board_probe_event_index(const char *wanted, const int first, const int second) {
    for (int idx = 0; idx < KEY_EVENT_SCAN; idx++) {
        char path[32];
        snprintf(path, sizeof(path), "/dev/input/event%d", idx);

        const int fd = open(path, O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;

        char name[128] = {0};
        unsigned long keys[(KEY_MAX / (8 * sizeof(unsigned long))) + 1] = {0};
        int match = 0;

        if (ioctl(fd, EVIOCGNAME(sizeof(name)), name) >= 0 && strcmp(name, wanted) == 0
            && ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keys)), keys) >= 0 && board_key_bit_set(keys, first)
            && board_key_bit_set(keys, second)) {
            match = 1;
        }

        close(fd);

        if (match) return idx;
    }

    return nop;
}

static int board_probe_volume_event_index(void) {
    const int key_up = device.board.vol_key_up > 0 ? device.board.vol_key_up : KEY_VOLUMEUP;
    const int key_down = device.board.vol_key_down > 0 ? device.board.vol_key_down : KEY_VOLUMEDOWN;

    return board_probe_event_index(device.board.vol_name, key_up, key_down);
}

int board_volume_event_index(void) {
    const int table_index = current_board ? board_adjust_event_index(current_board->vol_event) : nop;

    /* Only probe when the device names its volume input - everyone else keeps the table. */
    if (table_index == nop || !device.board.vol_name[0]) return table_index;

    if (!volume_event_probed) {
        volume_event_probed = 1;
        volume_event_cached = board_probe_volume_event_index();

        if (volume_event_cached != nop && volume_event_cached != table_index) {
            LOG_INFO(
                "board", "Volume keys found on event%d, board table said event%d", volume_event_cached, table_index
            );
        } else if (volume_event_cached == nop) {
            LOG_WARN(
                "board", "No '%s' device with volume keys, using board table event%d", device.board.vol_name,
                table_index
            );
        }
    }

    return volume_event_cached != nop ? volume_event_cached : table_index;
}

int board_power_event_index(void) {
    if (current_board && current_board->pwr_event == by_name)
        return board_probe_event_index(device.board.pwr_name, KEY_POWER, KEY_POWER);

    return current_board ? board_adjust_event_index(current_board->pwr_event) : nop;
}

int board_lid_event_index(void) {
    return current_board ? board_adjust_event_index(current_board->lid_event) : nop;
}
