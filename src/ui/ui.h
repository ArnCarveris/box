/**
 * @file ui/ui.h
 * @brief Private state of box.ui and the functions its sources share: the focus model, the key
 * claim, the event waiters and ui.activation, the filter of the on.activate of flecs.
 */

#ifndef BOX_UI_INTERNAL_H
#define BOX_UI_INTERNAL_H

#include <box.h>
#include "../input/input.h"
#include "../picking/picking.h"

/** Most entities an event bubbles through or an ancestor walk visits */
#define BOX_UI_DEPTH_MAX (256)

/** Most rounds of resuming tasks after the events of one call */
#define BOX_UI_PROGRESS_MAX (16)

/** Passes of the tasks a held event waits for its target to wait again, and a resolved target is
 * held for: a task resolved in a pass resumes in that pass or the next one */
#define BOX_UI_HELD_PASSES (2)

/** What a script task waits for */
typedef enum box_ui_wait_kind_t {
    BoxUiWaitChange,   /**< on.change */
    BoxUiWaitSubmit,   /**< on.submit */
    BoxUiWaitCount     /**< Number of kinds */
} box_ui_wait_kind_t;

typedef struct box_ui_state_t box_ui_state_t;

/** Context of an async function that waits for one kind of event */
typedef struct box_ui_wait_ctx_t {
    box_ui_state_t *st;      /**< The module state */
    box_ui_wait_kind_t kind; /**< What the function waits for */
} box_ui_wait_ctx_t;

/** An on.change or on.submit event of a target, or a target and kind an event resolved */
typedef struct box_ui_held_t {
    ecs_entity_t target;     /**< Entity the event is for */
    box_ui_wait_kind_t kind; /**< What the event is */
    UiChangeEvent event;     /**< The event, unused for a resolved target */
    int32_t passes;          /**< Passes of the tasks it was kept through */
} box_ui_held_t;

/** A script task waiting in ui.delay */
typedef struct box_ui_timer_t {
    ecs_script_future_t *future; /**< Future the wait resolves */
    float seconds;               /**< Seconds the task waits for */
    float left;                  /**< Seconds of world time left */
} box_ui_timer_t;

/** A key event as the focus model and the text field follow it */
typedef struct box_ui_key_t {
    Key key;     /**< The key */
    bool down;   /**< The key went down or repeated, false when it came up */
    bool repeat; /**< The platform repeated the held key */
    bool ctrl;   /**< A control key is held */
    bool shift;  /**< A shift key is held */
    bool alt;    /**< An alt key is held */
    bool meta;   /**< A super key is held */
} box_ui_key_t;

/** The undo history of a TextEdit, defined in ui/text_edit.h */
typedef struct box_ui_edit_history_t box_ui_edit_history_t;

/** Private state of a TextEdit: the parts the engine built, its undo history and what the last
 * sync saw */
typedef struct TextEditState {
    ecs_entity_t content;       /**< The ClipChildren element the text scrolls in */
    ecs_entity_t text;          /**< The Text */
    ecs_entity_t selection;     /**< The selection Rect, of the first line of a selection of
                                 *   several lines */
    ecs_entity_t selection_mid; /**< The selection Rect of the lines between, 0 until the edit
                                 *   is multiline */
    ecs_entity_t selection_end; /**< The selection Rect of the last line, 0 until then */
    ecs_entity_t caret;         /**< The caret Rect */
    box_ui_edit_history_t *history; /**< Undo history, NULL before the first change */
    double blink;               /**< Frame clock seconds the caret blink last restarted */
    float goal_x;               /**< X of the caret where the vertical moves started */
    float scroll_max[2];        /**< Largest scroll and scroll_y at the last sync */
    bool goal;                  /**< The last move was vertical, so goal_x holds */
    bool reveal;                /**< The next sync scrolls the caret into view */
    bool focused;               /**< The entity had the focus at the last sync */
    bool dirty;                 /**< The entity waits in box_ui_state_t.edit_dirty for a sync */
    bool added_layout;          /**< The engine added the Layout of the entity */
    bool added_cursor;          /**< The engine added the Cursor of the entity */
} TextEditState;

extern ECS_COMPONENT_DECLARE(TextEditState);

/** Tag of the content and the text part of a TextEdit, whose layout and glyphs it syncs to */
extern ECS_TAG_DECLARE(TextEditPart);

/** Private state of the module, kept on the heap behind the UiState singleton */
struct box_ui_state_t {
    ecs_query_t *focusables;     /**< Entities with Focusable */
    ecs_query_t *scopes;         /**< Entities with FocusScope */
    box_waiters_t waiters;       /**< Tasks of the on.* functions, by box_ui_wait_kind_t */
    ecs_vec_t resolved;          /**< box_ui_held_t, the targets and kinds an event resolved a
                                  *   waiter of in the last BOX_UI_HELD_PASSES passes */
    ecs_vec_t held;              /**< box_ui_held_t, events that reached an ancestor of their
                                  *   widget in resolved before its task waited again */
    ecs_vec_t timers;            /**< box_ui_timer_t of ui.delay */
    ecs_vec_t text;              /**< char of the text KeyCapture took this frame, terminated */
    ecs_vec_t paste;             /**< char of the paste KeyCapture took this frame, terminated */
    box_ui_wait_ctx_t waits[BoxUiWaitCount]; /**< Contexts of the waiting functions */
    ecs_entity_t focused;        /**< Entity with the focus, 0 for none */
    ecs_entity_t previous;       /**< Entity that had the focus before */
    bool visible;                /**< The focus came from the keyboard */
    bool keyboard;               /**< The last press or Tab was Tab, so focus() is visible */
    bool setting;                /**< box_ui_focus_set is in ecs_script_set_focus */
    bool set_visible;            /**< Whether the focus box_ui_focus_set moves is visible */
    bool decided;                /**< The to_focus hook ran since box_ui_focus_set called flecs */
    ecs_entity_t focus_lost;     /**< Event queued when the focused entity loses Focusable */
    ecs_entity_t space;          /**< Focused entity Space went down on, 0 for none */
    ecs_entity_t hold_source;    /**< Focused ActionTrigger element Space holds, 0 for none */
    ecs_entity_t hold_action;    /**< The action it holds */
    bool console;                /**< The console was open when the keys of the frame arrived */
    bool progress;               /**< Futures were resolved since the tasks last resumed */
    ecs_entity_t theme;          /**< The box.ui.theme entity */
    ecs_query_t *edits;          /**< Entities with a TextEdit */
    ecs_vec_t edit_list;         /**< ecs_entity_t scratch of the TextEdit update */
    ecs_vec_t edit_dirty;        /**< ecs_entity_t of the TextEdits that changed since the last
                                 *   update */
    ecs_entity_t edit_focus;     /**< Entity that had the focus at the last TextEdit update */
    ecs_entity_t edit_press;     /**< TextEdit a held left press selects in, 0 for none */
    int32_t edit_clicks;         /**< Clicks of that press: 1, 2 for words, 3 for everything */
    int32_t edit_word[2];        /**< Byte range of the word a double click selected */
    vec2 edit_pointer;           /**< The pointer of the press in its content element */
    ecs_entity_t edit_click;     /**< TextEdit the last left press went to */
    double edit_click_time;      /**< Frame clock seconds of that press */
    vec2 edit_click_at;          /**< Window point of that press */
    ecs_query_t *overlays;       /**< Entities with an Overlay */
    ecs_query_t *surfaces;       /**< Entities with a Surface */
    bool surfaces_changed;       /**< A Surface or SurfaceStatus changed since the last measure */
    ecs_entity_t surface;        /**< Surface the overlays fill, 0 while the world has none */
    float surface_width;         /**< Width in points of the overlays */
    float surface_height;        /**< Height in points of the overlays */
    int32_t overlay_watch;       /**< Id of the file watch kind of the overlay scripts */
    ecs_vec_t overlay_reloads;   /**< ecs_entity_t of the overlay scripts that changed on disk */
    ecs_vec_t overlay_list;      /**< ecs_entity_t scratch of the overlay update */
};

/** Singleton that owns the state of the module */
typedef struct UiState {
    box_ui_state_t *state; /**< The state */
} UiState;

extern ECS_COMPONENT_DECLARE(UiState);

/** Get the state of the module, NULL when it is not imported or the world is torn down.
 *
 * @param world The world or a stage
 * @return The state
 */
box_ui_state_t* box_ui_state(
    const ecs_world_t *world);

/** Check whether an entity can take the focus: alive, Focusable, not disabled, not a prefab.
 *
 * @param world The world
 * @param e The entity
 * @return Whether it can take the focus
 */
bool box_ui_can_focus(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Check whether an entity is an entity or one of its ancestors.
 *
 * @param world The world
 * @param ancestor The entity that may be an ancestor
 * @param e The entity, 0 for none
 * @return Whether ancestor is e or above it
 */
bool box_ui_is_up(
    const ecs_world_t *world,
    ecs_entity_t ancestor,
    ecs_entity_t e);

/** Move the focus through ecs_script_set_focus, whose to_focus hook publishes Focused and
 * FocusStatus before flecs sends on.blur and on.focus.
 *
 * flecs does not call the hook when its focus already is e, so the call publishes then.
 *
 * @param world The world
 * @param st The module state
 * @param e The entity, 0 clears the focus; it must be able to take the focus
 * @param visible Whether the focus comes from the keyboard
 */
void box_ui_focus_set(
    ecs_world_t *world,
    box_ui_state_t *st,
    ecs_entity_t e,
    bool visible);

/** Publish a focus the flecs focus already has or is about to get: Focused, FocusStatus and the
 * end of the Space press and hold of the entity that lost it. Sends no event.
 *
 * @param world The world
 * @param st The module state
 * @param e The entity, 0 for none
 * @param visible Whether the focus comes from the keyboard
 */
void box_ui_focus_apply(
    ecs_world_t *world,
    box_ui_state_t *st,
    ecs_entity_t e,
    bool visible);

/** Check whether the flecs focus can be used: flecs.script.input is imported and the world is
 * not torn down.
 *
 * @param world The world or a stage
 * @return Whether ecs_script_set_focus can be called
 */
bool box_ui_events_ready(
    const ecs_world_t *world);

/** Clear the focus when the focused entity can no longer take it.
 *
 * @param world The world
 * @param st The module state
 */
void box_ui_focus_check(
    ecs_world_t *world,
    box_ui_state_t *st);

/** Move the focus as Tab or Shift+Tab does.
 *
 * @param world The world
 * @param st The module state
 * @param pst The picking state, whose views give the first FocusScope
 * @param back Whether the focus moves back, as Shift+Tab does
 * @return Whether a FocusScope took the key
 */
bool box_ui_focus_step(
    ecs_world_t *world,
    box_ui_state_t *st,
    box_pick_state_t *pst,
    bool back);

/** Find the first Focusable entity below a scope in 2D draw order that Tab can reach, the one
 * Tab moves to from outside the scope, leaving out an entity and the entities below it.
 *
 * @param world The world
 * @param st The module state
 * @param scope The scope
 * @param skip Entity left out with the entities below it, 0 for none
 * @return The entity, 0 when there is none
 */
ecs_entity_t box_ui_first_focusable(
    ecs_world_t *world,
    box_ui_state_t *st,
    ecs_entity_t scope,
    ecs_entity_t skip);

/** Register Focusable, the observers that clear the focus and the FocusStatus singleton.
 *
 * @param world The world
 * @param st The module state
 */
void box_ui_focus_import(
    ecs_world_t *world,
    box_ui_state_t *st);

/** Install the key claim in box.input and the hook in box.picking, whose to_focus decides every
 * change of the flecs focus.
 *
 * @param world The world
 * @param st The module state
 */
void box_ui_keys_import(
    ecs_world_t *world,
    box_ui_state_t *st);

/** End the Space hold of a focused ActionTrigger element.
 *
 * @param world The world
 * @param st The module state
 */
void box_ui_hold_release(
    ecs_world_t *world,
    box_ui_state_t *st);

/** Resolve the waiters of an event on a target and every ancestor of it.
 *
 * @param world The world
 * @param st The module state
 * @param kind What the event is
 * @param target The target
 * @param type Type of the value
 * @param value The value the waiters resolve with
 * @return Number of resolved waiters
 */
int32_t box_ui_deliver(
    ecs_world_t *world,
    box_ui_state_t *st,
    box_ui_wait_kind_t kind,
    ecs_entity_t target,
    ecs_entity_t type,
    const void *value);

/** Deliver the held events to the targets that wait again, keep those whose task may still
 * resume, and forget the resolved targets after BOX_UI_HELD_PASSES passes of the tasks. Only a
 * flush after a pass counts: a flush inside a task, where no task resumes, keeps them as they are.
 *
 * @param st The module state
 * @param pass Whether tasks resumed since the last flush
 */
void box_ui_events_flush(
    box_ui_state_t *st,
    bool pass);

/** Resume the tasks whose futures were resolved, unless called from inside a task, and again
 * while that resumes tasks: a resumed task that calls focus() resolves on.blur and on.focus, and
 * flecs leaves the tasks they resume to the next progress inside a task.
 *
 * @param world The world
 * @param st The module state
 */
void box_ui_progress(
    ecs_world_t *world,
    box_ui_state_t *st);

/** Register an async function that waits for one kind of event on an entity.
 *
 * @param world The world
 * @param st The module state
 * @param parent The scope of the function, flecs.script.on
 * @param name Name of the function
 * @param kind What it waits for
 * @param type What it resolves with
 */
void box_ui_wait_function(
    ecs_world_t *world,
    box_ui_state_t *st,
    ecs_entity_t parent,
    const char *name,
    box_ui_wait_kind_t kind,
    ecs_entity_t type);

/** Register on.change, on.submit, ui.changed, ui.submit and ui.delay.
 *
 * @param world The world
 * @param st The module state
 * @param on The flecs.script.on scope
 * @param ui The flecs.script.ui scope
 */
void box_ui_events_import(
    ecs_world_t *world,
    box_ui_state_t *st,
    ecs_entity_t on,
    ecs_entity_t ui);

/** Register ui.activation, which tells which entity box.ui counts an on.activate of flecs for.
 *
 * @param world The world
 * @param ui The flecs.script.ui scope
 */
void box_ui_activation_import(
    ecs_world_t *world,
    ecs_entity_t ui);

/** Register TextEdit, TextEditStatus, their hooks, observer and update system, and ui.select.
 *
 * @param world The world
 * @param st The module state
 * @param ui The flecs.script.ui scope
 */
void box_ui_text_edit_import(
    ecs_world_t *world,
    box_ui_state_t *st,
    ecs_entity_t ui);

/** Insert the text and the paste KeyCapture took this frame into the focused TextEdit.
 *
 * @param world The world
 * @param st The module state
 */
void box_ui_text_edit_input(
    ecs_world_t *world,
    box_ui_state_t *st);

/** Edit the focused TextEdit for a key event.
 *
 * @param world The world
 * @param st The module state
 * @param e The focused entity
 * @param evt The key event
 */
void box_ui_text_edit_key(
    ecs_world_t *world,
    box_ui_state_t *st,
    ecs_entity_t e,
    const box_ui_key_t *evt);

/** Check whether a TextEdit takes Tab, a multiline one with tab stops that is not read only.
 *
 * @param world The world
 * @param e The entity, 0 for none
 * @return Whether Tab edits it rather than moving the focus
 */
bool box_ui_text_edit_tabs(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Scroll the multiline TextEdit a wheel movement is over.
 *
 * @param world The world
 * @param st The module state
 * @param src The wheel event, its delta is the wheel offset
 * @param pick The pick at the cursor of the event
 * @return Whether it scrolled a TextEdit, which keeps the wheel from the scripts
 */
bool box_ui_text_edit_scroll(
    ecs_world_t *world,
    box_ui_state_t *st,
    const EcsScriptMouseEvent *src,
    const box_pick_t *pick);

/** Place the caret or select in a TextEdit for a pointer event after the press focused it.
 *
 * @param world The world
 * @param st The module state
 * @param src The event
 * @param pick The pick it was delivered by
 * @param pressed The buttons that went down
 * @param released The buttons that came up
 */
void box_ui_text_edit_pointer(
    ecs_world_t *world,
    box_ui_state_t *st,
    const EcsScriptMouseEvent *src,
    const box_pick_t *pick,
    uint32_t pressed,
    uint32_t released);

/** Register Overlay, OverlayStatus, the observers of the surfaces and of Overlay and the system
 * that opens, closes, builds and places the overlays and loads their scripts.
 *
 * @param world The world
 * @param st The module state
 */
void box_ui_overlay_import(
    ecs_world_t *world,
    box_ui_state_t *st);

/** Register UiTheme, the box.ui.theme entity, ui.sibling, ui.root, ui.focused and
 * ui.first_focusable, and load the widget library.
 *
 * A script owns the entities it declares that no other script owns and deletes them when it is
 * updated or deleted. The theme entity is owned by the module, so it survives the scenes that
 * assign it.
 *
 * @param world The world
 * @param ui The flecs.script.ui scope
 */
void box_ui_widgets_import(
    ecs_world_t *world,
    ecs_entity_t ui);

#endif
