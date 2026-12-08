/**
 * @file text/syntax.c
 * @brief TextSyntax: the TextSpans of a Text written from the flecs script tokens of its value,
 * colored by token kind.
 */

#include "text.h"
#include <string.h>

/** Get the color of a token kind.
 *
 * @param syntax The colors
 * @param kind The token kind
 * @return The color, alpha 0 to keep the color of the entity
 */
static rgba box_text_syntax_color(
    const TextSyntax *syntax,
    ecs_script_token_kind_t kind)
{
    rgba result = {0};
    switch (kind) {
    case EcsScriptTokenComment: result = syntax->comment; break;
    case EcsScriptTokenKeyword: result = syntax->keyword; break;
    case EcsScriptTokenIdentifier: result = syntax->identifier; break;
    case EcsScriptTokenType: result = syntax->type; break;
    case EcsScriptTokenVariable: result = syntax->variable; break;
    case EcsScriptTokenConstant: result = syntax->constant; break;
    case EcsScriptTokenString: result = syntax->string; break;
    case EcsScriptTokenNumber: result = syntax->number; break;
    case EcsScriptTokenOperator: result = syntax->operators; break;
    case EcsScriptTokenPunctuation: result = syntax->punctuation; break;
    case EcsScriptTokenAnnotation: result = syntax->annotation; break;
    default: break;
    }

    return result;
}

/** Write the TextSpans of an entity from the tokens of its Text, unless they are the same.
 *
 * @param world The world
 * @param e The entity
 * @param text Its Text
 * @param syntax Its TextSyntax
 * @param tokens Scratch vector of ecs_script_token_t
 */
static void box_text_syntax_write(
    ecs_world_t *world,
    ecs_entity_t e,
    const Text *text,
    const TextSyntax *syntax,
    ecs_vec_t *tokens)
{
    TextSpans spans = {0};
    const TextSpans *cur = ecs_get(world, e, TextSpans);
    int32_t i, count;
    ecs_vec_clear(tokens);
    count = ecs_script_tokenize(text->value, tokens);
    ecs_vec_init_t(NULL, &spans.spans, TextSpan, count);
    for (i = 0; i < count; i ++) {
        const ecs_script_token_t *t = ecs_vec_get_t(tokens, ecs_script_token_t, i);
        rgba color = box_text_syntax_color(syntax, t->kind);
        if (color.a) {
            *ecs_vec_append_t(NULL, &spans.spans, TextSpan) = (TextSpan){
                .start = t->start, .end = t->end, .color = color };
        }
    }

    count = ecs_vec_count(&spans.spans);
    if (!cur || ecs_vec_count(&cur->spans) != count || memcmp(ecs_vec_first(&cur->spans),
        ecs_vec_first(&spans.spans), (size_t)count * sizeof(TextSpan)))
    {
        ecs_set_ptr(world, e, TextSpans, &spans);
    }

    ecs_vec_fini_t(NULL, &spans.spans, TextSpan);
}

/** Queue the entities whose Text or TextSyntax was set, or whose TextSyntax was removed.
 *
 * @param it Iterator of the observer, its ctx the queue, an ecs_map_t of entities
 */
static void BoxTextSyntaxOnChange(
    ecs_iter_t *it)
{
    ecs_map_t *queue = it->ctx;
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        ecs_map_ensure(queue, it->entities[i]);
    }
}

/** Write the TextSpans of the queued entities from their Text and TextSyntax, and remove the
 * TextSpans of the queued entities that lost their TextSyntax.
 *
 * @param it Iterator of the system, its ctx the queue
 */
static void BoxTextSyntaxWrite(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    ecs_map_t *queue = it->ctx;
    ecs_vec_t tokens;
    ecs_map_iter_t mit;
    if (ecs_map_count(queue)) {
        ecs_vec_init_t(NULL, &tokens, ecs_script_token_t, 0);
        mit = ecs_map_iter(queue);
        while (ecs_map_next(&mit)) {
            ecs_entity_t e = ecs_map_key(&mit);
            const Text *text = ecs_is_alive(world, e) ? ecs_get(world, e, Text) : NULL;
            const TextSyntax *syntax = text ? ecs_get(world, e, TextSyntax) : NULL;
            if (syntax) {
                box_text_syntax_write(world, e, text, syntax, &tokens);
            } else if (text && ecs_has(world, e, TextSpans)) {
                ecs_remove(world, e, TextSpans);
            }
        }

        ecs_map_clear(queue);
        ecs_vec_fini_t(NULL, &tokens, ecs_script_token_t);
    }
}

/** Free the queue of TextSyntax.
 *
 * @param ctx The queue
 */
static void box_text_syntax_queue_free(
    void *ctx)
{
    ecs_map_t *queue = ctx;
    ecs_map_fini(queue);
    ecs_os_free(queue);
}

void box_text_syntax_init(
    ecs_world_t *world)
{
    ecs_map_t *queue = ecs_os_calloc_t(ecs_map_t);
    ecs_map_init(queue, NULL);
    box_types_default(world, TextSyntax, {
        .comment = {106, 153, 85, 255},
        .keyword = {197, 134, 192, 255},
        .type = {78, 201, 176, 255},
        .variable = {156, 220, 254, 255},
        .constant = {86, 156, 214, 255},
        .string = {206, 145, 120, 255},
        .number = {181, 206, 168, 255},
        .annotation = {220, 220, 170, 255}
    });
    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "SyntaxOnSet" }),
        .query.terms = {{ .id = ecs_id(Text) }, { .id = ecs_id(TextSyntax) }},
        .query.flags = EcsQueryMatchDisabled,
        .events = { EcsOnSet },
        .callback = BoxTextSyntaxOnChange,
        .ctx = queue
    });
    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "SyntaxOnRemove" }),
        .query.terms = {{ .id = ecs_id(TextSyntax) }},
        .query.flags = EcsQueryMatchDisabled,
        .events = { EcsOnRemove },
        .callback = BoxTextSyntaxOnChange,
        .ctx = queue
    });
    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "SyntaxWrite" }),
        .phase = EcsPreStore,
        .run = BoxTextSyntaxWrite,
        .immediate = true,
        .ctx = queue,
        .ctx_free = box_text_syntax_queue_free
    });
}
