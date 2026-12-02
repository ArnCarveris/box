/**
 * @file editor/ui.c
 * @brief The editor content: the panel of its Overlay, an instance of the template of
 * etc/editor/editor.flecs, docked to a side of the surface.
 */

#include "editor.h"

void box_editor_ui_sync(
    ecs_world_t *world,
    box_editor_t *ed,
    const OverlayStatus *status,
    const Editor *editor)
{
    float share = editor->width;
    if (status->panel != ed->panel) {
        ed->panel = status->panel;
        ed->relayout = true;
        if (ed->panel) {
            ecs_add(world, ed->panel, InputBlocker);
        }
    }

    if (status->width != ed->width) {
        ed->width = status->width;
        ed->relayout = true;
    }

    if (!ed->relayout || !ed->panel) {
        goto done;
    }

    share = share > 0 ? share : 0;
    share = share < 1 ? share : 1;
    ecs_set(world, ed->panel, LayoutItem, {
        .width = { .mode = SizeModeFixed, .value = share * ed->width },
        .height = { .mode = SizeModeGrow, .value = 1 }
    });
    ed->relayout = false;
done:
    return;
}
