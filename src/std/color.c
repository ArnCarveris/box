/**
 * @file std/color.c
 * @brief The color functions of box.std.color: hue, saturation, value and lightness of a color
 * and its hexadecimal text.
 */

#include "std.h"
#include <ctype.h>
#include <math.h>
#include <string.h>

/** Round a number from 0 to 1 to a byte.
 *
 * @param x The number
 * @return The byte
 */
static uint8_t box_std_byte(
    float x)
{
    float v = roundf(x * 255.0f);

    return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
}

StdHsv box_std_hsv(
    rgba c)
{
    float r = c.r / 255.0f, g = c.g / 255.0f, b = c.b / 255.0f;
    float hi = fmaxf(fmaxf(r, g), b), lo = fminf(fminf(r, g), b), d = hi - lo, h = 0;
    if (d > 0) {
        h = hi == r ? (g - b) / d : hi == g ? (b - r) / d + 2 : (r - g) / d + 4;
    }

    return (StdHsv){ h < 0 ? h / 6 + 1 : h / 6, hi > 0 ? d / hi : 0, hi };
}

rgba box_std_from_hsv(
    StdHsv c,
    uint8_t a)
{
    float h6 = (c.h - floorf(c.h)) * 6, k = floorf(h6), f = h6 - k;
    float p = c.v * (1 - c.s), q = c.v * (1 - f * c.s), t = c.v * (1 - (1 - f) * c.s);
    float rgb[6][3] = {
        { c.v, t, p }, { q, c.v, p }, { p, c.v, t }, { p, q, c.v }, { t, p, c.v }, { c.v, p, q }
    };
    int32_t i = k < 0 ? 0 : k > 5 ? 5 : (int32_t)k;

    return (rgba){ box_std_byte(rgb[i][0]), box_std_byte(rgb[i][1]), box_std_byte(rgb[i][2]),
        a };
}

StdHsl box_std_hsv_hsl(
    StdHsv c)
{
    float l = c.v * (1 - c.s / 2), m = fminf(l, 1 - l);

    return (StdHsl){ c.h, m > 0 ? (c.v - l) / m : 0, l };
}

StdHsv box_std_hsl_hsv(
    StdHsl c)
{
    float v = c.l + c.s * fminf(c.l, 1 - c.l);

    return (StdHsv){ c.h, v > 0 ? 2 * (1 - c.l / v) : 0, v };
}

StdHsl box_std_hsl(
    rgba c)
{
    return box_std_hsv_hsl(box_std_hsv(c));
}

rgba box_std_from_hsl(
    StdHsl c,
    uint8_t a)
{
    return box_std_from_hsv(box_std_hsl_hsv(c), a);
}

void box_std_hex(
    rgba c,
    bool alpha,
    char *out)
{
    if (alpha) {
        ecs_os_snprintf(out, 10, "#%02X%02X%02X%02X", c.r, c.g, c.b, c.a);
    } else {
        ecs_os_snprintf(out, 10, "#%02X%02X%02X", c.r, c.g, c.b);
    }
}

/** Get the value of a hexadecimal digit.
 *
 * @param ch The character
 * @return The value, -1 for a character that is not a digit
 */
static int32_t box_std_hex_digit(
    char ch)
{
    return isdigit((unsigned char)ch) ? ch - '0' :
        isxdigit((unsigned char)ch) ? tolower((unsigned char)ch) - 'a' + 10 : -1;
}

rgba box_std_parse_hex(
    const char *text,
    rgba fallback)
{
    int32_t v[8], i, len;
    uint8_t out[4] = { 0, 0, 0, fallback.a };
    bool valid;
    while (isspace((unsigned char)text[0])) {
        text ++;
    }

    text += text[0] == '#';
    len = (int32_t)strlen(text);
    while (len && isspace((unsigned char)text[len - 1])) {
        len --;
    }

    valid = len == 3 || len == 4 || len == 6 || len == 8;
    for (i = 0; valid && i < len; i ++) {
        v[i] = box_std_hex_digit(text[i]);
        valid = v[i] >= 0;
    }

    for (i = 0; valid && i < (len < 6 ? len : len / 2); i ++) {
        out[i] = (uint8_t)(len < 6 ? v[i] * 17 : v[i * 2] * 16 + v[i * 2 + 1]);
    }

    return valid ? (rgba){ out[0], out[1], out[2], out[3] } : fallback;
}

/** The color.hsv function: the hue, saturation and value of a color.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The color
 * @param result Receives the hue, saturation and value
 */
static void box_std_color_hsv(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)ctx;
    (void)argc;
    *(StdHsv*)result->ptr = box_std_hsv(*(rgba*)argv[0].ptr);
}

/** The color.hsl function: the hue, saturation and lightness of a color.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The color
 * @param result Receives the hue, saturation and lightness
 */
static void box_std_color_hsl(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)ctx;
    (void)argc;
    *(StdHsl*)result->ptr = box_std_hsl(*(rgba*)argv[0].ptr);
}

/** The color.from_hsv function: the opaque color of a hue, saturation and value.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The hue, saturation and value
 * @param result Receives the color
 */
static void box_std_color_from_hsv(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)ctx;
    (void)argc;
    *(rgba*)result->ptr = box_std_from_hsv(*(StdHsv*)argv[0].ptr, 255);
}

/** The color.from_hsl function: the opaque color of a hue, saturation and lightness.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The hue, saturation and lightness
 * @param result Receives the color
 */
static void box_std_color_from_hsl(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)ctx;
    (void)argc;
    *(rgba*)result->ptr = box_std_from_hsl(*(StdHsl*)argv[0].ptr, 255);
}

/** The color.hsv_hsl function: the hue, saturation and lightness of a hue, saturation and value.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The hue, saturation and value
 * @param result Receives the hue, saturation and lightness
 */
static void box_std_color_hsv_hsl(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)ctx;
    (void)argc;
    *(StdHsl*)result->ptr = box_std_hsv_hsl(*(StdHsv*)argv[0].ptr);
}

/** The color.hsl_hsv function: the hue, saturation and value of a hue, saturation and lightness.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The hue, saturation and lightness
 * @param result Receives the hue, saturation and value
 */
static void box_std_color_hsl_hsv(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)ctx;
    (void)argc;
    *(StdHsv*)result->ptr = box_std_hsl_hsv(*(StdHsl*)argv[0].ptr);
}

/** The color.hex function: the hexadecimal text of a color, with or without its alpha.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The color and whether the alpha is written
 * @param result Receives the text
 */
static void box_std_color_hex(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    char text[10];
    (void)ctx;
    (void)argc;
    box_std_hex(*(rgba*)argv[0].ptr, *(bool*)argv[1].ptr, text);
    *(char**)result->ptr = ecs_os_strdup(text);
}

/** The color.parse function: the color of a hexadecimal text, the fallback when it is not one.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The text and the fallback
 * @param result Receives the color
 */
static void box_std_color_parse(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)ctx;
    (void)argc;
    *(rgba*)result->ptr = box_std_parse_hex(box_std_arg_str(argv, 0), *(rgba*)argv[1].ptr);
}

void box_std_color_init(
    ecs_world_t *world)
{
    ecs_entity_t rgba_t = ecs_id(rgba), hsv_t = ecs_id(StdHsv), hsl_t = ecs_id(StdHsl);
    ecs_entity_t scope = ecs_entity(world, { .name = "color" });
    ecs_function(world, {
        .name = "hsv", .parent = scope, .return_type = hsv_t,
        .params = {{ .name = "color", .type = rgba_t }},
        .callback = box_std_color_hsv
    });
    ecs_function(world, {
        .name = "hsl", .parent = scope, .return_type = hsl_t,
        .params = {{ .name = "color", .type = rgba_t }},
        .callback = box_std_color_hsl
    });
    ecs_function(world, {
        .name = "from_hsv", .parent = scope, .return_type = rgba_t,
        .params = {{ .name = "hsv", .type = hsv_t }},
        .callback = box_std_color_from_hsv
    });
    ecs_function(world, {
        .name = "from_hsl", .parent = scope, .return_type = rgba_t,
        .params = {{ .name = "hsl", .type = hsl_t }},
        .callback = box_std_color_from_hsl
    });
    ecs_function(world, {
        .name = "hsv_hsl", .parent = scope, .return_type = hsl_t,
        .params = {{ .name = "hsv", .type = hsv_t }},
        .callback = box_std_color_hsv_hsl
    });
    ecs_function(world, {
        .name = "hsl_hsv", .parent = scope, .return_type = hsv_t,
        .params = {{ .name = "hsl", .type = hsl_t }},
        .callback = box_std_color_hsl_hsv
    });
    ecs_function(world, {
        .name = "hex", .parent = scope, .return_type = ecs_id(ecs_string_t),
        .params = {
            { .name = "color", .type = rgba_t }, { .name = "alpha", .type = ecs_id(ecs_bool_t) }
        },
        .callback = box_std_color_hex
    });
    ecs_function(world, {
        .name = "parse", .parent = scope, .return_type = rgba_t,
        .params = {
            { .name = "text", .type = ecs_id(ecs_string_t) }, { .name = "fallback", .type = rgba_t }
        },
        .callback = box_std_color_parse
    });
}
