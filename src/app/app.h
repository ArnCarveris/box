/**
 * @file app/app.h
 * @brief Process measurements and the temporary folder shared by the box.app sources.
 */

#ifndef BOX_APP_INTERNAL_H
#define BOX_APP_INTERNAL_H

#include <box.h>
#include <sys/types.h>
#include "clock.h"

int box_app_views(ecs_world_t *world);

/** Register HotReload and the system that reloads the scripts it marks, after the file watch.
 *
 * @param world The world
 */
void box_hot_reload_init(
    ecs_world_t *world);

/** Install the log tap of the process for a world: it counts the errors and keeps the last
 * messages until the last world that uses it is deleted.
 *
 * @param world The world
 */
void box_app_log_init(
    ecs_world_t *world);

/** Get the number of messages of error level the process logged while the tap was installed.
 *
 * @return The count
 */
int32_t box_app_log_errors(void);

/** Get the number of messages the log tap kept since it was installed.
 *
 * @return The count
 */
int64_t box_app_log_messages(void);

/** Convert a level name or number to a flecs log level.
 *
 * @param name fatal, error, warning, info, debug or a number; NULL or empty for every level
 * @param out Receives the level
 * @return 0 on success, -1 when the name is not a level
 */
int box_app_log_level(
    const char *name,
    int32_t *out);

/** List the last kept log messages at a level or more severe, oldest first, one per line as
 * level: message.
 *
 * @param level The flecs log level
 * @param count Most messages to list
 * @return The list, which the caller frees
 */
char* box_app_log_list(
    int32_t level,
    int32_t count);

/** Get the size of a surface, the default size for a side it does not set.
 *
 * @param world The world
 * @param surface The surface
 * @param width Receives the width in points
 * @param height Receives the height in points
 */
void box_app_surface_size(
    ecs_world_t *world,
    ecs_entity_t surface,
    float *width,
    float *height);

/** Place a camera so it looks at the entity of App.camera_at, 20 degrees above it, from its
 * distance and angle. Raises a far plane that does not reach the entity.
 *
 * @param world The world
 * @param surface The surface that shows the camera
 * @param camera The camera, 0 for none
 * @return 0 when the camera was placed, nonzero with an error logged when it was not
 */
int box_app_camera_at(
    ecs_world_t *world,
    ecs_entity_t surface,
    ecs_entity_t camera);

/** Decide whether a machine is oversubscribed for a process with a CPU budget.
 *
 * @param load Load average over the last minute
 * @param cores Number of online cores
 * @param budget Percentage of one core the process may use, 0 for no limit, which counts as a
 *        floor of one core: an unlimited run may use more, but counting every core would refuse it
 *        at almost any load
 * @return Whether the load plus the cores the budget claims exceeds the core count
 */
bool box_app_oversubscribed(
    double load,
    int32_t cores,
    float budget);

/** Refuse a headless start when the machine is oversubscribed for the CPU budget.
 *
 * @param budget Percentage of one core the process may use, 0 for no limit
 * @return 0 when the process may start, nonzero when the machine is oversubscribed
 */
int box_app_guard(
    float budget);

/** Compute the sleep that brings a process back within its CPU budget.
 *
 * @param cpu_used CPU seconds the process used during the interval
 * @param wall_used Wall seconds since the interval started, which is the deadline of the
 *        previous sleep, so the time a late wake up overslept counts toward this one
 * @param budget Percentage of one core the process may use
 * @return Seconds to sleep, 0 when the process is within its budget
 */
double box_app_pace(
    double cpu_used,
    double wall_used,
    double budget);

#ifndef _WIN32
/** Decide whether the root of the temporary folders keeps the folder of a process safe from
 * other users: it must be a real folder, owned by the user or by root, and sticky when others
 * can write it.
 *
 * @param mode The mode of the root, as lstat reports it
 * @param owner The user that owns the root
 * @param user The user of the process
 * @return NULL when the root is safe, otherwise why it is not
 */
const char* box_app_tmp_root_problem(
    mode_t mode,
    uid_t owner,
    uid_t user);
#endif

/** Create the private temporary folder of the process, or share the one it created, and
 * remove it when the last world that uses it is deleted.
 *
 * A folder of the current user that an earlier process with the same pid left at the path is
 * removed first; anything else at the path is refused and left alone.
 *
 * @param world The world
 * @return The folder path, which the caller frees, or NULL when it could not be created
 */
char* box_app_tmp_open(
    ecs_world_t *world);

/** Open the temporary folder of a headless process and stop the world when that fails.
 *
 * @param world The world
 * @return The folder path, which the caller frees, or NULL when it could not be created
 */
char* box_app_tmp_create(
    ecs_world_t *world);

#endif
