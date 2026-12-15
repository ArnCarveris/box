/**
 * @file box/startup.h
 * @brief The startup overlay: while an app starts and box works on a blocking task, a panel in
 * the middle of the surface lists the tasks of InProgressTask with their progress.
 *
 * A long first load, such as the cold shader compiles of a D3D device, then reads as progress
 * instead of a frozen or empty window. The overlay closes once no blocking task is left and
 * stays closed, so later background work such as a rebake after an edit does not bring it back.
 *
 * The renderer draws the panel with a shader and a font of its own, so it shows from the first
 * frame, before any shader, font or script of the engine is loaded.
 */

#ifndef BOX_STARTUP_H
#define BOX_STARTUP_H

#include "types.h"
#include "task.h"

#ifdef BOX_STARTUP_IMPL
#define ECS_META_IMPL IMPL
#else
#define ECS_META_IMPL EXTERN
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** Frames in a row without a blocking task that end the startup: the overlay closes, or never
 * opens when no blocking task came in that time once the app started */
#define BOX_STARTUP_FRAMES (10)

/** The startup overlay singleton.
 *
 * The overlay may open in a run of box_app_run with a window that writes no capture (App.out),
 * or when enabled is set. It opens while a task of InProgressTask is blocking, and once none
 * is left it closes and the startup is finished.
 */
ECS_STRUCT(StartupOverlay, {
    bool enabled;       /**< The overlay may open in any world, such as one that tests it */
    bool disabled;      /**< The overlay never opens, an app that shows its own progress */
    bool open;          /**< The overlay is shown, written by box.startup */
    bool finished;      /**< The startup is over and the overlay does not open again, written
                         *   by box.startup */
});

/** Register the box.startup module.
 *
 * Creates the StartupOverlay singleton, closed.
 *
 * @param world The world
 */
void BoxStartupImport(
    ecs_world_t *world);

#ifdef __cplusplus
}
#endif

#undef ECS_META_IMPL

#endif
