/**
 * @file app/log.c
 * @brief The log tap of the process: counts the errors and keeps the last messages for the logs
 * command.
 */

#include "app.h"
#include <stdlib.h>
#include <string.h>

/** Log messages the tap keeps */
#define BOX_APP_LOG_MAX (1024)

/** One kept log message */
typedef struct box_app_log_entry_t {
    char *msg;          /**< The message without color codes */
    int32_t level;      /**< Flecs log level of the message */
} box_app_log_entry_t;

/** A log level name and the flecs level it stands for */
typedef struct box_app_log_level_t {
    const char *name;   /**< Level name */
    int32_t level;      /**< Flecs log level */
} box_app_log_level_t;

/** Level names, most severe first */
static const box_app_log_level_t box_app_log_levels[] = {
    { "fatal", -4 },
    { "error", -3 },
    { "warning", -2 },
    { "info", 0 },
    { "debug", 1 },
    { NULL, 0 }
};

/** Ring of kept messages, shared by every world of the process */
static box_app_log_entry_t box_app_log_ring[BOX_APP_LOG_MAX];

/** Messages kept since the tap was installed */
static int32_t box_app_log_count;

/** Messages of error level the process has logged while the tap was installed */
static int32_t box_app_log_error_count;

/** Worlds that import box.app, which share the tap */
static int32_t box_app_log_users;

/** Guards the ring and the count */
static ecs_os_mutex_t box_app_log_lock;

/** Log callback the tap passes messages on to */
static ecs_os_api_log_t box_app_log_prev;

/** Get the name of a flecs log level: the least severe name at or above its severity.
 *
 * @param level The flecs log level
 * @return The name
 */
static const char* box_app_log_level_name(
    int32_t level)
{
    const char *result = box_app_log_levels[0].name;
    int32_t i;
    for (i = 0; box_app_log_levels[i].name; i ++) {
        if (box_app_log_levels[i].level <= level) {
            result = box_app_log_levels[i].name;
        }
    }

    return result;
}

/** Copy a message without its ANSI color codes.
 *
 * @param msg The message
 * @return The copy, which the caller frees
 */
static char* box_app_log_strip(
    const char *msg)
{
    char *result = ecs_os_strdup(msg ? msg : "");
    char *in = result, *out = result;
    while (in[0]) {
        if (in[0] == '\033' && in[1] == '[') {
            in += 2;
            while (in[0] && !((in[0] >= 'a' && in[0] <= 'z') || (in[0] >= 'A' && in[0] <= 'Z'))) {
                in ++;
            }

            in += in[0] ? 1 : 0;
            continue;
        }

        *out++ = *in++;
    }

    out[0] = '\0';

    return result;
}

/** Log hook: count the messages of error level, keep the message in the ring and pass it on to
 * the previous hook.
 *
 * @param level The flecs log level
 * @param file The file that logged
 * @param line The line that logged
 * @param msg The message
 */
static void box_app_log_hook(
    int32_t level,
    const char *file,
    int32_t line,
    const char *msg)
{
    char *copy = box_app_log_strip(msg);
    if (level <= -3) {
        ecs_os_ainc(&box_app_log_error_count);
    }

    ecs_os_mutex_lock(box_app_log_lock);
    box_app_log_entry_t *entry = &box_app_log_ring[box_app_log_count % BOX_APP_LOG_MAX];
    char *old = entry->msg;
    entry->msg = copy;
    entry->level = level;
    box_app_log_count ++;
    ecs_os_api_log_t prev = box_app_log_prev;
    ecs_os_mutex_unlock(box_app_log_lock);

    ecs_os_free(old);
    if (prev) {
        prev(level, file, line, msg);
    }
}

/** Remove the tap when the last world that uses it is deleted and nothing hooked the log after
 * it; else the tap stays with its state and passes messages on.
 *
 * @param world The world
 * @param ctx Unused
 */
static void box_app_log_fini(
    ecs_world_t *world,
    void *ctx)
{
    int32_t i;
    (void)world;
    (void)ctx;
    box_app_log_users --;
    if (box_app_log_users || ecs_os_api.log_ != box_app_log_hook) {
        goto done;
    }

    ecs_os_api.log_ = box_app_log_prev;
    box_app_log_prev = NULL;
    for (i = 0; i < BOX_APP_LOG_MAX; i ++) {
        ecs_os_free(box_app_log_ring[i].msg);
        box_app_log_ring[i].msg = NULL;
    }

    box_app_log_count = 0;
    ecs_os_mutex_free(box_app_log_lock);
    box_app_log_lock = 0;
done:
    return;
}

void box_app_log_init(
    ecs_world_t *world)
{
    if (!box_app_log_users && ecs_os_api.log_ != box_app_log_hook) {
        box_app_log_lock = ecs_os_mutex_new();
        box_app_log_prev = ecs_os_api.log_;
        ecs_os_api.log_ = box_app_log_hook;
    }

    box_app_log_users ++;
    ecs_atfini(world, box_app_log_fini, NULL);
}

int32_t box_app_log_errors(void)
{
    return box_app_log_error_count;
}

int64_t box_app_log_messages(void)
{
    int64_t result;
    ecs_os_mutex_lock(box_app_log_lock);
    result = box_app_log_count;
    ecs_os_mutex_unlock(box_app_log_lock);

    return result;
}

int box_app_log_level(
    const char *name,
    int32_t *out)
{
    char *end = NULL;
    int result = 0;
    int32_t i;
    out[0] = INT32_MAX;
    if (!name || !name[0]) {
        goto done;
    }

    for (i = 0; box_app_log_levels[i].name; i ++) {
        if (!strcmp(name, box_app_log_levels[i].name)) {
            out[0] = box_app_log_levels[i].level;
            goto done;
        }
    }

    out[0] = (int32_t)strtol(name, &end, 10);
    if (end == name || end[0]) {
        result = -1;
    }

done:
    return result;
}

char* box_app_log_list(
    int32_t level,
    int32_t count)
{
    ecs_strbuf_t buf = ECS_STRBUF_INIT;
    int32_t i, first, matched = 0;
    ecs_os_mutex_lock(box_app_log_lock);
    first = box_app_log_count > BOX_APP_LOG_MAX ? box_app_log_count - BOX_APP_LOG_MAX : 0;
    for (i = box_app_log_count - 1; i >= first && matched < count; i --) {
        matched += box_app_log_ring[i % BOX_APP_LOG_MAX].level <= level;
    }

    for (i ++; i < box_app_log_count; i ++) {
        const box_app_log_entry_t *e = &box_app_log_ring[i % BOX_APP_LOG_MAX];
        if (e->level <= level) {
            ecs_strbuf_append(&buf, "%s%s: %s", ecs_strbuf_written(&buf) ? "\n" : "",
                box_app_log_level_name(e->level), e->msg);
        }
    }

    ecs_os_mutex_unlock(box_app_log_lock);

    return ecs_strbuf_get(&buf);
}
