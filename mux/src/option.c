#include "core.h"

#define HOLD_MS     768
#define END_GAP     24
#define LOOP_SPACES 3
#define SLOW_PIXELS (DEFAULT_SIDE / 3)

typedef struct {
    mux_item_t item;
    char **options;
    text_shape_t shape;
    text_run_t run;
    mux_px_t room, whole, shift;
    uint16_t count, held, selected;
    mux_text_fit_t fit;
    bool shaped, left;
} option_t;

static bool slides(const option_t *option) {
    return option->fit == MUX_FIT_LOOP || option->fit == MUX_FIT_SWAY;
}

static const char *shown_option(const option_t *option) {
    return option->count ? option->options[option->selected] : "";
}

static void shape_option(option_t *option) {
    const text_shape_t asked = look_text(look_of(&option->item, MUX_BODY));
    const mux_rect_t inside = layout_content(&option->item);
    const mux_px_t room = MUX_MAX(0, mux_rect_width(&inside));
    if (option->shaped && asked.font == option->shape.font && asked.letter_gap == option->shape.letter_gap
        && room == option->room)
        return;

    const char *text = shown_option(option);
    const uint32_t length = (uint32_t) strcspn(text, "\n");
    option->shape = asked;
    text_settle(&option->shape, text);
    option->room = room;
    option->shaped = true;
    option->whole = text_width(text, length, &option->shape);
    if (option->whole <= room || slides(option)) {
        text_run_shape(&option->run, text, length, &option->shape);
        return;
    }

    const mux_px_t dots = text_width("...", 3, &option->shape);
    uint32_t kept = text_fit(text, length, &option->shape, MUX_MAX(0, room - dots));
    char *cut = malloc(kept + 4);
    memcpy(cut, text, kept);
    memcpy(cut + kept, "...", 4);
    text_run_shape(&option->run, cut, kept + 3, &option->shape);
    free(cut);
}

static void slide_to(void *item, const int32_t x) {
    ((option_t *) item)->shift = x;
    mux_repaint(item);
}

static void changed(option_t *option) {
    option->shaped = false;
    mux_repaint(&option->item);
}

static void measure(mux_item_t *item, const mux_px_t room, mux_xy_t *size) {
    (void) room;
    const mux_font_t *font = LOOK_PTR(look_of(item, MUX_BODY), FONT);
    *size = (mux_xy_t) {0, font->height};
}

static mux_px_t loop_gap(const option_t *option) {
    return mux_font_get_letter_width(option->shape.font, ' ', ' ') * LOOP_SPACES;
}

static void draw(mux_item_t *item, mux_painter_t *painter, const mux_alpha_t alpha) {
    option_t *option = (option_t *) item;
    paint_box(painter, item, MUX_BODY, &item->rect, alpha);
    const text_paint_t paint = paint_text_look(item, MUX_BODY, alpha);
    if (!option->count || !paint.alpha) return;
    shape_option(option);

    const mux_rect_t inside = layout_content(item);
    if (!slides(option)) {
        const mux_px_t x = option->left ? inside.right - option->run.width : inside.left;
        paint_run(painter, &paint, &option->run, x, inside.top);
        return;
    }
    const mux_px_t x = inside.left;
    const mux_rect_t window = {x, item->rect.top, inside.right, item->rect.bottom};
    mux_rect_t previous;
    if (!paint_narrow(painter, &window, &previous)) return;
    paint_run(painter, &paint, &option->run, x + option->shift, inside.top);
    if (option->fit == MUX_FIT_LOOP)
        paint_run(painter, &paint, &option->run, x + option->shift + option->whole + loop_gap(option), inside.top);
    paint_restore(painter, &previous);
}

static void create(mux_item_t *item) {
    item->traits |= MUX_FOLLOWS_FOCUS;
}

static void destroy(mux_item_t *item) {
    option_t *option = (option_t *) item;
    for (uint32_t i = 0; i < option->count; i++)
        free(option->options[i]);
    free(option->options);
    text_run_free(&option->run);
}

const mux_kind_t mux_option_kind = {
    .base = &mux_box_kind,
    .size = sizeof(option_t),
    .width = DEFAULT_SIDE,
    .height = MUX_HUG,
    .create = create,
    .destroy = destroy,
    .measure = measure,
    .extent = paint_text_extent,
    .draw = draw
};

mux_item_t *mux_option_new(mux_item_t *parent) {
    return item_create(&mux_option_kind, parent);
}

static void put_option(option_t *option, char *text, const uint32_t index) {
    if (option->count == option->held) {
        option->held = (uint16_t) MUX_MAX(8, option->held * 2);
        option->options = realloc(option->options, option->held * sizeof(*option->options));
    }
    char **spot = option->options + MUX_MIN(index, option->count);
    memmove(spot + 1, spot, (size_t) (option->options + option->count - spot) * sizeof(*spot));
    *spot = text;
    option->count++;
}

void mux_option_insert(mux_item_t *item, const char *text, const uint32_t place) {
    put_option((option_t *) item, text_prepare(text), place);
    changed((option_t *) item);
}

void mux_option_add(mux_item_t *item, const char *text) {
    mux_option_insert(item, text, UINT32_MAX);
}

void mux_option_clear(mux_item_t *item) {
    option_t *option = (option_t *) item;
    for (uint32_t i = 0; i < option->count; i++)
        free(option->options[i]);
    option->count = option->selected = 0;
    changed(option);
}

void mux_option_set_list(mux_item_t *item, const char *options) {
    mux_option_clear(item);
    char *all = text_prepare(options), *rest = all, *line;
    while ((line = strsep(&rest, "\n")))
        if (line[0] || rest || ((option_t *) item)->count) put_option((option_t *) item, strdup(line), UINT32_MAX);
    free(all);
}

void mux_option_set(mux_item_t *item, const uint16_t index) {
    option_t *option = (option_t *) item;
    const uint16_t wanted = option->count ? MUX_MIN(index, option->count - 1) : 0;
    if (wanted == option->selected) return;
    option->selected = wanted;
    changed(option);
}

void mux_option_set_way(mux_item_t *item, const mux_axis_t axis) {
    ((option_t *) item)->left = axis == MUX_LEFTWARD;
    mux_repaint(item);
}

void mux_option_set_scroll(mux_item_t *item, const mux_text_fit_t fit) {
    option_t *option = (option_t *) item;
    const bool wanted = fit == MUX_FIT_LOOP || fit == MUX_FIT_SWAY;
    if (!wanted && !slides(option)) return;
    mux_motion_stop(item, slide_to);
    option->shift = 0;
    option->fit = MUX_FIT_DOTS;
    changed(option);
    if (!wanted) return;

    shape_option(option);
    if (option->whole <= option->room) return;
    const int32_t end =
        fit == MUX_FIT_SWAY ? option->room - option->whole - END_GAP : -option->whole - loop_gap(option);
    const look_t *look = look_of(item, MUX_BODY);
    const mux_motion_t *hint = LOOK_PTR(look, MOTION);
    const mux_px_t speed = LOOK_NUM(look, MOTION_SPEED);
    option->fit = fit;
    option->shaped = false;

    mux_motion_t motion = {
        .target = item,
        .apply = slide_to,
        .to = end,
        .time = motion_time((uint32_t) (speed ? speed : SLOW_PIXELS), end),
        .times = MUX_FOREVER
    };
    if (hint) motion.delay = hint->delay;
    if (fit == MUX_FIT_SWAY) {
        motion.back_time = motion.time;
        motion.back_delay = motion.again_delay = HOLD_MS;
    } else if (hint) {
        motion.again_delay = hint->again_delay;
    }
    mux_motion_start(&motion);
}

uint16_t mux_option_get(const mux_item_t *item) {
    return ((const option_t *) item)->selected;
}

uint16_t mux_option_get_count(const mux_item_t *item) {
    return ((const option_t *) item)->count;
}

void mux_option_get_text(const mux_item_t *item, char *text, const uint32_t size) {
    if (!size) return;
    const char *option = shown_option((const option_t *) item);
    const size_t length = strnlen(option, size - 1);
    memcpy(text, option, length);
    text[length] = '\0';
}

int32_t mux_option_find(const mux_item_t *item, const char *text) {
    const option_t *option = (const option_t *) item;
    for (int32_t i = 0; i < option->count; i++)
        if (strcmp(option->options[i], text) == 0) return i;
    return -1;
}
