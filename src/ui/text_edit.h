/**
 * @file ui/text_edit.h
 * @brief Private parts of TextEdit shared by its files: an edit of one event, the steps of the
 * undo history and the helpers that read lines and words of a value and change it.
 */

#ifndef BOX_UI_TEXT_EDIT_H
#define BOX_UI_TEXT_EDIT_H

#include "ui.h"
#include "../text/text.h"

/** Seconds between two presses that count as one double or triple click */
#define BOX_UI_EDIT_CLICK_TIME (0.5)

/** Points two presses of one double or triple click may lie apart */
#define BOX_UI_EDIT_CLICK_DIST (4.0f)

/** Width of the caret in logical pixels */
#define BOX_UI_EDIT_CARET_WIDTH (1.0f)

/** Em size of a new TextEdit */
#define BOX_UI_EDIT_SIZE_DEFAULT (16.0f)

/** Line height of a TextEdit whose font is not loaded yet, in ems */
#define BOX_UI_EDIT_LINE_GUESS (1.25f)

/** The character a password shows for each character, U+2022 */
#define BOX_UI_EDIT_BULLET "\xE2\x80\xA2"

/** Bytes of BOX_UI_EDIT_BULLET */
#define BOX_UI_EDIT_BULLET_SIZE (3)

/** Position z of the parts inside the content element, the draw order of siblings */
#define BOX_UI_EDIT_Z_SELECTION (1.0f)
#define BOX_UI_EDIT_Z_TEXT (2.0f)
#define BOX_UI_EDIT_Z_CARET (3.0f)

/** Word classes of the characters of a TextEdit value */
#define BOX_UI_EDIT_SPACE (0)
#define BOX_UI_EDIT_WORD (1)
#define BOX_UI_EDIT_OTHER (2)

/** Seconds within which typed or erased characters merge into the last undo step */
#define BOX_UI_EDIT_MERGE_TIME (1.0)

/** Most undo steps a TextEdit keeps */
#define BOX_UI_EDIT_UNDO_MAX (1000)

/** Lines one wheel step scrolls a multiline TextEdit */
#define BOX_UI_EDIT_WHEEL_LINES (3.0f)

/** Kinds of change: the undo step of a typed or an erased character merges into the last step
 * of its kind, the other changes make steps of their own */
#define BOX_UI_EDIT_STEP_OTHER (0)
#define BOX_UI_EDIT_STEP_TYPE (1)
#define BOX_UI_EDIT_STEP_ERASE (2)
#define BOX_UI_EDIT_STEP_DELETE (3)

#ifdef __APPLE__
/** macOS moves by word with Alt and takes shortcuts with Cmd */
#define BOX_UI_EDIT_MAC (true)
#else
/** Other platforms move by word and take shortcuts with Ctrl */
#define BOX_UI_EDIT_MAC (false)
#endif

/** A TextEdit being edited by one event */
typedef struct box_ui_edit_t {
    ecs_entity_t e;        /**< The entity */
    const TextEdit *te;    /**< Its TextEdit */
    TextEditState *s;      /**< Its parts */
    TextEditStatus status; /**< Caret and anchor, written back when the edit ends */
    const char *value;     /**< TextEdit.value, never NULL */
    int32_t length;        /**< Bytes of value */
} box_ui_edit_t;

/** A change of the value of a TextEdit that undo reverts and redo applies again */
typedef struct box_ui_edit_step_t {
    int32_t at;            /**< Byte offset the change starts at */
    char *removed;         /**< Text it removed, NULL for none */
    int32_t removed_size;  /**< Bytes of removed */
    char *inserted;        /**< Text it inserted, NULL for none */
    int32_t inserted_size; /**< Bytes of inserted */
    int32_t before[2];     /**< Caret and anchor before the change */
    int32_t after[2];      /**< Caret and anchor after it */
    double time;           /**< Frame clock seconds of the last change merged into it */
    int32_t kind;          /**< BOX_UI_EDIT_STEP_* */
    bool sealed;           /**< A caret move or an undo came after it, so nothing merges into it */
} box_ui_edit_step_t;

/** The undo history of a TextEdit */
struct box_ui_edit_history_t {
    ecs_vec_t undo;  /**< box_ui_edit_step_t undo reverts, the last one first */
    ecs_vec_t redo;  /**< box_ui_edit_step_t redo applies again, the last one first */
    uint64_t hash;   /**< Hash of the value the edit last wrote, which tells a value set from
                      *   outside, after which the steps no longer apply */
};

/** Free the steps of an undo or a redo stack and empty it.
 *
 * @param steps The box_ui_edit_step_t
 */
void box_ui_edit_steps_clear(
    ecs_vec_t *steps);

/** Free an undo history.
 *
 * @param h The history, NULL for none
 */
void box_ui_edit_history_free(
    box_ui_edit_history_t *h);

/** Get the frame clock, which advances by the delta time of every frame.
 *
 * @param world The world
 * @return Seconds since the world started
 */
double box_ui_edit_now(
    const ecs_world_t *world);

/** Hash a value, FNV-1a.
 *
 * @param value The bytes
 * @param length Number of bytes
 * @return The hash
 */
uint64_t box_ui_edit_hash(
    const char *value,
    int32_t length);

/** Get the word class of a code point: spaces, letters and digits (ASCII and every code point
 * above U+007F), or other characters.
 *
 * @param code The code point
 * @return BOX_UI_EDIT_SPACE, BOX_UI_EDIT_WORD or BOX_UI_EDIT_OTHER
 */
int32_t box_ui_edit_kind(
    int32_t code);

/** Find where a word move of an edit goes; a password moves to its start or end.
 *
 * @param ed The edit
 * @param at The byte offset
 * @param forward Whether the move goes right
 * @return The byte offset the move ends at
 */
int32_t box_ui_edit_word_move(
    const box_ui_edit_t *ed,
    int32_t at,
    bool forward);

/** Find the run of one word class around the character at a byte offset, spaces included, the
 * selection of a double click. Decodes forward from the start, as box_ui_edit_word does. A
 * password selects everything.
 *
 * @param ed The edit
 * @param at Byte offset of the character, the length for the last one
 * @param range Receives the byte range of the run
 */
void box_ui_edit_word_at(
    const box_ui_edit_t *ed,
    int32_t at,
    int32_t *range);

/** Find the start of the line of a byte offset.
 *
 * @param value The value
 * @param at The byte offset
 * @return Byte offset after the newline before it, 0 on the first line
 */
int32_t box_ui_edit_line_start(
    const char *value,
    int32_t at);

/** Find the end of the line of a byte offset.
 *
 * @param value The value
 * @param length Bytes of the value
 * @param at The byte offset
 * @return Byte offset of the newline after it, length on the last line
 */
int32_t box_ui_edit_line_end(
    const char *value,
    int32_t length,
    int32_t at);

/** Find the end of the indentation of a line, its leading spaces and tabs.
 *
 * @param value The value
 * @param length Bytes of the value
 * @param start Byte offset of the start of the line
 * @return Byte offset of the first character of the line that is no space or tab
 */
int32_t box_ui_edit_indent_end(
    const char *value,
    int32_t length,
    int32_t start);

/** Count the lines of a value and find the line and the column of a byte offset.
 *
 * @param value The value
 * @param length Bytes of the value
 * @param at The byte offset
 * @param line Receives the line of the offset, 0 for the first
 * @param column Receives the characters between the start of the line and the offset
 * @return Number of lines, one more than the newlines
 */
int32_t box_ui_edit_lines(
    const char *value,
    int32_t length,
    int32_t at,
    int32_t *line,
    int32_t *column);

/** Get the offset in the shown text of a byte offset of the value.
 *
 * @param ed The edit
 * @param at Byte offset in the value
 * @return Byte offset in what the Text part shows
 */
int32_t box_ui_edit_shown(
    const box_ui_edit_t *ed,
    int32_t at);

/** Get the byte offset of the value at an offset of the shown text.
 *
 * @param ed The edit
 * @param at Byte offset in what the Text part shows
 * @return Byte offset in the value, at the start of a character
 */
int32_t box_ui_edit_unshown(
    const box_ui_edit_t *ed,
    int32_t at);

/** Start an edit of a TextEdit, building its parts when it has none.
 *
 * @param world The world, not deferred
 * @param e The entity
 * @param ed Receives the edit
 * @return False when the entity has no TextEdit
 */
bool box_ui_edit_begin(
    ecs_world_t *world,
    ecs_entity_t e,
    box_ui_edit_t *ed);

/** Seal the last undo step, so the next change makes a step of its own.
 *
 * @param ed The edit
 */
void box_ui_edit_seal(
    box_ui_edit_t *ed);

/** Move the caret of an edit, restarting the blink and scrolling it into view.
 *
 * @param world The world
 * @param ed The edit
 * @param caret The new caret
 * @param extend Whether the selection follows; else the anchor moves with the caret
 */
void box_ui_edit_move(
    const ecs_world_t *world,
    box_ui_edit_t *ed,
    int32_t caret,
    bool extend);

/** End an edit: write the caret and the anchor and draw the TextEdit.
 *
 * @param world The world
 * @param st The module state
 * @param ed The edit
 */
void box_ui_edit_end(
    ecs_world_t *world,
    box_ui_state_t *st,
    box_ui_edit_t *ed);

/** Record a change of an edit in its undo history, merged into the last step when it continues
 * it, and drop the steps redo would apply.
 *
 * @param world The world
 * @param ed The edit, before the change
 * @param from First byte the change replaces
 * @param to Byte after the bytes it replaces
 * @param text The text it inserts
 * @param size Bytes of text
 * @param after Caret and anchor after the change
 * @param kind BOX_UI_EDIT_STEP_* of the change
 */
void box_ui_edit_record(
    const ecs_world_t *world,
    box_ui_edit_t *ed,
    int32_t from,
    int32_t to,
    const char *text,
    int32_t size,
    const int32_t *after,
    int32_t kind);

/** Replace a byte range of the value with text, put the caret and the anchor where they go and
 * report a change. Records nothing.
 *
 * @param world The world
 * @param st The module state
 * @param ed The edit, whose pointers are taken again after the write
 * @param from First byte of the range
 * @param to Byte after the range
 * @param text The text
 * @param size Bytes of the text
 * @param after Caret and anchor after the change
 */
void box_ui_edit_write(
    ecs_world_t *world,
    box_ui_state_t *st,
    box_ui_edit_t *ed,
    int32_t from,
    int32_t to,
    const char *text,
    int32_t size,
    const int32_t *after);

/** Replace a byte range of the value with text, record the change and report it.
 *
 * @param world The world
 * @param st The module state
 * @param ed The edit, whose pointers are taken again after the write
 * @param from First byte of the range
 * @param to Byte after the range
 * @param text The text
 * @param size Bytes of the text
 * @param caret Caret after the change, the anchor goes there too
 * @param kind BOX_UI_EDIT_STEP_* of the change
 */
void box_ui_edit_change(
    ecs_world_t *world,
    box_ui_state_t *st,
    box_ui_edit_t *ed,
    int32_t from,
    int32_t to,
    const char *text,
    int32_t size,
    int32_t caret,
    int32_t kind);

/** Undo the last change of an edit, or redo the last change undo reverted.
 *
 * @param world The world
 * @param st The module state
 * @param ed The edit
 * @param redo Whether to redo
 */
void box_ui_edit_undo(
    ecs_world_t *world,
    box_ui_state_t *st,
    box_ui_edit_t *ed,
    bool redo);

/** Remove the selection of an edit, or the range from one offset to the caret without one.
 *
 * @param world The world
 * @param st The module state
 * @param ed The edit
 * @param to The other end of the range to remove when nothing is selected
 * @param kind BOX_UI_EDIT_STEP_* of a removal without a selection
 */
void box_ui_edit_erase(
    ecs_world_t *world,
    box_ui_state_t *st,
    box_ui_edit_t *ed,
    int32_t to,
    int32_t kind);

#endif
