/**
 * @file box/ui.h
 * @brief UI: the keyboard focus, Tab navigation, keys kept from the bindings, widget events, the
 * text field and the overlays on the main surface.
 *
 * One Focusable entity holds the keyboard focus, the focus of flecs.script.input: Focused is
 * ecs_script_get_focus at all times. A press or Tab moves it, KeyCapture keeps the keys from the
 * bindings, widgets report changes to their scope and TextEdit is a single line text field.
 */

#ifndef BOX_UI_H
#define BOX_UI_H

#include "types.h"
#include "input.h"
#include "layout.h"
#include "material.h"
#include "picking.h"

#ifdef BOX_UI_IMPL
#define ECS_META_IMPL IMPL
#else
#define ECS_META_IMPL EXTERN
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** Marks an element that can take the keyboard focus; adding it makes it Interactive.
 *
 * A press focuses the first Focusable entity on its bubbling path, or clears the focus when there
 * is none. Disabled entities and prefabs never take it; disabling, deleting or removing Focusable
 * from the focused entity clears it, and a deleted entity gets no on.blur.
 *
 * The to_focus hook of box.ui decides every move of the flecs focus: focus(e) in a script and
 * ecs_script_set_focus focus e or the Focusable ancestor a press on e would, else change nothing.
 * flecs sends on.blur, on.focus, on.key_down and on.key_up to the focus and its ancestors.
 */
extern ECS_TAG_DECLARE(Focusable);

/** Added to the one entity with the keyboard focus, on no entity while nothing has it */
extern ECS_TAG_DECLARE(Focused);

/** Makes Tab and Shift+Tab move the focus between the Focusable entities below it.
 *
 * Tab focuses the next Focusable entity inside the nearest FocusScope ancestor of the focused
 * entity in 2D draw order, wrapping around; with nothing focused, the first one of the first
 * FocusScope in the scenes of the views of the focused surface. Without any, Tab is a plain key.
 *
 * Tab passes over entities a ClipChildren ancestor clips away entirely, such as a collapsed
 * section or hidden tab page, but not content a scrolling clip (ClipChildren with LayoutScroll)
 * hides, which a scroll view scrolls into view when it gets the focus.
 */
extern ECS_TAG_DECLARE(FocusScope);

/** While the focused entity or an ancestor of it has it, key presses and typed text go to the UI
 * only: Bindings and Input.keys see the keys up and Input.text stays empty.
 *
 * The keys of the console toggle still reach it, and an open console takes the keys from any
 * widget. box_ui_text returns the text it took.
 */
extern ECS_TAG_DECLARE(KeyCapture);

/** Where the keyboard focus is, a singleton written by the engine and read only for applications.
 *
 * While the focus is visible, Tab, Enter, Space, the arrow keys, Home, End, PageUp, PageDown and
 * Escape go to the UI only. A focus from the pointer leaves every key to the bindings too.
 */
ECS_STRUCT(FocusStatus, {
    ecs_entity_t focused;  /**< Entity with the focus, 0 when nothing has it */
    ecs_entity_t previous; /**< Entity that had the focus before the last change, 0 for none */
    bool visible;          /**< The focus came from the keyboard, so widgets show a focus ring */
});

/** What on.change and on.submit resolve with */
ECS_STRUCT(UiChangeEvent, {
    ecs_entity_t widget; /**< Widget that reported the change or the submit */
});

/** Colors and metrics of the widgets, on the box.ui.theme entity.
 *
 * The widgets of box.widgets read box.ui.theme[UiTheme] reactively, so setting another value
 * restyles every widget in the next frame. A new UiTheme holds box.widgets.DarkTheme, the other
 * preset is box.widgets.LightTheme. Lengths are logical pixels.
 */
ECS_STRUCT(UiTheme, {
    Rgb background;         /**< Behind the panels, the window */
    Rgb surface;            /**< Panels and the face of controls */
    Rgb surface_alt;        /**< Insets: tracks, boxes and fields */
    Rgb border;             /**< Edges of panels and controls */
    Rgb text;               /**< Body text */
    Rgb text_muted;         /**< Secondary text: captions, hints */
    Rgb accent;             /**< Primary buttons, checked and filled parts */
    Rgb accent_text;        /**< Text and marks on the accent */
    Rgb hover;              /**< Face of a hovered control */
    Rgb pressed;            /**< Face of a pressed control */
    Rgb focus;              /**< The focus ring */
    Rgb danger;             /**< Destructive buttons and errors */
    Rgb selection;          /**< Behind selected text */
    Rgb caret;              /**< The text caret */
    Rgb backdrop;           /**< Dims what lies under a modal dialog */
    float disabled_opacity; /**< Opacity of a disabled widget */
    float backdrop_opacity; /**< Opacity of the backdrop of a modal dialog */
    float font_size;        /**< Body text */
    float small_font_size;  /**< Captions */
    float heading_font_size; /**< Headings and panel titles */
    float radius;           /**< Corner radius of controls */
    float padding;          /**< Space inside panels and controls */
    float spacing;          /**< Space between the children of a panel or a row */
    float control_height;   /**< Height of buttons, fields and rows of controls */
    float focus_width;      /**< Width of the focus ring */
    float caret_blink;      /**< Seconds of one on or off phase of the caret, 0 for steady */
});

/** A text field of one line or of many whose caret, selection, clipboard, undo and scrolling
 * the engine edits; value is the source of truth, written with ecs_modified and reported with
 * on.change. A value set from script or C keeps the caret, unreported, and drops the undo.
 *
 * It adds Focusable, KeyCapture, TextEditStatus, Cursor and a Layout unless it has them. Private
 * children colored from UiTheme, and from the TextSpans of the entity, draw it.
 */
ECS_STRUCT(TextEdit, {
    char *value;         /**< The text, UTF-8 */
    char *placeholder;   /**< Shown in UiTheme.text_muted while value is empty, also focused */
    int32_t max_length;  /**< Most characters, an insertion is cut at a character; 0 no limit */
    float size;          /**< Em size in logical pixels, default 16 */
    ecs_entity_t font;   /**< Entity with a Font, default box.text.DefaultFont */
    bool password;       /**< Every character is drawn as U+2022, copy and cut do nothing */
    bool read_only;      /**< The text can be selected and copied only */
    bool multiline;      /**< Lines break at newlines and the text scrolls both ways */
    int32_t tab_size;    /**< Columns of a tab stop of a multiline field, 0 leaves Tab to move
                          *   the focus */
});

/** Where the caret of a TextEdit is and how far its text scrolled, written by the engine and
 * read only for applications.
 */
ECS_STRUCT(TextEditStatus, {
    int32_t caret;      /**< Byte offset of the caret in value */
    int32_t anchor;     /**< Byte offset of the other end of the selection, caret when none */
    float scroll;       /**< Logical pixels the text is shifted left to keep the caret in view */
    bool focused;       /**< The entity has the focus, so the caret and the selection show */
    float scroll_y;     /**< Logical pixels a multiline text is shifted up, to keep the caret in
                         *   view or by the wheel */
    int32_t line;       /**< Line of the caret, 0 for the first */
    int32_t column;     /**< Characters between the start of the line of the caret and it */
    int32_t lines;      /**< Lines of value, one more than its newlines */
    float line_height;  /**< Logical pixels between two lines, 0 while the font loads */
});

/** A UI on the main surface: a scene of its own, drawn over the game by a view of its own.
 *
 * While open, box.ui keeps the scene scope.ui with a camera and the layout root scope.ui.screen,
 * the view scope.view and the managed script "script" below this entity. Deleted content is built
 * again; the module of the overlay builds the rest of its content in the screen.
 */
ECS_STRUCT(Overlay, {
    char *scope;        /**< Name of the root entity of the content and the view, at the root */
    char *script;       /**< Script relative to the working directory or an ancestor, NULL for
                         *   none. Loads when the overlay opens without it and when it changes;
                         *   a missing file is looked for again the next time the overlay opens */
    char *panel;        /**< Path of the template that scope.ui.screen.panel instantiates, NULL
                         *   for no panel */
    Layout layout;      /**< Layout of the screen, which fills the first Surface that does not
                         *   render into a texture, BOX_SURFACE_WIDTH by BOX_SURFACE_HEIGHT points
                         *   without one */
    int32_t order;      /**< Order of the view, which has no clear, lighting, culling or effects */
    bool open;          /**< The overlay is shown; closing clears a keyboard focus inside it */
    bool keep;          /**< Closing deletes the view only, so the overlay opens again quickly;
                         *   without keep it deletes the scene too */
    bool pass_through;  /**< The scene has SpatialIgnore: picks pass through and it costs no
                         *   spatial update */
});

/** What box.ui made of an Overlay, written by the engine and read only for applications.
 *
 * Every change is written with ecs_modified: the content was built, the view created or deleted,
 * the screen moved to another surface or resized, the script loaded or loaded again.
 */
ECS_STRUCT(OverlayStatus, {
    ecs_entity_t view;      /**< View of the content while the overlay is open, else 0 */
    ecs_entity_t root;      /**< Scene root of the content, 0 while there is none */
    ecs_entity_t camera;    /**< Camera of the view */
    ecs_entity_t screen;    /**< Layout root that fills the surface */
    ecs_entity_t panel;     /**< Instance of the panel template, 0 without one */
    ecs_entity_t script;    /**< Managed script of the content, 0 before it loads */
    ecs_entity_t surface;   /**< Surface the screen fills, 0 while the world has none */
    float width;            /**< Width in points of the screen */
    float height;           /**< Height in points of the screen */
    int32_t loads;          /**< Times the script loaded, loading again included */
    bool missing;           /**< The script was not found since the overlay opened */
});

/** Register the box.ui module.
 *
 * Registers on.change, on.submit, ui.changed, ui.submit and ui.activation(e), which tells which
 * entity box.ui counts an on.activate of flecs for. The focus events, focus() and on.activate
 * are those of flecs.script.input, whose focus box.ui drives.
 *
 * Creates box.ui.theme with a UiTheme and clears the flecs focus that box.input gave its screen.
 * The widget library box.widgets is not loaded: an application that uses widgets loads it.
 *
 * @param world The world
 */
void BoxUiImport(
    ecs_world_t *world);

/** Move the keyboard focus to an entity from C, as focus() does from an async block.
 *
 * Goes through ecs_script_set_focus. The focus is visible when the last press or Tab that moved
 * the focus was Tab. Resumes the async blocks that on.focus and on.blur resolved.
 *
 * @param world The world
 * @param entity The entity, 0 clears the focus; an entity that cannot take it changes nothing
 * @return Whether the focus is on entity (or cleared for 0) when the call returns
 */
bool box_ui_focus(
    ecs_world_t *world,
    ecs_entity_t entity);

/** Select a range of the value of a TextEdit from C, as ui.select(entity, anchor, caret) does
 * from a script, and scroll the caret into view.
 *
 * Offsets past the end of the value go to its end, offsets inside a character to its start.
 *
 * @param world The world
 * @param entity The entity with the TextEdit
 * @param anchor Byte offset of the end of the selection the caret is not at
 * @param caret Byte offset of the caret
 * @return Whether the entity has a TextEdit
 */
bool box_ui_select(
    ecs_world_t *world,
    ecs_entity_t entity,
    int32_t anchor,
    int32_t caret);

/** Get the text that KeyCapture took from Input.text this frame.
 *
 * @param world The world
 * @return UTF-8 text, empty when it took none, valid until the next frame
 */
const char* box_ui_text(
    const ecs_world_t *world);

/** Find where a word move of a TextEdit goes from a byte offset, as Ctrl+Left and Ctrl+Right do.
 *
 * Words are runs of letters and digits (ASCII and every code point above U+007F, characters as
 * box_utf8_next decodes them) and runs of other characters that are not spaces. A move skips the
 * spaces next to the offset, then one run: forward to its end, back to its start.
 *
 * Ctrl+Backspace and Ctrl+Delete erase what the move passes over. A double click selects the run
 * under the pointer, spaces included. In a password a word move goes to the start or the end.
 *
 * @param text UTF-8 text
 * @param offset Byte offset, moved to the start of the character it is in
 * @param forward Whether the move goes right
 * @return The byte offset the move ends at
 */
int32_t box_ui_word_move(
    const char *text,
    int32_t offset,
    bool forward);

/** Get the text that KeyCapture took from Input.paste this frame.
 *
 * @param world The world
 * @return UTF-8 text, empty when it took none, valid until the next frame
 */
const char* box_ui_paste(
    const ecs_world_t *world);

#ifdef __cplusplus
}
#endif

#undef ECS_META_IMPL

#endif
