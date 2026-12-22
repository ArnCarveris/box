/**
 * @file texture/graph_cpu.c
 * @brief Evaluation of compiled texture graphs on the CPU: every node over the whole image in
 * double precision, for images whose bytes must be the same on every platform and backend.
 *
 * No library function but the exact sqrt, floor and pow of IEEE 754 is used, and operations are
 * not contracted, so a graph gives the same bytes everywhere.
 */

#include "texture.h"
#include <math.h>

/* A fused multiply add rounds once where two operations round twice, which would change the
 * bytes between platforms that contract and those that do not. GCC ignores the standard pragma
 * and contracts by default unless a strict ISO C mode is selected, so it is told directly. */
#if defined(__clang__)
#pragma STDC FP_CONTRACT OFF
#elif defined(__GNUC__)
#pragma GCC optimize("fp-contract=off")
#elif defined(_MSC_VER)
#pragma fp_contract(off)
#endif

/** Width a normal map strength refers to, in pixels */
#define BOX_TEXTURE_CPU_STRENGTH_WIDTH (512.0)

/** Operation of a math node evaluated on the CPU */
typedef enum box_texture_cpu_op_t {
    BOX_TEXTURE_CPU_ADD,        /**< a + b */
    BOX_TEXTURE_CPU_MULTIPLY,   /**< a * b */
    BOX_TEXTURE_CPU_DIVIDE,     /**< a / b, 0 where b is 0 */
    BOX_TEXTURE_CPU_MAX         /**< The larger of a and b */
} box_texture_cpu_op_t;

double box_texture_cpu_input(
    const box_texture_cpu_node_t *node,
    int32_t input,
    int32_t texel,
    int32_t channel)
{
    double result;
    if (node->inputs[input]) {
        int32_t channels = node->channels[input];
        result = node->inputs[input][texel * channels + (channels == 1 ? 0 : channel)];
    } else {
        float value;
        ecs_os_memcpy(&value, node->params + node->param_size + input * 16 + channel * 4,
            ECS_SIZEOF(float));
        result = value;
    }

    return result;
}

uint8_t box_texture_cpu_byte(
    double v)
{
    double b = floor(v * 255.0 + 0.5);

    return (uint8_t)(b < 0 ? 0 : (b > 255 ? 255 : b));
}

double box_texture_cpu_linear(
    double v)
{
    double x = v < 0 ? 0 : (v > 1 ? 1 : v);

    return x <= 0.04045 ? x / 12.92 : pow((x + 0.055) / 1.055, 2.4);
}

double box_texture_cpu_srgb(
    double v)
{
    double x = v < 0 ? 0 : (v > 1 ? 1 : v);

    return x <= 0.0031308 ? x * 12.92 : 1.055 * pow(x, 1.0 / 2.4) - 0.055;
}

/** Read a 32 bit word of the parameters of a node.
 *
 * @param node The node
 * @param offset Byte offset of the word in its parameters
 * @return The word
 */
static uint32_t box_texture_cpu_word(
    const box_texture_cpu_node_t *node,
    int32_t offset)
{
    uint32_t word;
    ecs_os_memcpy(&word, node->params + offset, ECS_SIZEOF(uint32_t));

    return word;
}

/** Read an f32 of the parameters of a node.
 *
 * @param node The node
 * @param offset Byte offset of the f32 in its parameters
 * @return The value
 */
static float box_texture_cpu_float(
    const box_texture_cpu_node_t *node,
    int32_t offset)
{
    float value;
    ecs_os_memcpy(&value, node->params + offset, ECS_SIZEOF(float));

    return value;
}

/** Evaluate a TexConstant node.
 *
 * @param node The node
 * @return NULL
 */
static char* box_texture_cpu_constant(
    const box_texture_cpu_node_t *node)
{
    int32_t count = node->width * node->height, i, c;
    for (i = 0; i < count; i ++) {
        for (c = 0; c < node->out_channels; c ++) {
            node->out[i * node->out_channels + c] = box_texture_cpu_float(node, c * 4);
        }
    }

    return NULL;
}

/** Evaluate a TexSplit node.
 *
 * @param node The node
 * @return NULL
 */
static char* box_texture_cpu_split(
    const box_texture_cpu_node_t *node)
{
    int32_t count = node->width * node->height, i;
    int32_t channel = (int32_t)box_texture_cpu_word(node, 0);
    channel = channel < 0 || channel > 3 ? 0 : channel;
    for (i = 0; i < count; i ++) {
        node->out[i] = box_texture_cpu_input(node, 0, i, channel);
    }

    return NULL;
}

/** Evaluate a math node of two inputs.
 *
 * @param node The node
 * @param op The operation
 * @return NULL
 */
static char* box_texture_cpu_binary(
    const box_texture_cpu_node_t *node,
    box_texture_cpu_op_t op)
{
    int32_t count = node->width * node->height, i, c;
    for (i = 0; i < count; i ++) {
        for (c = 0; c < node->out_channels; c ++) {
            double a = box_texture_cpu_input(node, 0, i, c);
            double b = box_texture_cpu_input(node, 1, i, c);
            double v;
            if (op == BOX_TEXTURE_CPU_ADD) {
                v = a + b;
            } else if (op == BOX_TEXTURE_CPU_MULTIPLY) {
                v = a * b;
            } else if (op == BOX_TEXTURE_CPU_DIVIDE) {
                v = b == 0 ? 0 : a / b;
            } else {
                v = b > a ? b : a;
            }

            node->out[i * node->out_channels + c] = v;
        }
    }

    return NULL;
}

/** Evaluate a TexAdd node.
 *
 * @param node The node
 * @return NULL
 */
static char* box_texture_cpu_add(
    const box_texture_cpu_node_t *node)
{
    return box_texture_cpu_binary(node, BOX_TEXTURE_CPU_ADD);
}

/** Evaluate a TexMultiply node.
 *
 * @param node The node
 * @return NULL
 */
static char* box_texture_cpu_multiply(
    const box_texture_cpu_node_t *node)
{
    return box_texture_cpu_binary(node, BOX_TEXTURE_CPU_MULTIPLY);
}

/** Evaluate a TexDivide node.
 *
 * @param node The node
 * @return NULL
 */
static char* box_texture_cpu_divide(
    const box_texture_cpu_node_t *node)
{
    return box_texture_cpu_binary(node, BOX_TEXTURE_CPU_DIVIDE);
}

/** Evaluate a TexMax node.
 *
 * @param node The node
 * @return NULL
 */
static char* box_texture_cpu_max(
    const box_texture_cpu_node_t *node)
{
    return box_texture_cpu_binary(node, BOX_TEXTURE_CPU_MAX);
}

/** Evaluate a TexFloor node.
 *
 * @param node The node
 * @return NULL
 */
static char* box_texture_cpu_floor(
    const box_texture_cpu_node_t *node)
{
    int32_t count = node->width * node->height, i, c;
    for (i = 0; i < count; i ++) {
        for (c = 0; c < node->out_channels; c ++) {
            node->out[i * node->out_channels + c] = floor(box_texture_cpu_input(node, 0, i, c));
        }
    }

    return NULL;
}

/** Evaluate a TexRamp node: the display encoded colors of the keys around the input mixed,
 * decoded to linear. The keys are packed by box_texture_ramp_pack.
 *
 * @param node The node
 * @return NULL
 */
static char* box_texture_cpu_ramp(
    const box_texture_cpu_node_t *node)
{
    int32_t count = node->width * node->height, i, k, c;
    int32_t keys = (int32_t)box_texture_cpu_word(node, 4);
    int32_t first = (int32_t)box_texture_cpu_word(node, 0) * 16 - node->offset;
    for (i = 0; i < count; i ++) {
        double h = box_texture_cpu_input(node, 0, i, 0), *out = &node->out[i * 4];
        out[3] = 1.0;
        if (!keys) {
            for (c = 0; c < 3; c ++) {
                out[c] = box_texture_cpu_linear(h);
            }

            continue;
        }

        int32_t a = 0, b = 0;
        double t = 0;
        double last = box_texture_cpu_float(node, first + (keys - 1) * 16);
        if (h >= last) {
            a = b = keys - 1;
        } else if (h > box_texture_cpu_float(node, first)) {
            for (k = 0; k + 1 < keys &&
                box_texture_cpu_float(node, first + (k + 1) * 16) <= h; k ++) { }
            double p0 = box_texture_cpu_float(node, first + k * 16);
            double p1 = box_texture_cpu_float(node, first + (k + 1) * 16);
            a = k;
            b = k + 1;
            t = p1 > p0 ? (h - p0) / (p1 - p0) : 1.0;
        }

        for (c = 0; c < 3; c ++) {
            double ca = floor(box_texture_cpu_float(node, first + a * 16 + 4 + c * 4) * 255.0
                + 0.5);
            double cb = floor(box_texture_cpu_float(node, first + b * 16 + 4 + c * 4) * 255.0
                + 0.5);
            out[c] = box_texture_cpu_linear((ca + (cb - ca) * t) / 255.0);
        }
    }

    return NULL;
}

/** Wrap an index into 0..n - 1.
 *
 * @param i The index
 * @param n The period
 * @return The index modulo n, not negative
 */
static int32_t box_texture_cpu_wrap(
    int32_t i,
    int32_t n)
{
    int32_t r = i % n;

    return r < 0 ? r + n : r;
}

/** Evaluate a TexNormal node on the plane: central differences of the height across the wrap,
 * encoded as GenNormal stores them.
 *
 * @param node The node
 * @return NULL
 */
static char* box_texture_cpu_normal(
    const box_texture_cpu_node_t *node)
{
    int32_t width = node->width, height = node->height, x, y;
    double scale = (double)box_texture_cpu_float(node, 0) * width /
        BOX_TEXTURE_CPU_STRENGTH_WIDTH;
    for (y = 0; y < height; y ++) {
        int32_t row = y * width;
        int32_t up = box_texture_cpu_wrap(y - 1, height) * width;
        int32_t down = box_texture_cpu_wrap(y + 1, height) * width;
        for (x = 0; x < width; x ++) {
            double right = box_texture_cpu_input(node, 0, row + box_texture_cpu_wrap(x + 1, width),
                0);
            double left = box_texture_cpu_input(node, 0, row + box_texture_cpu_wrap(x - 1, width),
                0);
            double dx = (right - left) * scale;
            double dy = (box_texture_cpu_input(node, 0, down + x, 0) -
                box_texture_cpu_input(node, 0, up + x, 0)) * scale;
            double len = sqrt(dx * dx + dy * dy + 1.0);
            double *out = &node->out[(row + x) * 4];
            out[0] = 0.5 - 0.5 * dx / len;
            out[1] = 0.5 + 0.5 * dy / len;
            out[2] = 0.5 + 0.5 / len;
            out[3] = 1.0;
        }
    }

    return NULL;
}

void box_texture_cpu_register(
    box_textures_t *t)
{
    static const struct {
        ecs_entity_t *component;
        box_texture_node_cpu_t cpu;
    } kinds[] = {
        { &ecs_id(TexConstant), box_texture_cpu_constant },
        { &ecs_id(TexSplit), box_texture_cpu_split },
        { &ecs_id(TexAdd), box_texture_cpu_add },
        { &ecs_id(TexMultiply), box_texture_cpu_multiply },
        { &ecs_id(TexDivide), box_texture_cpu_divide },
        { &ecs_id(TexMax), box_texture_cpu_max },
        { &ecs_id(TexFloor), box_texture_cpu_floor },
        { &ecs_id(TexRamp), box_texture_cpu_ramp },
        { &ecs_id(TexNormal), box_texture_cpu_normal }
    };
    int32_t i;
    for (i = 0; i < (int32_t)(sizeof(kinds) / sizeof(kinds[0])); i ++) {
        box_texture_node_kind_t *kind = box_graph_kind_of(&t->node_kinds, *kinds[i].component);
        if (kind) {
            kind->cpu = kinds[i].cpu;
        }
    }
}

char* box_texture_cpu_node_eval(
    ecs_world_t *world,
    box_textures_t *t,
    ecs_entity_t component,
    const void *value,
    const double *const *inputs,
    const int32_t *channels,
    int32_t width,
    int32_t height,
    double *out)
{
    const box_texture_node_kind_t *kind = box_graph_kind_of(&t->node_kinds, component);
    box_texture_graph_t *graph = NULL;
    char *result = NULL;
    int32_t i;
    if (!kind || !kind->cpu) {
        result = ecs_os_strdup("the node kind is not evaluated on the CPU");
        goto done;
    }

    box_texture_graph_build_t *b = box_texture_graph_make(world, t);
    box_texture_graph_make_node(b, component, value, NULL);
    graph = box_texture_graph_make_end(b, &(TextureGraph){ .width = width, .height = height },
        &result);
    if (!graph) {
        goto done;
    }

    box_texture_cpu_node_t node = {
        .width = width,
        .height = height,
        .offset = graph->nodes[0].params,
        .params = graph->params + graph->nodes[0].params,
        .param_size = kind->param_size,
        .out = out,
        .out_channels = kind->output == TexScalar ? 1 : 4
    };
    for (i = 0; inputs && i < kind->input_count; i ++) {
        node.inputs[i] = inputs[i];
        node.channels[i] = inputs[i] ? channels[i] : 0;
    }

    result = kind->cpu(&node);
done:
    box_texture_graph_free(graph);

    return result;
}

char* box_texture_graph_cpu_steps(
    const box_textures_t *t,
    const box_texture_graph_t *graph,
    box_texture_cpu_step_t **steps)
{
    char *result = NULL;
    int32_t i;
    *steps = ecs_os_calloc_n(box_texture_cpu_step_t, graph->node_count);
    for (i = 0; i < graph->node_count; i ++) {
        const box_texture_node_kind_t *kind = box_texture_node_kind(t, graph->nodes[i].kind);
        if (!kind || !kind->cpu) {
            char *name = kind ? ecs_get_path(t->world, kind->component) : NULL;
            result = flecs_asprintf("node kind '%s' is not evaluated on the CPU",
                name ? name : "(unknown)");
            ecs_os_free(name);
            ecs_os_free(*steps);
            *steps = NULL;
            goto done;
        }

        (*steps)[i].cpu = kind->cpu;
        (*steps)[i].param_size = kind->param_size;
    }

done:
    return result;
}

/** Store the value of a node as an image.
 *
 * @param value The value
 * @param channels Values per texel, 1 or 4
 * @param count Number of texels
 * @param output The image, receives its pixels
 * @return Why the value cannot be stored in its format, NULL on success
 */
static char* box_texture_cpu_store(
    const double *value,
    int32_t channels,
    int32_t count,
    box_texture_cpu_output_t *output)
{
    char *result = NULL;
    int32_t i, c;
    if (output->format == GraphSingle) {
        output->pixels = ecs_os_malloc(count);
        for (i = 0; i < count; i ++) {
            output->pixels[i] = box_texture_cpu_byte(value[i * channels]);
        }
    } else if (channels == 4 && (output->format == GraphColor ||
        output->format == GraphLinear))
    {
        output->pixels = ecs_os_malloc(count * 4);
        for (i = 0; i < count; i ++) {
            for (c = 0; c < 4; c ++) {
                double v = value[i * 4 + c];
                if (c < 3 && output->format == GraphColor) {
                    v = box_texture_cpu_srgb(v);
                }

                output->pixels[i * 4 + c] = box_texture_cpu_byte(v);
            }
        }
    } else {
        result = flecs_asprintf("format %d of a %s is not stored on the CPU",
            (int)output->format, channels == 1 ? "Scalar" : "Vector");
    }

    return result;
}

char* box_texture_graph_cpu_eval(
    const box_texture_graph_t *graph,
    const box_texture_cpu_step_t *steps,
    box_texture_cpu_output_t *outputs,
    int32_t output_count)
{
    int32_t n = graph->node_count, count = graph->width * graph->height, i, j;
    double **values = ecs_os_calloc_n(double*, n);
    int32_t *last = ecs_os_malloc_n(int32_t, n);
    char *result = NULL;
    if (graph->domain != DomainPlane) {
        result = ecs_os_strdup("only graphs on DomainPlane are evaluated on the CPU");
        goto done;
    }

    for (i = 0; i < n; i ++) {
        last[i] = i;
        for (j = 0; j < BOX_TEXTURE_NODE_INPUTS; j ++) {
            if (graph->nodes[i].inputs[j] >= 0) {
                last[graph->nodes[i].inputs[j]] = i;
            }
        }
    }

    for (i = 0; i < output_count; i ++) {
        last[outputs[i].node] = n;
    }

    for (i = 0; i < n && !result; i ++) {
        const box_texture_graph_node_t *node = &graph->nodes[i];
        int32_t channels = node->output == TexScalar ? 1 : 4;
        box_texture_cpu_node_t c = {
            .width = graph->width,
            .height = graph->height,
            .offset = node->params,
            .params = graph->params + node->params,
            .param_size = steps[i].param_size,
            .out_channels = channels
        };
        values[i] = ecs_os_malloc_n(double, count * channels);
        c.out = values[i];
        for (j = 0; j < BOX_TEXTURE_NODE_INPUTS; j ++) {
            int32_t in = node->inputs[j];
            if (in >= 0) {
                c.inputs[j] = values[in];
                c.channels[j] = graph->nodes[in].output == TexScalar ? 1 : 4;
            }
        }

        result = steps[i].cpu(&c);
        for (j = 0; j < BOX_TEXTURE_NODE_INPUTS; j ++) {
            int32_t in = node->inputs[j];
            if (in >= 0 && last[in] == i) {
                ecs_os_free(values[in]);
                values[in] = NULL;
            }
        }

        if (last[i] == i) {
            ecs_os_free(values[i]);
            values[i] = NULL;
        }
    }

    for (i = 0; i < output_count && !result; i ++) {
        int32_t node = outputs[i].node;
        result = box_texture_cpu_store(values[node],
            graph->nodes[node].output == TexScalar ? 1 : 4, count, &outputs[i]);
    }

done:
    for (i = 0; i < n; i ++) {
        ecs_os_free(values[i]);
    }

    ecs_os_free(values);
    ecs_os_free(last);

    return result;
}
