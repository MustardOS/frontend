#pragma once

#include <stdint.h>
#include <common/platform/input.h>

#define MODAL_INPUT(type) (1ULL << (type))

#define MODAL_MASK_MESSAGE                                                                                             \
    (MODAL_INPUT(mux_input_a) | MODAL_INPUT(mux_input_b) | MODAL_INPUT(mux_input_x) | MODAL_INPUT(mux_input_dpad_up)   \
     | MODAL_INPUT(mux_input_dpad_down))

#define MODAL_MASK_ACKNOWLEDGE (MODAL_INPUT(mux_input_a) | MODAL_INPUT(mux_input_b))

#define MODAL_MASK_DIALOGUE (MODAL_MASK_MESSAGE | MODAL_INPUT(mux_input_dpad_left) | MODAL_INPUT(mux_input_dpad_right))

#define MODAL_MASK_MENU_CLOSES (MODAL_MASK_DIALOGUE | MODAL_INPUT(mux_input_menu))

typedef int (*modal_handler)(void *owner, mux_input_type type, mux_input_action action);

void modal_claim(uint64_t allowed);

void modal_claim_input(uint64_t allowed, modal_handler handler, void *owner);

void modal_release(void);

int modal_active(void);

void modal_reset(void);
