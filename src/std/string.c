/**
 * @file std/string.c
 * @brief The string methods of box.std and the functions of box.std.str.
 */

#include "std.h"
#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

/** Most decimals str.number writes */
#define BOX_STD_DECIMALS_MAX (9)

/** The string methods, the context of their callback */
typedef enum box_std_str_op_t {
    BoxStdStrLen,           /**< len() */
    BoxStdStrLower,         /**< lower() */
    BoxStdStrUpper,         /**< upper() */
    BoxStdStrTrim,          /**< trim() */
    BoxStdStrContains,      /**< contains(text) */
    BoxStdStrFind,          /**< find(text) */
    BoxStdStrRfind,         /**< rfind(text) */
    BoxStdStrStartsWith,    /**< starts_with(text) */
    BoxStdStrEndsWith,      /**< ends_with(text) */
    BoxStdStrSub,           /**< sub(from, to) */
    BoxStdStrReplace,       /**< replace(text, with) */
    BoxStdStrSplit,         /**< split(separator) */
    BoxStdStrNumber,        /**< to_number() */
    BoxStdStrIsNumber       /**< is_number() */
} box_std_str_op_t;

/** Find the last occurrence of a string in a string.
 *
 * @param str The string
 * @param text What to find
 * @return Byte offset of the occurrence, -1 for none
 */
static int32_t box_std_rfind(
    const char *str,
    const char *text)
{
    int32_t result = -1;
    const char *at = strstr(str, text);
    while (at) {
        result = (int32_t)(at - str);
        at = at[0] ? strstr(at + 1, text) : NULL;
    }

    return result;
}

/** Copy a string in lower or upper case.
 *
 * @param str The string
 * @param upper Whether the copy is in upper case
 * @return The copy
 */
static char* box_std_map(
    const char *str,
    bool upper)
{
    char *result = ecs_os_strdup(str);
    char *at;
    for (at = result; at[0]; at ++) {
        at[0] = (char)(upper ? toupper((unsigned char)at[0]) : tolower((unsigned char)at[0]));
    }

    return result;
}

/** Copy a string without the white space at its ends.
 *
 * @param str The string
 * @return The copy
 */
static char* box_std_trim(
    const char *str)
{
    size_t len;
    char *result;
    while (str[0] && isspace((unsigned char)str[0])) {
        str ++;
    }

    len = strlen(str);
    while (len && isspace((unsigned char)str[len - 1])) {
        len --;
    }

    result = ecs_os_malloc((ecs_size_t)len + 1);
    memcpy(result, str, len);
    result[len] = '\0';

    return result;
}

/** Copy the bytes of a string from an offset up to another.
 *
 * @param str The string
 * @param from First byte, clamped to the string
 * @param to Byte after the last, the end of the string when negative or past it
 * @return The copy
 */
static char* box_std_sub(
    const char *str,
    int32_t from,
    int32_t to)
{
    int32_t len = (int32_t)strlen(str);
    char *result;
    from = from < 0 ? 0 : from > len ? len : from;
    to = to < 0 || to > len ? len : to < from ? from : to;
    result = ecs_os_malloc(to - from + 1);
    memcpy(result, str + from, (size_t)(to - from));
    result[to - from] = '\0';

    return result;
}

/** Copy a string with every occurrence of a text replaced.
 *
 * @param str The string
 * @param text What to replace, nothing is replaced when empty
 * @param with What replaces it
 * @return The copy
 */
static char* box_std_replace(
    const char *str,
    const char *text,
    const char *with)
{
    ecs_strbuf_t buf = ECS_STRBUF_INIT;
    size_t len = strlen(text);
    const char *at = len ? strstr(str, text) : NULL;
    char *result;
    while (at) {
        ecs_strbuf_appendstrn(&buf, str, (int32_t)(at - str));
        ecs_strbuf_appendstr(&buf, with);
        str = at + len;
        at = strstr(str, text);
    }

    ecs_strbuf_appendstr(&buf, str);
    result = ecs_strbuf_get(&buf);

    return result ? result : ecs_os_strdup("");
}

/** Split a string at a separator into a vector of strings.
 *
 * @param str The string
 * @param sep The separator, the string is one part when empty
 * @param parts An initialized vector of strings that receives the parts
 */
static void box_std_split(
    const char *str,
    const char *sep,
    ecs_vec_t *parts)
{
    size_t len = strlen(sep);
    const char *at = len ? strstr(str, sep) : NULL;
    while (at) {
        *ecs_vec_append_t(NULL, parts, char*) = box_std_sub(str, 0, (int32_t)(at - str));
        str = at + len;
        at = strstr(str, sep);
    }

    *ecs_vec_append_t(NULL, parts, char*) = ecs_os_strdup(str);
}

/** Parse a string as a number.
 *
 * @param str The string
 * @param value Receives the number, 0 when the string is not a number
 * @return Whether the whole string, without white space at its ends, is a finite number
 */
static bool box_std_number(
    const char *str,
    double *value)
{
    char *end = NULL;
    double v = strtod(str, &end);
    bool result = end != str && isfinite(v);
    while (result && end[0]) {
        result = isspace((unsigned char)end[0]) != 0;
        end ++;
    }

    value[0] = result ? v : 0;

    return result;
}

/** A string method: the operation is the context of the function.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The string and the arguments of the method
 * @param result Receives the result
 */
static void box_std_str_method(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    box_std_str_op_t op = (box_std_str_op_t)(intptr_t)ctx->ctx;
    const char *str = box_std_arg_str(argv, 0);
    const char *arg = argc > 0 && op != BoxStdStrSub ? box_std_arg_str(argv, 1) : "";
    size_t len = strlen(str), arg_len = strlen(arg);
    const char *at;
    if (op == BoxStdStrLen) {
        *(int32_t*)result->ptr = (int32_t)len;
    } else if (op == BoxStdStrLower) {
        *(char**)result->ptr = box_std_map(str, false);
    } else if (op == BoxStdStrUpper) {
        *(char**)result->ptr = box_std_map(str, true);
    } else if (op == BoxStdStrTrim) {
        *(char**)result->ptr = box_std_trim(str);
    } else if (op == BoxStdStrContains) {
        *(bool*)result->ptr = strstr(str, arg) != NULL;
    } else if (op == BoxStdStrFind) {
        at = strstr(str, arg);
        *(int32_t*)result->ptr = at ? (int32_t)(at - str) : -1;
    } else if (op == BoxStdStrRfind) {
        *(int32_t*)result->ptr = box_std_rfind(str, arg);
    } else if (op == BoxStdStrStartsWith) {
        *(bool*)result->ptr = !strncmp(str, arg, arg_len);
    } else if (op == BoxStdStrEndsWith) {
        *(bool*)result->ptr = len >= arg_len && !strcmp(str + len - arg_len, arg);
    } else if (op == BoxStdStrSub) {
        *(char**)result->ptr = box_std_sub(str, *(int32_t*)argv[1].ptr, *(int32_t*)argv[2].ptr);
    } else if (op == BoxStdStrReplace) {
        *(char**)result->ptr = box_std_replace(str, arg, box_std_arg_str(argv, 2));
    } else if (op == BoxStdStrSplit) {
        box_std_split(str, arg, result->ptr);
    } else if (op == BoxStdStrNumber) {
        box_std_number(str, result->ptr);
    } else {
        double value;
        *(bool*)result->ptr = box_std_number(str, &value);
    }
}

/** The str.join function: join the strings of a vector with a separator between them.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The vector and the separator
 * @param result Receives the string
 */
static void box_std_str_join(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    const ecs_vec_t *parts = argv[0].ptr;
    char **list = ecs_vec_first(parts);
    const char *sep = box_std_arg_str(argv, 1);
    ecs_strbuf_t buf = ECS_STRBUF_INIT;
    int32_t i, count = ecs_vec_count(parts);
    char *joined;
    (void)ctx;
    (void)argc;
    for (i = 0; i < count; i ++) {
        if (i) {
            ecs_strbuf_appendstr(&buf, sep);
        }

        ecs_strbuf_appendstr(&buf, list[i] ? list[i] : "");
    }

    joined = ecs_strbuf_get(&buf);
    *(char**)result->ptr = joined ? joined : ecs_os_strdup("");
}

/** The str.quote function: a string as a script writes it, in double quotes with the quotes,
 * backslashes, braces, dollar signs and line ends in it escaped.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The string
 * @param result Receives the literal
 */
static void box_std_str_quote(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    const char *text = box_std_arg_str(argv, 0);
    ecs_strbuf_t buf = ECS_STRBUF_INIT;
    (void)ctx;
    (void)argc;
    ecs_strbuf_appendch(&buf, '"');
    for (; text[0]; text ++) {
        if (text[0] == '\n') {
            ecs_strbuf_appendlit(&buf, "\\n");
        } else {
            if (text[0] == '"' || text[0] == '\\' || text[0] == '{' || text[0] == '$') {
                ecs_strbuf_appendch(&buf, '\\');
            }

            ecs_strbuf_appendch(&buf, text[0]);
        }
    }

    ecs_strbuf_appendch(&buf, '"');
    *(char**)result->ptr = ecs_strbuf_get(&buf);
}

/** The str.number function: write a number with at most a number of decimals and without the
 * zeros at its end, so 1.5 reads 1.5 and 2 reads 2.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The number and the decimals
 * @param result Receives the string
 */
static void box_std_str_number(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    double value = *(double*)argv[0].ptr;
    int32_t decimals = *(int32_t*)argv[1].ptr;
    char *text, *dot, *end;
    (void)ctx;
    (void)argc;
    decimals = decimals < 0 ? 0 : decimals > BOX_STD_DECIMALS_MAX ? BOX_STD_DECIMALS_MAX : decimals;
    text = flecs_asprintf("%.*f", decimals, isfinite(value) ? value : 0);
    dot = strchr(text, '.');
    end = text + strlen(text);
    while (dot && end > dot && (end[-1] == '0' || end[-1] == '.')) {
        end --;
        if (end[0] == '.') {
            dot = NULL;
        }

        end[0] = '\0';
    }

    if (!strcmp(text, "-0")) {
        text[0] = '0';
        text[1] = '\0';
    }

    *(char**)result->ptr = text;
}

void box_std_string_init(
    ecs_world_t *world)
{
    ecs_entity_t string_t = ecs_id(ecs_string_t), i32_t = ecs_id(ecs_i32_t);
    ecs_entity_t bool_t = ecs_id(ecs_bool_t);
    ecs_entity_t strings_t = flecs_script_vector_type(world, string_t);
    ecs_entity_t scope = ecs_entity(world, { .name = "str" });
    ecs_function_desc_t methods[] = {
        { .name = "len", .return_type = i32_t },
        { .name = "lower", .return_type = string_t },
        { .name = "upper", .return_type = string_t },
        { .name = "trim", .return_type = string_t },
        { .name = "contains", .return_type = bool_t,
          .params = {{ .name = "text", .type = string_t }} },
        { .name = "find", .return_type = i32_t,
          .params = {{ .name = "text", .type = string_t }} },
        { .name = "rfind", .return_type = i32_t,
          .params = {{ .name = "text", .type = string_t }} },
        { .name = "starts_with", .return_type = bool_t,
          .params = {{ .name = "text", .type = string_t }} },
        { .name = "ends_with", .return_type = bool_t,
          .params = {{ .name = "text", .type = string_t }} },
        { .name = "sub", .return_type = string_t,
          .params = {{ .name = "from", .type = i32_t }, { .name = "to", .type = i32_t }} },
        { .name = "replace", .return_type = string_t,
          .params = {{ .name = "text", .type = string_t }, { .name = "with", .type = string_t }} },
        { .name = "split", .return_type = strings_t,
          .params = {{ .name = "separator", .type = string_t }} },
        { .name = "to_number", .return_type = ecs_id(ecs_f64_t) },
        { .name = "is_number", .return_type = bool_t }
    };
    int32_t i, count = (int32_t)(sizeof(methods) / sizeof(methods[0]));
    for (i = 0; i < count; i ++) {
        methods[i].parent = string_t;
        methods[i].callback = box_std_str_method;
        methods[i].ctx = (void*)(intptr_t)i;
        ecs_method_init(world, &methods[i]);
    }

    ecs_function(world, {
        .name = "join",
        .parent = scope,
        .return_type = string_t,
        .params = {
            { .name = "parts", .type = strings_t }, { .name = "separator", .type = string_t }
        },
        .callback = box_std_str_join
    });
    ecs_function(world, {
        .name = "number",
        .parent = scope,
        .return_type = string_t,
        .params = {
            { .name = "value", .type = ecs_id(ecs_f64_t) },
            { .name = "decimals", .type = i32_t }
        },
        .callback = box_std_str_number
    });
    ecs_function(world, {
        .name = "quote",
        .parent = scope,
        .return_type = string_t,
        .params = {{ .name = "text", .type = string_t }},
        .callback = box_std_str_quote
    });
}
