/**
 * @file box/std.h
 * @brief The script library of box: string methods, reflection and file functions for scripts.
 *
 * Module box.std. The methods are on the string type (name.lower(), path.ends_with(".flecs")),
 * the functions in the scopes box.std.str, box.std.reflect, box.std.fs and box.std.color.
 */

#ifndef BOX_STD_H
#define BOX_STD_H

#include "types.h"

#ifdef BOX_STD_IMPL
#define ECS_META_IMPL IMPL
#else
#define ECS_META_IMPL EXTERN
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** An entry of a folder, what fs.list returns */
ECS_STRUCT(StdFile, {
    char *name;     /**< Name of the entry in its folder */
    char *path;     /**< The folder that was listed and the name, joined by a slash */
    bool dir;       /**< The entry is a folder */
    int64_t size;   /**< Bytes of a file, 0 for a folder */
});

/** A member of a struct type, what reflect.members returns */
ECS_STRUCT(StdField, {
    char *name;         /**< Name of the member */
    ecs_entity_t type;  /**< Type of the member, the element type of an inline array */
    char *kind;         /**< Kind of the type, as reflect.kind returns it */
    int32_t count;      /**< Elements of an inline array, 0 for a single value */
    bool ranged;        /**< The member has a value range */
    double min;         /**< Smallest value of the range */
    double max;         /**< Largest value of the range */
});

/** A color as hue, saturation and value, each from 0 to 1, what color.hsv returns */
ECS_STRUCT(StdHsv, {
    float h;    /**< Hue, 0 and 1 are red */
    float s;    /**< Saturation */
    float v;    /**< Value */
});

/** A color as hue, saturation and lightness, each from 0 to 1, what color.hsl returns */
ECS_STRUCT(StdHsl, {
    float h;    /**< Hue, 0 and 1 are red */
    float s;    /**< Saturation */
    float l;    /**< Lightness */
});

/** Get the hue, saturation and value of a color. A gray has hue and saturation 0.
 *
 * @param c The color, its alpha is ignored
 * @return The hue, saturation and value
 */
StdHsv box_std_hsv(
    rgba c);

/** Get the hue, saturation and lightness of a color. A gray has hue and saturation 0.
 *
 * @param c The color, its alpha is ignored
 * @return The hue, saturation and lightness
 */
StdHsl box_std_hsl(
    rgba c);

/** Get the color of a hue, saturation and value, rounded to bytes. Converting the color back
 * gives the bytes it was made from.
 *
 * @param c The hue, saturation and value; a hue outside 0 to 1 wraps
 * @param a The alpha of the color
 * @return The color
 */
rgba box_std_from_hsv(
    StdHsv c,
    uint8_t a);

/** Get the color of a hue, saturation and lightness, rounded to bytes.
 *
 * @param c The hue, saturation and lightness; a hue outside 0 to 1 wraps
 * @param a The alpha of the color
 * @return The color
 */
rgba box_std_from_hsl(
    StdHsl c,
    uint8_t a);

/** Get the hue, saturation and lightness of a hue, saturation and value, without rounding.
 *
 * @param c The hue, saturation and value
 * @return The hue, saturation and lightness, saturation 0 for black and white
 */
StdHsl box_std_hsv_hsl(
    StdHsv c);

/** Get the hue, saturation and value of a hue, saturation and lightness, without rounding.
 *
 * @param c The hue, saturation and lightness
 * @return The hue, saturation and value, saturation 0 for black
 */
StdHsv box_std_hsl_hsv(
    StdHsl c);

/** Write a color as hexadecimal text: #RRGGBB, or #RRGGBBAA with its alpha.
 *
 * @param c The color
 * @param alpha Whether the alpha is written
 * @param out Receives the text, 10 bytes
 */
void box_std_hex(
    rgba c,
    bool alpha,
    char *out);

/** Parse a hexadecimal color: #RGB, #RGBA, #RRGGBB or #RRGGBBAA, the # optional and white space
 * around it ignored.
 *
 * @param text The text
 * @param fallback The color for text that is not a color, and the alpha of a color without one
 * @return The color
 */
rgba box_std_parse_hex(
    const char *text,
    rgba fallback);

/** Register the box.std module.
 *
 * @param world The world
 */
void BoxStdImport(
    ecs_world_t *world);

#ifdef __cplusplus
}
#endif

#undef ECS_META_IMPL

#endif
