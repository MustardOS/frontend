#pragma once

#include <stdint.h>
#include <linux/input.h>
#include <mux/mux.h>

extern int key_show;
extern int key_curr;
extern int key_map;

extern mux_item_t *key_entry;
extern mux_item_t *num_entry;
extern mux_item_t *hex_entry;

extern const char *key_lower_map[];
extern const char *key_upper_map[];
extern const char *key_special_map[];
extern const char *key_number_map[];
extern const char *key_hex_map[];

// include_numpad: 0 = alpha only, 1 = w/numpad, 2 = w/hexpad
void init_osk(
    mux_item_t *ui_pnl_entry, mux_item_t *ui_txt_entry, int include_numpad, int is_password, uint16_t max_len
);

void osk_handler(mux_signal_t *e);

void apply_osk_theme(mux_item_t *osk);

void reset_osk(mux_item_t *osk);

void close_osk(mux_item_t *osk, mux_focus_list_t *ui, mux_item_t *entry, mux_item_t *panel);

void key_up(void);

void key_down(void);

void key_left(void);

void key_right(void);

void key_swap(void);

void key_swap_back(void);

void key_backspace(mux_item_t *entry);

void key_clear(mux_item_t *entry);

void key_space(mux_item_t *entry);

void osk_show(mux_item_t *panel);

void osk_hide(mux_item_t *panel);

void osk_refresh_labels(void);

void osk_screen_reset(void);

void process_key_event(const struct input_event *ev, mux_item_t *entry);

char get_shifted_char(uint16_t key);
