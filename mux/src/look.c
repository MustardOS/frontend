#include "core.h"

#define FIXED 0x8000

enum { INHERITED = 1, ARRANGES = 2, EXTENDS = 4 };

static const uint8_t effects[MUX_PROP_COUNT] = {
    [MUX_PROP_WIDTH] = ARRANGES,
    [MUX_PROP_MIN_WIDTH] = ARRANGES,
    [MUX_PROP_MAX_WIDTH] = ARRANGES,
    [MUX_PROP_HEIGHT] = ARRANGES,
    [MUX_PROP_X] = ARRANGES,
    [MUX_PROP_Y] = ARRANGES,
    [MUX_PROP_ANCHOR] = ARRANGES,
    [MUX_PROP_LAYOUT] = ARRANGES,
    [MUX_PROP_PADDING_TOP] = ARRANGES,
    [MUX_PROP_PADDING_BOTTOM] = ARRANGES,
    [MUX_PROP_PADDING_LEFT] = ARRANGES,
    [MUX_PROP_PADDING_RIGHT] = ARRANGES,
    [MUX_PROP_ROW_GAP] = ARRANGES,
    [MUX_PROP_COLUMN_GAP] = ARRANGES,
    [MUX_PROP_BORDER_WIDTH] = ARRANGES,
    [MUX_PROP_SHIFT_X] = ARRANGES,
    [MUX_PROP_SHIFT_Y] = ARRANGES,
    [MUX_PROP_FLOW] = ARRANGES,
    [MUX_PROP_PACK_ALONG] = ARRANGES,
    [MUX_PROP_PACK_ACROSS] = ARRANGES,
    [MUX_PROP_PACK_LINES] = ARRANGES,
    [MUX_PROP_GROW] = ARRANGES,
    [MUX_PROP_GRID_COLUMNS] = ARRANGES,
    [MUX_PROP_GRID_ROWS] = ARRANGES,
    [MUX_PROP_CELL_COLUMN] = ARRANGES,
    [MUX_PROP_CELL_COLUMNS] = ARRANGES,
    [MUX_PROP_CELL_SIDE_X] = ARRANGES,
    [MUX_PROP_CELL_ROW] = ARRANGES,
    [MUX_PROP_CELL_ROWS] = ARRANGES,
    [MUX_PROP_CELL_SIDE_Y] = ARRANGES,
    [MUX_PROP_FONT] = INHERITED | ARRANGES,
    [MUX_PROP_LETTER_GAP] = INHERITED | ARRANGES,
    [MUX_PROP_LINE_GAP] = INHERITED | ARRANGES,
    [MUX_PROP_TEXT_SIDE] = INHERITED,
    [MUX_PROP_TEXT_COLOUR] = INHERITED,
    [MUX_PROP_TEXT_ALPHA] = INHERITED,
    [MUX_PROP_TEXT_LINE] = INHERITED,
    [MUX_PROP_OUTLINE_WIDTH] = EXTENDS,
    [MUX_PROP_OUTLINE_GAP] = EXTENDS,
    [MUX_PROP_OUTLINE_ALPHA] = EXTENDS,
    [MUX_PROP_SHADOW_BLUR] = EXTENDS,
    [MUX_PROP_SHADOW_X] = EXTENDS,
    [MUX_PROP_SHADOW_Y] = EXTENDS,
    [MUX_PROP_SHADOW_SPREAD] = EXTENDS,
    [MUX_PROP_SHADOW_ALPHA] = EXTENDS,
    [MUX_PROP_ZOOM] = EXTENDS,
    [MUX_PROP_TURN] = EXTENDS,
    [MUX_PROP_PIVOT_X] = EXTENDS,
    [MUX_PROP_PIVOT_Y] = EXTENDS,
};

#define OPAQUE_BLACK {.colour = {.full = 0xFF000000u}}
#define OPAQUE_WHITE {.colour = {.full = 0xFFFFFFFFu}}
#define COVER        {.num = MUX_ALPHA_FULL}

static const mux_font_t no_font = {.height = 8};

static const mux_value_t defaults[MUX_PROP_COUNT] = {
    [MUX_PROP_MAX_WIDTH] = {.num = MUX_PX_MAX},
    [MUX_PROP_FONT] = {.ptr = &no_font},
    [MUX_PROP_TEXT_COLOUR] = OPAQUE_BLACK,
    [MUX_PROP_TEXT_ALPHA] = COVER,
    [MUX_PROP_BACK_COLOUR] = OPAQUE_WHITE,
    [MUX_PROP_BACK_BLEND] = OPAQUE_BLACK,
    [MUX_PROP_BACK_BLEND_TO] = {.num = 255},
    [MUX_PROP_BACK_IMAGE_ALPHA] = COVER,
    [MUX_PROP_BORDER_COLOUR] = OPAQUE_BLACK,
    [MUX_PROP_BORDER_ALPHA] = COVER,
    [MUX_PROP_BORDER_EDGES] = {.num = MUX_EDGE_ALL},
    [MUX_PROP_OUTLINE_COLOUR] = OPAQUE_BLACK,
    [MUX_PROP_OUTLINE_ALPHA] = COVER,
    [MUX_PROP_SHADOW_COLOUR] = OPAQUE_BLACK,
    [MUX_PROP_SHADOW_ALPHA] = COVER,
    [MUX_PROP_IMAGE_ALPHA] = COVER,
    [MUX_PROP_IMAGE_TINT] = OPAQUE_BLACK,
    [MUX_PROP_ALPHA] = COVER,
    [MUX_PROP_WHOLE_ALPHA] = COVER,
    [MUX_PROP_ZOOM] = {.num = MUX_FULL_SIZE},
};

typedef struct fade {
    struct fade *next;
    const mux_item_t *item;
    mux_value_t from, to, now;
    mux_prop_t prop;
    uint8_t part;
    bool done;
} fade_t;

static fade_t *fades;

static bool same_value(const mux_value_t *a, const mux_value_t *b) {
    return memcmp(a, b, sizeof(*a)) == 0;
}

static mux_value_t clean_value(const mux_value_t value, const mux_prop_t prop) {
    mux_value_t clean;
    memset(&clean, 0, sizeof(clean));
    switch (prop) {
        case MUX_PROP_FONT:
        case MUX_PROP_GRID_COLUMNS:
        case MUX_PROP_GRID_ROWS:
        case MUX_PROP_BACK_IMAGE:
        case MUX_PROP_MOTION:
        case MUX_PROP_FADE:
            clean.ptr = value.ptr;
            break;
        default:
            clean.num = value.num;
            break;
    }
    return clean;
}

static mux_rule_t *
find_rule(const mux_sheet_t *sheet, const mux_prop_t prop, const uint8_t part, const uint16_t state) {
    for (uint32_t i = 0; i < sheet->count; i++) {
        mux_rule_t *rule = &sheet->rules[i];
        if (rule->prop == prop && rule->part == part && rule->state == state) return rule;
    }
    return NULL;
}

static bool
put_rule(mux_sheet_t *sheet, const mux_prop_t prop, const mux_value_t value, const uint8_t part, const uint16_t state) {
    const mux_value_t clean = clean_value(value, prop);
    mux_rule_t *rule = find_rule(sheet, prop, part, state);
    if (rule) {
        if (same_value(&rule->value, &clean)) return false;
        rule->value = clean;
        return true;
    }
    if (sheet->count == sheet->room) {
        sheet->room = (uint16_t) (sheet->room ? sheet->room * 2 : 8);
        sheet->rules = realloc(sheet->rules, sheet->room * sizeof(*sheet->rules));
    }
    sheet->rules[sheet->count++] = (mux_rule_t) {clean, state, part, (uint8_t) prop};
    return true;
}

void mux_sheet_clear(mux_sheet_t *sheet) {
    free(sheet->rules);
    *sheet = (mux_sheet_t) {0};
}

void mux_sheet_set(mux_sheet_t *sheet, const mux_prop_t prop, const mux_value_t value) {
    put_rule(sheet, prop, value, 0, 0);
}

static void apply_rules(
    look_t *look, int32_t *weight, const mux_sheet_t *sheet, const uint16_t link_state, const uint16_t state,
    const bool linked, const uint8_t part
) {
    for (uint32_t i = 0; i < sheet->count; i++) {
        const mux_rule_t *rule = &sheet->rules[i];
        const uint16_t needs = linked ? link_state : rule->state;
        if ((!linked && rule->part != part) || (needs & ~state) || needs <= weight[rule->prop]) continue;
        weight[rule->prop] = needs;
        look->v[rule->prop] = rule->value;
    }
}

static void resolve(const mux_item_t *item, look_t *look) {
    int32_t weight[MUX_PROP_COUNT];
    memset(weight, 0xFF, sizeof(weight));
    memcpy(look->v, defaults, sizeof(defaults));
    look->v[MUX_PROP_WIDTH].num = item->kind->width;
    look->v[MUX_PROP_HEIGHT].num = item->kind->height;
    look->fresh = true;

    const uint16_t state = look->fixed ? look->fixed & (uint16_t) ~FIXED : item->state;
    apply_rules(look, weight, &item->own, 0, state, false, look->part);
    for (const sheet_link_t *link = item->sheets; link; link = link->next)
        if (link->part == look->part && !(link->state & ~state))
            apply_rules(look, weight, link->sheet, link->state, state, true, look->part);

    const look_t *source = look->part ? look_of(item, MUX_BODY) : item->parent ? look_of(item->parent, MUX_BODY) : NULL;
    if (!source) return;
    for (uint32_t prop = MUX_PROP_FONT; prop <= MUX_PROP_TEXT_LINE; prop++)
        if (weight[prop] < 0) look->v[prop] = source->v[prop];
}

static void apply_fades(const mux_item_t *item, look_t *look) {
    for (const fade_t *fade = fades; fade; fade = fade->next)
        if (!fade->done && fade->item == item && fade->part == look->part) look->v[fade->prop] = fade->now;
}

static const look_t *find_look(const mux_item_t *item, const uint8_t part, const uint16_t fixed) {
    look_t **at = &((mux_item_t *) item)->looks;
    while (*at && ((*at)->part != part || (*at)->fixed != fixed))
        at = &(*at)->next;
    if (!*at) {
        *at = calloc(1, sizeof(look_t));
        (*at)->part = part;
        (*at)->fixed = fixed;
    }
    if (!(*at)->fresh) {
        resolve(item, *at);
        if (!fixed) apply_fades(item, *at);
    }
    return *at;
}

const look_t *look_of(const mux_item_t *item, const uint32_t part) {
    return find_look(item, PART(part), 0);
}

const look_t *look_as(const mux_item_t *item, const uint32_t part, const uint16_t state) {
    return find_look(item, PART(part), state | FIXED);
}

bool sheet_has(const mux_sheet_t *sheet, const mux_prop_t prop, mux_value_t *value) {
    const mux_rule_t *rule = find_rule(sheet, prop, 0, 0);
    if (rule) *value = rule->value;
    return rule;
}

void look_stale(mux_item_t *item, const bool subtree, const bool layout) {
    for (look_t *look = item->looks; look; look = look->next)
        look->fresh = false;
    if (!subtree) return;
    for (uint32_t i = 0; i < item->child_count; i++) {
        look_stale(item->children[i], true, layout);
        if (layout) item->children[i]->layout_dirty = true;
    }
    if (layout) item->child_dirty = true;
}

void look_release(mux_item_t *item) {
    while (item->looks) {
        look_t *next = item->looks->next;
        free(item->looks);
        item->looks = next;
    }
    while (item->sheets) {
        sheet_link_t *next = item->sheets->next;
        free(item->sheets);
        item->sheets = next;
    }
    mux_sheet_clear(&item->own);
}

static void apply_effect(mux_item_t *item, const uint8_t trait) {
    look_stale(item, trait & INHERITED, trait & ARRANGES);
    item_changed(item, trait & ARRANGES, trait & (ARRANGES | EXTENDS));
}

void mux_set_look(mux_item_t *item, const mux_prop_t prop, const mux_value_t value, const mux_where_t where) {
    if (put_rule(&item->own, prop, value, PART(where), STATE(where))) apply_effect(item, effects[prop]);
}

bool mux_get_own_look(const mux_item_t *item, const mux_prop_t prop, mux_value_t *value, const mux_where_t where) {
    const mux_rule_t *rule = find_rule(&item->own, prop, PART(where), STATE(where));
    if (rule) *value = rule->value;
    return rule != NULL;
}

void mux_clear_look(mux_item_t *item, const mux_prop_t prop, const mux_where_t where) {
    mux_rule_t *rule = find_rule(&item->own, prop, PART(where), STATE(where));
    if (!rule) return;
    *rule = item->own.rules[--item->own.count];
    apply_effect(item, effects[prop]);
}

mux_value_t mux_get_look(const mux_item_t *item, const uint32_t part, const mux_prop_t prop) {
    return look_of(item, part)->v[prop];
}

mux_alpha_t mux_get_shown_alpha(const mux_item_t *item, const uint32_t part) {
    mux_alpha_t alpha = part ? (mux_alpha_t) LOOK_NUM(look_of(item, part), ALPHA) : MUX_ALPHA_FULL;
    for (; item; item = item->parent)
        alpha = ALPHA_MIX(alpha, (mux_alpha_t) LOOK_NUM(look_of(item, MUX_BODY), ALPHA));
    return alpha;
}

void mux_add_sheet(mux_item_t *item, mux_sheet_t *sheet, const mux_where_t where) {
    sheet_link_t *link = malloc(sizeof(*link));
    *link = (sheet_link_t) {.next = item->sheets, .sheet = sheet, .state = STATE(where), .part = PART(where)};
    item->sheets = link;
    apply_effect(item, INHERITED | ARRANGES | EXTENDS);
}

void mux_remove_sheet(mux_item_t *item, mux_sheet_t *sheet, const mux_where_t where) {
    bool removed = false;
    for (sheet_link_t **at = &item->sheets; *at;) {
        sheet_link_t *link = *at;
        if ((sheet && link->sheet != sheet) || link->part != PART(where) || link->state != STATE(where)) {
            at = &link->next;
            continue;
        }
        *at = link->next;
        free(link);
        removed = true;
    }
    if (removed) apply_effect(item, INHERITED | ARRANGES | EXTENDS);
}

void mux_clear_looks(mux_item_t *item) {
    if (!item->sheets && !item->own.count) return;
    look_release(item);
    apply_effect(item, INHERITED | ARRANGES | EXTENDS);
}

static void report_change(mux_item_t *item, void *data) {
    for (const sheet_link_t *link = item->sheets; link; link = link->next) {
        if (data && link->sheet != data) continue;
        apply_effect(item, INHERITED | ARRANGES | EXTENDS);
        return;
    }
}

void mux_sheet_changed(mux_sheet_t *sheet) {
    item_each(report_change, sheet);
}

text_shape_t look_text(const look_t *look) {
    return (text_shape_t) {
        .font = LOOK_PTR(look, FONT),
        .letter_gap = LOOK_NUM(look, LETTER_GAP),
        .line_gap = LOOK_NUM(look, LINE_GAP),
        .side = (mux_text_side_t) LOOK_NUM(look, TEXT_SIDE),
    };
}

void mux_fade_init(
    mux_fade_t *spec, const mux_prop_t *props, const mux_curve_fn curve, const uint32_t time, const uint32_t delay,
    void *data
) {
    (void) data;
    *spec = (mux_fade_t) {.props = props, .curve = curve ? curve : mux_curve_even, .time = time, .delay = delay};
}

static bool is_colour(const mux_prop_t prop) {
    switch (prop) {
        case MUX_PROP_TEXT_COLOUR:
        case MUX_PROP_BACK_COLOUR:
        case MUX_PROP_BACK_BLEND:
        case MUX_PROP_BORDER_COLOUR:
        case MUX_PROP_OUTLINE_COLOUR:
        case MUX_PROP_SHADOW_COLOUR:
        case MUX_PROP_IMAGE_TINT:
            return true;
        default:
            return false;
    }
}

static void fade_step(void *var, const int32_t share) {
    fade_t *fade = var;
    mux_item_t *item = (mux_item_t *) fade->item;
    fade->done = share >= 255;
    if (fade->done) {
        look_stale(item, false, false);
    } else {
        if (is_colour(fade->prop))
            fade->now.colour = mux_colour_mix(fade->to.colour, fade->from.colour, (uint8_t) share);
        else
            fade->now.num = fade->from.num + (fade->to.num - fade->from.num) * share / 255;
        ((look_t *) look_of(item, (uint32_t) fade->part << 16))->v[fade->prop] = fade->now;
    }
    const uint8_t trait = effects[fade->prop];
    for (uint32_t i = 0; trait & INHERITED && i < item->child_count; i++)
        look_stale(item->children[i], true, trait & ARRANGES);
    item_changed(item, trait & ARRANGES, trait & (ARRANGES | EXTENDS));
}

static void fade_over(mux_motion_t *motion) {
    for (fade_t **at = &fades; *at; at = &(*at)->next) {
        if (*at != motion->target) continue;
        *at = (*at)->next;
        break;
    }
    free(motion->target);
}

static bool fades_item(const mux_motion_t *motion, const void *data) {
    return motion->apply == fade_step && ((const fade_t *) motion->target)->item == data;
}

void look_state(mux_item_t *item, const uint16_t state) {
    if (item->state == state) return;

    look_t before[4];
    uint32_t parts = 0;
    for (look_t *look = item->looks; look && parts < 4; look = look->next)
        if (look->fresh && !look->fixed) before[parts++] = *look;
    if (!parts) before[parts++] = *look_of(item, MUX_BODY);

    if (fades) motion_forget_where(fades_item, item);
    item->state = state;
    look_stale(item, false, false);

    uint8_t trait = 0;
    bool changed = false;
    for (uint32_t i = 0; i < parts; i++) {
        look_t *after = (look_t *) look_of(item, (uint32_t) before[i].part << 16);
        const mux_fade_t *transition = LOOK_PTR(after, FADE);

        for (uint32_t prop = 1; prop < MUX_PROP_COUNT; prop++) {
            if (same_value(&before[i].v[prop], &after->v[prop])) continue;
            changed = true;
            trait |= effects[prop];

            const mux_prop_t *listed = transition && transition->time ? transition->props : NULL;
            while (listed && *listed && *listed != prop)
                listed++;
            if (!listed || !*listed) continue;

            fade_t *fade = malloc(sizeof(*fade));
            *fade = (fade_t) {.next = fades,
                              .item = item,
                              .from = before[i].v[prop],
                              .to = after->v[prop],
                              .now = before[i].v[prop],
                              .prop = (mux_prop_t) prop,
                              .part = before[i].part};
            fades = fade;

            mux_motion_start(&(mux_motion_t) {.target = fade,
                                              .apply = fade_step,
                                              .to = 255,
                                              .time = transition->time,
                                              .delay = transition->delay,
                                              .curve = transition->curve,
                                              .ended = fade_over});
            after->v[prop] = before[i].v[prop];
        }
    }

    if (trait & INHERITED) {
        for (uint32_t i = 0; i < item->child_count; i++) {
            look_stale(item->children[i], true, trait & ARRANGES);
            if (trait & ARRANGES) layout_dirty(item->children[i]);
        }
    }
    if (changed)
        item_changed(item, trait & ARRANGES, trait & (ARRANGES | EXTENDS));
    else
        mux_repaint(item);
}

void look_fades_forget(const mux_item_t *item) {
    motion_forget_where(fades_item, item);
}
