#pragma once

#include <mux/mux.h>
#include <common/platform/input.h>
#include <common/base/options.h>

extern mux_item_t *ui_lbl_datetime;
extern mux_item_t *ui_sta_capacity;
extern mux_item_t *ui_lbl_message;
extern mux_item_t *ui_pnl_message;

extern char mux_module[MAX_BUFFER_SIZE];
extern uint32_t screen_switch_start;
extern char mux_dim[15];
extern int msgbox_active;
extern mux_item_t *msgbox_element;
extern int progress_onscreen;
extern int block_input;
extern int page_nav_blocked;
extern int last_idle;
extern int current_brightness;
extern int current_volume;
extern int is_blank;
extern int config_auth;
extern int idle_state_exists;
extern int notify_drop_exists;
extern int hdmi_refresh_exists;
extern int theme_live_exists;
extern int theme_live_reload;
extern char theme_live_target[32];
extern int theme_request_exists;
extern int theme_request_pending;
extern int blank_exists;
extern unsigned idle_state_changes;
extern unsigned notify_drop_changes;
extern unsigned saver_type_changes;
extern unsigned charging_changes;
extern unsigned brightness_config_changes;
extern unsigned volume_config_changes;
extern int hdmi_mode;
extern int g350_menu_pressed;

struct screen_dimension {
    int width;
    int height;
};

void detach_parent_process(void);

void refresh_screen(const mux_item_t *screen, int flush);

mux_timer_t *mux_get_refresh_timer(void);

void mux_refresh_wake(void);

void safe_quit(int exit_status);

void init_module(const char *module);

void init_display(void);

void init_input(mux_input_options *opts, int def_combo);

void init_timer(void (*ui_refresh_task)(mux_timer_t *), void (*update_system_info)(const mux_timer_t *));

void timer_suspend_all(void);

void timer_resume_all(void);

void timer_destroy_all(void);

void init_fonts(void);

void init_fonts_preview(void);

void init_theme(int panel_init, int long_mode);

void apply_list_shadows(void);

void status_task(const mux_timer_t *timer);

void status_poll(void);

void bluetooth_task(const mux_timer_t *timer);

void network_task(const mux_timer_t *timer);

void battery_task(void);

int system_woke(int64_t *suspended_ns);

void redraw_after_wake(void);
