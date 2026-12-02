/**
 * @file editor/editor.h
 * @brief Private state of the box.editor module and the functions its sources share.
 */

#ifndef BOX_EDITOR_INTERNAL_H
#define BOX_EDITOR_INTERNAL_H

#include <box.h>

/** State of the editor of a world, owned by the module */
typedef struct box_editor_t {
    ecs_entity_t module;        /**< The box.editor module */
    ecs_entity_t overlay;       /**< Entity of the Overlay of box.ui that shows the editor */
    ecs_entity_t panel;         /**< Panel of the overlay the editor last set up, 0 for none */
    float width;                /**< Surface width in points the panel was laid out for */
    bool relayout;              /**< Editor changed since the panel was laid out */
} box_editor_t;

/** Private singleton that points to the editor state of a world */
typedef struct EditorHost {
    box_editor_t *ed;   /**< The state, freed when the world is deleted */
} EditorHost;

extern ECS_COMPONENT_DECLARE(EditorHost);

/** Set up the panel of the overlay as the editor panel and dock it to its side at its share of
 * the surface width, when the panel, the surface or the Editor singleton changed.
 *
 * @param world The world
 * @param ed The editor state
 * @param status The OverlayStatus of the editor
 * @param editor The Editor singleton
 */
void box_editor_ui_sync(
    ecs_world_t *world,
    box_editor_t *ed,
    const OverlayStatus *status,
    const Editor *editor);

/** Register the edit command that opens and closes the editor.
 *
 * @param world The world
 */
void box_editor_commands_init(
    ecs_world_t *world);

#endif
