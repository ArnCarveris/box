/**
 * @file text/text.h
 * @brief Fonts, glyph atlases and the laid out glyphs of the box.text sources and the renderer.
 *
 * Fonts load and glyph fields generate on the job system; the atlas pages are RGBA8 images the
 * render extract sends to the backend, and TextGlyphs holds the quads of a laid out Text.
 */

#ifndef BOX_TEXT_INTERNAL_H
#define BOX_TEXT_INTERNAL_H

#include <box.h>
#include "../jobs/jobs.h"

/** Atlas texels per em of a glyph field */
#define BOX_TEXT_EM (40)

/** Texels of distance the 0 to 1 of a field channel spans */
#define BOX_TEXT_RANGE (4.0f)

/** Texels a glyph field reaches beyond the outline of the glyph */
#define BOX_TEXT_PAD (3)

/** Ems a bold glyph advances further than the regular one */
#define BOX_TEXT_BOLD_ADVANCE (0.04f)

/** Part of the field a bold glyph lowers its threshold by: one texel of BOX_TEXT_EM per em of
 * outline grown on each side, 1 / BOX_TEXT_RANGE, within BOX_TEXT_PAD */
#define BOX_TEXT_BOLD_FIELD (1.0f / BOX_TEXT_RANGE)

/** Shear of an italic glyph: x moves by tan(12 degrees) per unit above the baseline */
#define BOX_TEXT_ITALIC_SHEAR (0.21255656f)

/** Style flag of a bold glyph */
#define BOX_TEXT_STYLE_BOLD (1u)

/** Style flag of an italic glyph */
#define BOX_TEXT_STYLE_ITALIC (2u)

/** Texels left empty between two glyphs of a page */
#define BOX_TEXT_SPACING (4)

/** Width and height of a new atlas page */
#define BOX_TEXT_PAGE_MIN (256)

/** Width and height a page grows to before the next glyph starts a new page */
#define BOX_TEXT_PAGE_MAX (1024)

/** Most passes box_text_atlas_place makes over the pages before a glyph is drawn as missing */
#define BOX_TEXT_PLACE_TRIES (8)

/** First backend texture handle of atlas pages, the handles below belong to box.texture */
#define BOX_TEXT_PAGE_FIRST (0x40000000u)

/** Atlas pages a constructed Font keeps */
#define BOX_TEXT_ATLAS_PAGES_DEFAULT (4)

/** Em size of a constructed Text, in logical pixels */
#define BOX_TEXT_SIZE_DEFAULT (16.0f)

/** Font file of box.text.DefaultFont */
#define BOX_TEXT_DEFAULT_FONT "etc/fonts/B612-Regular.ttf"

/** Font file of box.text.DefaultFontBold */
#define BOX_TEXT_DEFAULT_FONT_BOLD "etc/fonts/B612-Bold.ttf"

/** Font file of box.text.DefaultFontItalic */
#define BOX_TEXT_DEFAULT_FONT_ITALIC "etc/fonts/B612-Italic.ttf"

/** Font file of box.text.DefaultFontBoldItalic */
#define BOX_TEXT_DEFAULT_FONT_BOLD_ITALIC "etc/fonts/B612-BoldItalic.ttf"

/** Font file of box.text.MonoFont, monospaced */
#define BOX_TEXT_MONO_FONT "etc/fonts/B612Mono-Regular.ttf"

/** Font file of box.text.MonoFontBold */
#define BOX_TEXT_MONO_FONT_BOLD "etc/fonts/B612Mono-Bold.ttf"

/** Font file of box.text.MonoFontItalic */
#define BOX_TEXT_MONO_FONT_ITALIC "etc/fonts/B612Mono-Italic.ttf"

/** Font file of box.text.MonoFontBoldItalic */
#define BOX_TEXT_MONO_FONT_BOLD_ITALIC "etc/fonts/B612Mono-BoldItalic.ttf"

/** Seconds a headless frame waits at most for the font loads and glyph fields in flight */
#define BOX_TEXT_HEADLESS_WAIT (10.0)

/** A parsed font file, shared by the main thread and the jobs that read its outlines */
typedef struct box_text_face_t box_text_face_t;

/** Quad of one glyph of a laid out Text */
typedef struct box_text_glyph_t {
    float x;        /**< Center x in the local space of the entity, logical pixels */
    float y;        /**< Center y in the local space of the entity, logical pixels */
    float width;    /**< Width in logical pixels */
    float height;   /**< Height in logical pixels */
    float uv[4];    /**< Area of the page: u scale, v scale, u offset, v offset */
    float range;    /**< Distance range of the field in texture coordinates of the page */
    uint32_t page;  /**< Backend texture handle of the atlas page */
    int32_t offset; /**< Byte offset of the first byte of the character of the glyph */
    float shear;    /**< X the quad moves per unit above its center, 0 upright; x is the
                     *   center already moved by the shear about the baseline of its line */
    float weight;   /**< Part of the field the outline threshold falls by, 0 regular */
} box_text_glyph_t;

/** Caret before a character of a laid out Text, or after its last one */
typedef struct box_text_caret_t {
    int32_t offset;     /**< Byte offset of the character, the length for the last caret */
    int32_t line;       /**< Line of the caret */
    float x;            /**< X of the caret, on its line in a run, local in TextGlyphs */
} box_text_caret_t;

/** A line of a laid out Text */
typedef struct box_text_row_t {
    int32_t caret;      /**< Index of the first caret of the line */
    int32_t end;        /**< Byte offset after the line, without its newline */
} box_text_row_t;

/** Glyph quads and carets of a Text, written by the layout and read by the renderer */
typedef struct TextGlyphs {
    ecs_vec_t glyphs;   /**< box_text_glyph_t, in the order of the string */
    ecs_vec_t carets;   /**< box_text_caret_t, one per character and one after the last */
    ecs_vec_t rows;     /**< box_text_row_t, one per line */
    float box;          /**< Width box.layout gives the Text, 0 outside a layout */
    float natural[2];   /**< Width and height of the block wrapped at Text.width only */
    float longest;      /**< Width of the widest word, the narrowest the block wraps to */
    float top;          /**< Y of the top of the first line, local */
    float line_height;  /**< Logical pixels between two baselines */
    uint64_t key;       /**< box_text_key of the Text laid out last */
    uint64_t style;     /**< box_text_style_key of the TextSpans laid out last */
    bool ready;         /**< The carets and rows hold the last layout, its font loaded */
} TextGlyphs;

/** Component id of TextGlyphs */
extern ECS_COMPONENT_DECLARE(TextGlyphs);

/** An RGBA8 page of a glyph atlas: RGB the multi channel field, A the true distance */
typedef struct box_text_page_t {
    uint32_t handle;    /**< Backend texture handle */
    int32_t size;       /**< Width and height in texels */
    uint8_t *pixels;    /**< RGBA8 rows */
    int32_t pen_x;      /**< Column the next glyph of the shelf goes at */
    int32_t pen_y;      /**< Row of the shelf being filled */
    int32_t shelf;      /**< Height of the shelf being filled */
    int32_t sent;       /**< Size of the page the backend has, 0 before the first upload */
    uint32_t generation; /**< Bumped when the page is cleared for reuse, older fields are dropped */
    int64_t used;       /**< Frame a laid out glyph of the page was last looked up in */
    bool placed;        /**< The layout in progress uses the page, only set while an idle page
                         *   is searched */
    int32_t dirty[4];   /**< Area the backend does not have: left, top, right, bottom */
} box_text_page_t;

/** Where the field of a glyph is in the atlas of its font */
typedef struct box_text_atlas_glyph_t {
    int32_t page;   /**< Index of the page in the font, -1 for a glyph without outline */
    int32_t x;      /**< Column of the area on the page */
    int32_t y;      /**< Row of the area on the page */
    int32_t width;  /**< Columns of the area */
    int32_t height; /**< Rows of the area */
    int32_t left;   /**< Texels from the pen to the left edge of the area */
    int32_t top;    /**< Texels from the baseline down to the top edge of the area */
} box_text_atlas_glyph_t;

/** A font entity of the registry */
typedef struct box_text_font_t box_text_font_t;

/** Glyph quads of the TextGlyphs of a world per atlas page. The hooks of TextGlyphs own it, so it
 * outlives every TextGlyphs; the registry adds and removes the pages. */
typedef struct box_text_quads_t {
    ecs_map_t pages;    /**< Page handle to the number of glyph quads that show the page */
} box_text_quads_t;

/** A glyph of a string placed on its line, before the lines are aligned */
typedef struct box_text_placed_t {
    float x;                                /**< Pen x of the glyph on its line */
    int32_t line;                           /**< Line of the glyph */
    int32_t offset;                         /**< Byte offset of the character of the glyph */
    const box_text_atlas_glyph_t *glyph;    /**< Atlas area of the glyph, in the atlas of font */
    const box_text_font_t *font;            /**< Face of the glyph: the font or a variant */
    uint8_t style;                          /**< BOX_TEXT_STYLE_ flags synthesized on the face */
} box_text_placed_t;

/** A byte range of a string with a style, the styles of the spans over it added up */
typedef struct box_text_style_t {
    int32_t start;      /**< First byte of the range */
    int32_t end;        /**< Byte after the range */
    uint8_t flags;      /**< BOX_TEXT_STYLE_ flags, never 0 */
} box_text_style_t;

/** A font entity of the registry */
struct box_text_font_t {
    ecs_entity_t entity;    /**< The font entity */
    uint32_t epoch;         /**< Bumped when the atlas is dropped, older glyph fields are too */
    box_text_face_t *face;  /**< The loaded face, NULL before the first load succeeded */
    char *path;             /**< Font.path of the last load request */
    ecs_map_t glyphs;       /**< Glyph index to box_text_atlas_glyph_t* */
    ecs_vec_t pages;        /**< box_text_page_t*, the atlas of the face */
    bool requested;         /**< A Text uses the font, so the font loads */
    bool relayout;          /**< A page grew or the face loaded: the texts of the font lay out
                             *   again, and those of the fonts that name it in FontVariants */
    bool oversized;         /**< A glyph of the face did not fit a page, which was logged */
    bool malformed;         /**< A composite glyph of the face nests too deep, which was logged */
};

/** Main thread state of the fonts of a world */
typedef struct box_text_state_t {
    ecs_map_t fonts;            /**< Font entity to box_text_font_t* */
    ecs_vec_t released;         /**< uint32_t, page handles the backend should destroy */
    ecs_vec_t placed;           /**< Scratch of the layout: box_text_placed_t of a string */
    ecs_vec_t lines;            /**< Scratch of the layout: float width per line */
    ecs_vec_t carets;           /**< Scratch of the layout: box_text_caret_t of a string */
    ecs_vec_t rows;             /**< Scratch of the layout: box_text_row_t per line */
    ecs_vec_t texts;            /**< Scratch: entities to lay out again */
    ecs_vec_t styles;           /**< Scratch of the layout: box_text_style_t, sorted */
    ecs_vec_t edges;            /**< Scratch of the styles: box_text_style_t edges of spans */
    uint32_t next_page;         /**< Next page handle */
    box_job_group_t jobs;       /**< Job group of the font loads and glyph fields */
    ecs_query_t *query;         /**< Entities with a Text, disabled ones included */
    box_text_quads_t *quads;    /**< Glyph quads per page, owned by the hooks of TextGlyphs */
    bool trim;                  /**< A layout or a budget changed, idle pages may be released */
    ecs_entity_t default_font;  /**< box.text.DefaultFont, its variants named in FontVariants */
    bool relayout;              /**< A font was removed, every Text lays out again */
    int32_t watch;              /**< Kind of the fonts in the file watch */
} box_text_state_t;

/** Singleton that holds the font registry of a world */
typedef struct TextRegistry {
    box_text_state_t *state; /**< The registry */
} TextRegistry;

/** Component id of TextRegistry */
extern ECS_COMPONENT_DECLARE(TextRegistry);

/** Get the font registry of a world.
 *
 * @param world The world
 * @return The registry, NULL when box.text is not imported
 */
box_text_state_t* box_text_state_get(
    const ecs_world_t *world);

/** Get the font a Text uses, requesting its load when no Text used it before; also the
 * variant faces of FontVariants, once a glyph needs them.
 *
 * @param world The world
 * @param s The registry
 * @param font The font entity of the Text, an entity without Font for the default font
 * @return The font, its face NULL until it loaded
 */
box_text_font_t* box_text_font_of(
    ecs_world_t *world,
    box_text_state_t *s,
    ecs_entity_t font);

/** Get the atlas area of a glyph, placing it and submitting its field when it is new.
 *
 * @param world The world
 * @param s The registry
 * @param font The font, its face loaded
 * @param glyph The glyph index
 * @return The area
 */
const box_text_atlas_glyph_t* box_text_font_glyph(
    ecs_world_t *world,
    box_text_state_t *s,
    box_text_font_t *font,
    int32_t glyph);

/** Load the face of a font entity again, after its Font changed.
 *
 * @param world The world
 * @param s The registry
 * @param font The font
 */
void box_text_font_load(
    ecs_world_t *world,
    box_text_state_t *s,
    box_text_font_t *font);

/** Add a number to the glyph quad count of the page of each quad. Quads of a released page
 * count nowhere.
 *
 * @param quads The quad counts
 * @param glyphs The quads, box_text_glyph_t
 * @param delta 1 for quads that were added, -1 for quads that are dropped
 */
void box_text_quads_count(
    box_text_quads_t *quads,
    const ecs_vec_t *glyphs,
    int32_t delta);

/** Drop the atlas of a font: its glyphs and pages, releasing the page handles.
 *
 * @param s The registry
 * @param font The font
 */
void box_text_font_clear(
    box_text_state_t *s,
    box_text_font_t *font);

/** Release the atlas pages of every font beyond its Font.atlas_pages that no Text shows, least
 * recently used first.
 *
 * @param world The world
 * @param s The registry
 */
void box_text_atlas_trim(
    ecs_world_t *world,
    box_text_state_t *s);

/** Free a font and its atlas.
 *
 * @param s The registry
 * @param font The font
 */
void box_text_font_free(
    box_text_state_t *s,
    box_text_font_t *font);

/** Get the vertical metrics of a face in font units.
 *
 * @param face The face
 * @param ascent Receives the height above the baseline
 * @param descent Receives the depth below the baseline, negative
 * @param gap Receives the gap between two lines
 * @return Font units per em
 */
float box_text_face_metrics(
    const box_text_face_t *face,
    float *ascent,
    float *descent,
    float *gap);

/** Map a code point to the glyph index of a face.
 *
 * @param face The face
 * @param codepoint The code point
 * @return The glyph index, 0 for the missing glyph
 */
int32_t box_text_face_glyph(
    const box_text_face_t *face,
    int32_t codepoint);

/** Get the advance of a glyph in font units.
 *
 * @param face The face
 * @param glyph The glyph index
 * @return The advance
 */
float box_text_face_advance(
    const box_text_face_t *face,
    int32_t glyph);

/** Get the kerning between two glyphs in font units.
 *
 * @param face The face
 * @param left The glyph index on the left
 * @param right The glyph index on the right
 * @return The adjustment of the advance of the left glyph
 */
float box_text_face_kern(
    const box_text_face_t *face,
    int32_t left,
    int32_t right);

/** Get the key of what a Text lays out from: its string and the parameters of its layout.
 *
 * @param text The Text
 * @return The key, which changes when the string or a parameter does
 */
uint64_t box_text_key(
    const Text *text);

/** Get the key of the styles of the spans of a Text, which a layout depends on.
 *
 * A hash over the start, end, bold and italic of the spans with a style, clipped to the string;
 * colors and spans without a style do not change it.
 *
 * @param spans The spans, NULL for none
 * @param length Byte length of Text.value
 * @return The key, 0 when no span has a style
 */
uint64_t box_text_style_key(
    const TextSpans *spans,
    int32_t length);

/** A lookup of the color of the span a byte offset of a Text falls in, made once for the glyphs
 * of the Text. */
typedef struct box_text_span_lookup_t {
    const TextSpans *spans;    /**< The spans, NULL for none */
    int32_t length;            /**< Byte length of Text.value */
    bool ordered;              /**< Each span starts at or after the end of the one before it */
} box_text_span_lookup_t;

/** Make a lookup of the colors of the spans of a Text, which finds the span of an offset by
 * bisection when the spans are ordered, as those written from tokens are.
 *
 * @param lookup Receives the lookup
 * @param spans The spans of the Text, NULL for none
 * @param length Byte length of Text.value
 */
void box_text_span_lookup_init(
    box_text_span_lookup_t *lookup,
    const TextSpans *spans,
    int32_t length);

/** Get the color of the span a byte offset falls in, as box_text_span_color.
 *
 * @param lookup The lookup
 * @param offset Byte offset of the first byte of a glyph
 * @return The display encoded color, NULL when no span holds the offset
 */
const rgba* box_text_span_lookup(
    const box_text_span_lookup_t *lookup,
    int32_t offset);

/** Get the color of the span a byte offset of a Text falls in.
 *
 * The last span without keep_color whose range, clipped to the string, holds the offset wins.
 *
 * @param spans The spans of the Text, NULL for none
 * @param length Byte length of Text.value
 * @param offset Byte offset of the first byte of a glyph
 * @return The display encoded color, NULL when no span holds the offset
 */
const rgba* box_text_span_color(
    const TextSpans *spans,
    int32_t length,
    int32_t offset);

/** Lay out a Text into its TextGlyphs and TextBounds.
 *
 * @param world The world
 * @param s The registry
 * @param e The entity
 * @param text Its Text
 */
void box_text_layout(
    ecs_world_t *world,
    box_text_state_t *s,
    ecs_entity_t e,
    const Text *text);

/** Lay out a Text into its TextGlyphs and TextBounds with given spans, as box_text_layout.
 *
 * @param world The world
 * @param s The registry
 * @param e The entity
 * @param text Its Text
 * @param spans The spans whose styles it takes, NULL for none, not those of the entity
 */
void box_text_layout_spans(
    ecs_world_t *world,
    box_text_state_t *s,
    ecs_entity_t e,
    const Text *text,
    const TextSpans *spans);

/** Check whether a Text laid out from its current string, parameters and span styles.
 *
 * @param world The world
 * @param e The entity
 * @param text Its Text
 * @param glyphs Its TextGlyphs
 * @return Whether the layout is current
 */
bool box_text_current_layout(
    const ecs_world_t *world,
    ecs_entity_t e,
    const Text *text,
    const TextGlyphs *glyphs);

/** Get the sizes box.layout fits a text element to, the measure hook of the layout.
 *
 * A Text gives the size of its lines at Text.width and its widest word, an element with only
 * TextBounds gives that size.
 *
 * @param world The world
 * @param e The entity
 * @param size Receives the width and height of the lines at Text.width
 * @param least Receives the narrowest width the lines wrap to
 * @param wraps Receives whether the element is a Text that takes the width of the layout
 * @return False when the entity has no TextBounds
 */
bool box_text_measure(
    const ecs_world_t *world,
    ecs_entity_t e,
    float *size,
    float *least,
    bool *wraps);

/** Give a Text the width box.layout resolved, laying it out again on a change.
 *
 * Lines break at the width when it is narrower than the lines at Text.width, and align within
 * it. A width of 0 lays the Text out on its own again.
 *
 * @param world The world
 * @param e The entity, which has a Text
 * @param width The width
 * @return The height of the block
 */
float box_text_wrap_to(
    ecs_world_t *world,
    ecs_entity_t e,
    float width);

/** Set the default colors of TextSyntax and register the observers that write the TextSpans of
 * the entities with it.
 *
 * @param world The world
 */
void box_text_syntax_init(
    ecs_world_t *world);

/** Lay out every Text again whose font is one of the fonts that ask for it.
 *
 * @param world The world
 * @param s The registry
 * @param all Lay out every Text, whatever its font
 */
void box_text_relayout(
    ecs_world_t *world,
    box_text_state_t *s,
    bool all);

#endif
