#include "core.h"

#define DOTS "..."

typedef struct {
    const mux_piece_t *span;
    const char *text;
    uint32_t length, line;
    mux_px_t x, width;
} piece_t;

typedef struct {
    mux_px_t width, above, below;
} row_t;

typedef struct {
    mux_item_t item;
    mux_piece_t *first;
    piece_t *pieces;
    row_t *rows;
    text_block_t block;
    uint32_t piece_count, piece_room, row_count, row_room;
    mux_px_t room;
    mux_rich_fit_t mode;
    mux_rich_overflow_t overflow;
    bool ready;
} rich_t;

static text_shape_t span_shape(const rich_t *rich, const mux_piece_t *span) {
    mux_value_t value;
    text_shape_t shape = look_text(look_of(&rich->item, MUX_BODY));
    if (sheet_has(&span->looks, MUX_PROP_FONT, &value)) shape.font = value.ptr;
    if (sheet_has(&span->looks, MUX_PROP_LETTER_GAP, &value)) shape.letter_gap = value.num;
    return shape;
}

static row_t *add_row(rich_t *rich) {
    if (rich->row_count == rich->row_room) {
        rich->row_room = rich->row_room ? rich->row_room * 2 : 8;
        rich->rows = realloc(rich->rows, rich->row_room * sizeof(*rich->rows));
    }
    row_t *row = &rich->rows[rich->row_count++];
    *row = (row_t) {0, 0, 0};
    return row;
}

static void add_piece(rich_t *rich, const piece_t piece) {
    if (rich->piece_count == rich->piece_room) {
        rich->piece_room = rich->piece_room ? rich->piece_room * 2 : 16;
        rich->pieces = realloc(rich->pieces, rich->piece_room * sizeof(*rich->pieces));
    }
    rich->pieces[rich->piece_count++] = piece;
}

static void lay_out(rich_t *rich, const mux_px_t room) {
    if (rich->ready && rich->room == room) return;
    rich->ready = true;
    rich->room = room;
    rich->piece_count = rich->row_count = 0;

    mux_px_t x = 0;
    row_t *row = NULL;
    for (const mux_piece_t *span = rich->first; span; span = span->next) {
        if (!span->text || !span->text[0]) continue;
        const text_shape_t shape = span_shape(rich, span);
        const mux_font_t *font = shape.font;
        text_flow(&rich->block, span->text, &shape, room == MUX_PX_MAX ? room : MUX_MAX(0, room - x), room);
        for (uint32_t i = 0; i < rich->block.count; i++) {
            const text_line_t *line = &rich->block.lines[i];
            if (!row || i) {
                row = add_row(rich);
                x = 0;
            }
            if (!line->length && i + 1 < rich->block.count && x) continue;
            row->above = MUX_MAX(row->above, font->height - font->baseline);
            row->below = MUX_MAX(row->below, font->baseline);
            if (!line->length) continue;
            const char *text = span->text + line->start;
            add_piece(rich, (piece_t) {span, text, line->length, rich->row_count - 1, x, line->width});
            if (line->width) row->width = x + line->width;
            x += line->whole + shape.letter_gap;
        }
    }
    if (rich->row_count > 1 && (!rich->piece_count || rich->pieces[rich->piece_count - 1].line < rich->row_count - 1))
        rich->row_count--;
}

static mux_px_t row_height(const rich_t *rich, const uint32_t row) {
    return rich->rows[row].above + rich->rows[row].below;
}

static mux_px_t line_gap(const rich_t *rich) {
    return LOOK_NUM(look_of(&rich->item, MUX_BODY), LINE_GAP);
}

static void measure(mux_item_t *item, const mux_px_t room, mux_xy_t *size) {
    rich_t *rich = (rich_t *) item;
    lay_out(rich, rich->mode == MUX_RICH_ONE_LINE ? MUX_PX_MAX : room);
    *size = (mux_xy_t) {0, 0};
    for (uint32_t i = 0; i < rich->row_count; i++) {
        size->x = MUX_MAX(size->x, rich->rows[i].width);
        size->y += row_height(rich, i) + (i ? line_gap(rich) : 0);
    }
}

static void end_early(rich_t *rich, const uint32_t rows, const mux_px_t room) {
    if (rows >= rich->row_count) return;
    uint32_t kept = rich->piece_count;
    while (kept && rich->pieces[kept - 1].line >= rows)
        kept--;
    rich->row_count = rows;
    rich->piece_count = kept;
    if (!kept) return;

    piece_t *last = &rich->pieces[kept - 1];
    last->length = (uint32_t) strcspn(last->text, "\n");
    for (uint32_t i = 0; rich->overflow == MUX_RICH_DOTS && i < rich->piece_count; i++) {
        piece_t *piece = &rich->pieces[i];
        if (piece->line != rows - 1) continue;
        const text_shape_t shape = span_shape(rich, piece->span);
        const mux_px_t dots = text_width(DOTS, 3, &shape) + shape.letter_gap;
        const uint32_t fits = text_fit(piece->text, piece->length, &shape, room - dots - piece->x);
        if (fits >= piece->length && i + 1 < rich->piece_count) continue;
        piece->length = fits;
        const mux_px_t x = piece->x + (fits ? text_width(piece->text, fits, &shape) + shape.letter_gap : 0);
        const piece_t end = {piece->span, DOTS, 3, rows - 1, x, dots};
        rich->piece_count = i + 1;
        add_piece(rich, end);
        rich->rows[rows - 1].width = x + dots;
        break;
    }
}

static void arranged(mux_item_t *item) {
    rich_t *rich = (rich_t *) item;
    const mux_rect_t inside = layout_content(item);
    const mux_px_t room = mux_rect_width(&inside), high = mux_rect_height(&inside);
    if (rich->mode == MUX_RICH_FIXED) rich->ready = false;
    lay_out(rich, rich->mode == MUX_RICH_ONE_LINE ? MUX_PX_MAX : room);
    if (rich->mode != MUX_RICH_FIXED) return;

    uint32_t rows = 0;
    for (mux_px_t y = 0; rows < rich->row_count; rows++) {
        y += row_height(rich, rows);
        if (rows && y > high) break;
        y += line_gap(rich);
    }
    end_early(rich, rows, room);
}

static void draw(mux_item_t *item, mux_painter_t *painter, const mux_alpha_t alpha) {
    static text_run_t run;
    rich_t *rich = (rich_t *) item;
    paint_box(painter, item, MUX_BODY, &item->rect, alpha);
    const mux_rect_t inside = layout_content(item);
    mux_rect_t previous;
    if (!rich->ready || !paint_narrow(painter, &inside, &previous)) return;

    const text_paint_t plain = paint_text_look(item, MUX_BODY, alpha);
    const mux_px_t space = line_gap(rich), room = mux_rect_width(&inside);
    uint32_t row = 0;
    mux_px_t y = inside.top;
    for (uint32_t i = 0; i < rich->piece_count; i++) {
        const piece_t *piece = &rich->pieces[i];
        for (; row < piece->line; row++)
            y += row_height(rich, row) + space;
        text_paint_t paint = plain;
        mux_value_t value;
        paint.shape = span_shape(rich, piece->span);
        if (sheet_has(&piece->span->looks, MUX_PROP_TEXT_COLOUR, &value)) paint.colour = value.colour;
        if (sheet_has(&piece->span->looks, MUX_PROP_TEXT_LINE, &value)) paint.line = (uint8_t) value.num;
        const mux_font_t *font = paint.shape.font;
        const mux_px_t shift = text_shift(plain.shape.side, MUX_MAX(0, room - rich->rows[row].width));
        text_run_shape(&run, piece->text, piece->length, &paint.shape);
        paint_run(
            painter, &paint, &run, inside.left + shift + piece->x,
            y + rich->rows[row].above - font->height + font->baseline
        );
    }
    paint_restore(painter, &previous);
}

static void free_span(mux_piece_t *span) {
    mux_sheet_clear(&span->looks);
    free(span->text);
    free(span);
}

static void destroy(mux_item_t *item) {
    rich_t *rich = (rich_t *) item;
    while (rich->first) {
        mux_piece_t *next = rich->first->next;
        free_span(rich->first);
        rich->first = next;
    }
    free(rich->pieces);
    free(rich->rows);
    text_block_free(&rich->block);
}

const mux_kind_t mux_rich_kind = {
    .base = &mux_box_kind,
    .size = sizeof(rich_t),
    .width = MUX_HUG,
    .height = MUX_HUG,
    .destroy = destroy,
    .measure = measure,
    .arranged = arranged,
    .extent = paint_text_extent,
    .draw = draw
};

mux_item_t *mux_rich_new(mux_item_t *parent) {
    mux_item_t *item = item_create(&mux_rich_kind, parent);
    ((rich_t *) item)->mode = MUX_RICH_ONE_LINE;
    return item;
}

void mux_rich_update(mux_item_t *item) {
    const rich_t *rich = (const rich_t *) item;
    if (rich->mode == MUX_RICH_ONE_LINE) mux_set_width(item, MUX_HUG);
    if (rich->mode != MUX_RICH_FIXED) mux_set_height(item, MUX_HUG);
    ((rich_t *) item)->ready = false;
    item_changed(item, true, false);
}

mux_piece_t *mux_rich_add(mux_item_t *item) {
    mux_piece_t *span = calloc(1, sizeof(*span)), **end = &((rich_t *) item)->first;
    while (*end)
        end = &(*end)->next;
    *end = span;
    span->owner = item;
    mux_rich_update(item);
    return span;
}

void mux_rich_remove(mux_item_t *item, mux_piece_t *span) {
    rich_t *rich = (rich_t *) item;
    mux_piece_t **at = &rich->first;
    while (*at && *at != span)
        at = &(*at)->next;
    if (!*at) return;
    *at = span->next;
    free_span(span);
    rich->piece_count = rich->row_count = 0;
    mux_rich_update(item);
}

mux_piece_t *mux_rich_get(const mux_item_t *item, int32_t index) {
    mux_piece_t *span = ((const rich_t *) item)->first;
    while (span && index-- > 0)
        span = span->next;
    return span;
}

void mux_rich_set_overflow(mux_item_t *item, const mux_rich_overflow_t overflow) {
    ((rich_t *) item)->overflow = overflow;
    mux_rich_update(item);
}

void mux_rich_set_fit(mux_item_t *item, const mux_rich_fit_t mode) {
    ((rich_t *) item)->mode = mode;
    mux_rich_update(item);
}

void mux_piece_set(mux_piece_t *span, const char *text) {
    rich_t *rich = (rich_t *) span->owner;
    rich->piece_count = rich->row_count = 0;
    free(span->text);
    span->text = text_prepare(text);
    mux_rich_update(span->owner);
}
