/**
 * @file command/args.c
 * @brief Arguments and options of commands, which the commands of every module share.
 */

#include "command.h"
#include <math.h>
#include <stdlib.h>

const char* box_cmd_arg_str(
    int32_t argc,
    const ecs_value_t *argv,
    int32_t index)
{
    const char *result = argc > index ? *(const char**)argv[index].ptr : NULL;

    return result ? result : "";
}

int32_t box_cmd_arg_i32(
    int32_t argc,
    const ecs_value_t *argv,
    int32_t index,
    int32_t fallback)
{
    return argc > index ? *(const ecs_i32_t*)argv[index].ptr : fallback;
}

float box_cmd_arg_f32(
    int32_t argc,
    const ecs_value_t *argv,
    int32_t index,
    float fallback)
{
    return argc > index ? *(const ecs_f32_t*)argv[index].ptr : fallback;
}

double box_cmd_arg_f64(
    int32_t argc,
    const ecs_value_t *argv,
    int32_t index,
    double fallback)
{
    return argc > index ? *(const ecs_f64_t*)argv[index].ptr : fallback;
}

bool box_cmd_arg_bool(
    int32_t argc,
    const ecs_value_t *argv,
    int32_t index,
    bool fallback)
{
    return argc > index ? *(const ecs_bool_t*)argv[index].ptr : fallback;
}

ecs_entity_t box_cmd_arg_entity(
    int32_t argc,
    const ecs_value_t *argv,
    int32_t index,
    ecs_entity_t fallback)
{
    return argc > index ? *(const ecs_entity_t*)argv[index].ptr : fallback;
}

int32_t box_cmd_arg_list(
    int32_t argc,
    const ecs_value_t *argv,
    int32_t first,
    int32_t max,
    const char **out)
{
    int32_t i, count = 0;
    for (i = first; i < argc && count < max; i ++) {
        out[count ++] = box_cmd_arg_str(argc, argv, i);
    }

    return count;
}

void box_cmd_options_register(
    ecs_function_desc_t *desc,
    int32_t first,
    int32_t count,
    const char *brief)
{
    int32_t i;
    for (i = first; i < first + count; i ++) {
        desc->params[i] = (ecs_script_parameter_t){
            .name = "options", .type = ecs_id(ecs_string_t), .optional = true, .brief = brief };
    }
}

box_cmd_option_t box_cmd_option_number(
    const char *arg,
    const char *key,
    double min,
    double max,
    double *out)
{
    int32_t len = ecs_os_strlen(key);
    const char *text;
    char *end = NULL;
    double value;
    box_cmd_option_t result = BoxCmdOptionOther;
    if (ecs_os_strncmp(arg, key, len) || arg[len] != '=') {
        goto done;
    }

    text = &arg[len + 1];
    value = strtod(text, &end);
    if (end == text || end[0] || !isfinite(value) || value < min || value > max) {
        if (isinf(max)) {
            ecs_err("invalid %s '%s', expected a number of %g or more", key, text, min);
        } else {
            ecs_err("invalid %s '%s', expected %g to %g", key, text, min, max);
        }

        result = BoxCmdOptionInvalid;
        goto done;
    }

    *out = value;
    result = BoxCmdOptionMatched;
done:
    return result;
}

box_cmd_option_t box_cmd_option_int(
    const char *arg,
    const char *key,
    int32_t min,
    int32_t max,
    int32_t *out)
{
    int32_t len = ecs_os_strlen(key);
    const char *text;
    char *end = NULL;
    long value;
    box_cmd_option_t result = BoxCmdOptionOther;
    if (ecs_os_strncmp(arg, key, len) || arg[len] != '=') {
        goto done;
    }

    text = &arg[len + 1];
    value = strtol(text, &end, 10);
    if (end == text || end[0] || value < min || value > max) {
        ecs_err("invalid %s '%s', expected %d to %d", key, text, min, max);
        result = BoxCmdOptionInvalid;
        goto done;
    }

    *out = (int32_t)value;
    result = BoxCmdOptionMatched;
done:
    return result;
}

int box_cmd_option_bars(
    const char *text,
    int32_t *first,
    int32_t *last)
{
    const char *ptr = text;
    char *end = NULL;
    long a = strtol(ptr, &end, 10), b = a;
    int result = -1;
    if (end == ptr) {
        goto error;
    }

    if (end[0] == '.' && end[1] == '.') {
        ptr = end + 2;
        b = strtol(ptr, &end, 10);
        if (end == ptr) {
            goto error;
        }
    }

    if (end[0] || a < 1 || b < a || b > BOX_CMD_BARS_MAX) {
        goto error;
    }

    *first = (int32_t)a;
    *last = (int32_t)b;
    result = 0;
    goto done;
error:
    ecs_err("invalid bars '%s', expected a..b with 1 <= a <= b <= %d", text, BOX_CMD_BARS_MAX);
done:
    return result;
}
