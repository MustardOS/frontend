#include <stddef.h>
#include <common/ui/modal.h>
#include <common/platform/video.h>

// Any bigger than 8 and it's a bit too much for 640x480 displays...
#define MODAL_STACK_MAX 8

static struct {
    uint64_t allowed;
    modal_handler handler;
    void *owner;
} stack[MODAL_STACK_MAX];
static int depth = 0;

static int gate(const mux_input_type type, const mux_input_action action) {
    if (depth <= 0) return 1;
    if (!(stack[depth - 1].allowed & MODAL_INPUT(type))) return 0;
    if (!stack[depth - 1].handler) return 1;

    return !stack[depth - 1].handler(stack[depth - 1].owner, type, action);
}

static void apply(void) {
    mux_input_set_gate(depth > 0 ? gate : NULL);
}

void modal_claim_input(const uint64_t allowed, const modal_handler handler, void *owner) {
    if (video_preview_active()) video_preview_cancel();

    if (depth >= MODAL_STACK_MAX) return;

    stack[depth].allowed = allowed;
    stack[depth].handler = handler;
    stack[depth].owner = owner;
    depth++;
    apply();
}

void modal_claim(const uint64_t allowed) {
    modal_claim_input(allowed, NULL, NULL);
}

void modal_release(void) {
    if (depth <= 0) return;

    depth--;
    apply();
}

int modal_active(void) {
    return depth > 0;
}

void modal_reset(void) {
    depth = 0;
    apply();
}
