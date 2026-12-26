# mux

Draws the menus, messages and on-screen keyboards of MustardOS with SDL, and
builds as `libui.so`. Everything a screen can call is in [`mux.h`](mux.h).

## Quick example

```c
static void pressed(mux_signal_t *signal) {
    mux_text_set(signal->data, "Pressed");
}

static void add_panel(mux_item_t *parent) {
    mux_item_t *panel = mux_box_new(parent);
    mux_set_size(panel, MUX_PERCENT(100), MUX_HUG);
    mux_set_flow(panel, MUX_FLOW_DOWN);
    mux_look_back_colour(panel, mux_hex(0x1B1B1B), MUX_BODY);

    mux_item_t *title = mux_text_new(panel);
    mux_text_set(title, "Hello");
    mux_look_text_colour(title, mux_hex(0xF7E318), MUX_BODY);

    mux_listen(panel, MUX_ON_PRESS, pressed, title);
}
```

Removing an item with `mux_remove` also removes everything inside it.

## Finding a function

Everything on screen is an item, and names follow one pattern per job:

| Pattern                           | Works on                          |
|-----------------------------------|-----------------------------------|
| `mux_set_width`, `mux_get_width`  | Any item                          |
| `mux_hide`, `mux_place`           | Any item                          |
| `mux_text_set`, `mux_bar_set`     | One kind of item                  |
| `mux_look_corner`                 | The look of one item              |
| `mux_sheet_corner`                | A look shared by many items       |
| `mux_focus_list_add`, `mux_focus` | Moving between items              |
| `mux_motion_start`                | Movement and fades                |
| `mux_timer_new`                   | Code that runs later              |
| `mux_draw_box`                    | Drawing by hand in a paint signal |

## Kinds of item

| Kind         | Shows                                               |
|--------------|-----------------------------------------------------|
| `mux_box`    | A panel that holds and arranges other items         |
| `mux_text`   | One style of text, with wrapping, dots or scrolling |
| `mux_rich`   | Text made of pieces with their own looks            |
| `mux_image`  | A picture from a file or memory                     |
| `mux_bar`    | Progress and levels                                 |
| `mux_option` | The chosen value of a setting                       |
| `mux_wheel`  | A scrolling column of values                        |
| `mux_field`  | Typed text                                          |
| `mux_keys`   | A grid of keys                                      |

## Looks

The last argument says where a look applies: one part of the item, joined with
the state it needs.

```c
mux_look_back_alpha(row, MUX_ALPHA_NONE, MUX_BODY);
mux_look_back_alpha(row, MUX_ALPHA(80), MUX_BODY | MUX_FOCUSED);
mux_look_back_colour(bar, mux_hex(0xF7E318), MUX_FILL);
```

* Parts: `MUX_BODY`, `MUX_FILL`, `MUX_CHOICE`, `MUX_CELLS`, `MUX_SCROLLBAR`,
  `MUX_CARET` and `MUX_HINT`.
* States: `MUX_FOCUSED`, `MUX_CHECKED`, `MUX_SCROLLED` and `MUX_DISABLED`.
* Fonts, text colours and text spacing pass down to the items inside.
* `MUX_PROPS` in `mux.h` lists every look that can be set.

Share a look between rows with a sheet:

```c
static mux_sheet_t row_sheet;

mux_sheet_corner(&row_sheet, 8);
mux_add_sheet(row, &row_sheet, MUX_BODY);
```

## Movement

Leave out anything you do not need. Movement runs once at an even pace unless
`times` or `curve` says otherwise.

```c
static void move_x(void *item, int32_t value) {
    mux_set_x(item, value);
}

mux_motion_start(&(mux_motion_t) {
    .target = panel, .apply = move_x, .from = 0, .to = 120,
    .time = 200, .curve = mux_curve_out,
});
```

Starting it again with the same `target` and `apply` replaces the first one.

## Good to know

* Call the library from the main thread only.
* `mux_text_set` copies its text and `mux_image_set` copies a file path.
* Sheets, fonts, grid sizes and pictures in memory are not copied, so keep them
  until the items that use them are gone.
* Sizes and positions update before the next frame. Call `mux_layout_now` to
  read them straight after a change.
* Call `mux_sheet_changed` after editing a sheet that items already use.
* Call `mux_image_forget` after a picture file changes on disk.
* Use `mux_remove_later` to remove an item from inside its own signal.

## Source files

| File                | Covers                                           |
|---------------------|--------------------------------------------------|
| `item.c`            | Items, panels, traits, states, signals and focus |
| `look.c`            | Looks and sheets                                 |
| `layout.c`          | Sizes, positions and scrolling                   |
| `clock.c`           | Timers, movement and curves                      |
| `screen.c`          | Screens and what to redraw                       |
| `paint.c`           | Boxes, borders, shadows, pictures and tilting    |
| `gpu.c`             | Sending finished shapes to SDL                   |
| `font.c`, `shape.c` | Letters, line breaks and text sizes              |
| `picture.c`         | Loading and remembering pictures                 |

The other kinds of item have a file each, such as `text.c` and `bar.c`. Keep
`src/core.h` inside the library, since it can change at any time.

## Adding to the library

New look:

1. Add a line to `MUX_PROPS` in `mux.h`, which creates its functions.
2. Add it to `effects` in `look.c` if it changes sizes or passes down.
3. Read it with `LOOK_NUM` or `LOOK_COLOUR` where it is drawn.

New kind of item:

1. Copy `src/bar.c`, the shortest one.
2. Fill in its `mux_kind_t` with the functions it needs.
3. Add its functions to `mux.h`, starting with the name of the kind.

Naming:

* Start with a verb when it works on any item, such as `mux_set_width`.
* Start with the kind when it works on one, such as `mux_text_set`.
* Write whole words in Australian English, such as `colour` and `centre`.
* Use a word the library already has before adding another for the same thing.

Format and build from the `roux` folder before sending a change:

```bash
./roux frontend format
./roux -p h700 frontend build
```
