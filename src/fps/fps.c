/**
 * @file fps/fps.c
 * @brief Registers the box.fps module: the FpsPanel, LoadPanel and GpuPanel singletons, the
 * summaries of the last second of frame and thread samples, the renderer stats and the system
 * that opens and closes the panels, in a scene and view of their own, each an instance of a
 * template of etc/fps/fps.flecs.
 *
 * The script draws everything the panels show. The Overlay of the module in box.ui creates the
 * scene, camera, screen and view and loads the script; C opens the panels at the top right of
 * the screen.
 *
 * C provides the data, every interval of a panel and only what changed: the summaries, the time
 * and column of every bar and the first column of their parent, which rotate the bars. The
 * update system runs when a panel singleton, the script, the surface or the content changed.
 */

#define BOX_FPS_IMPL
#include <box.h>
#include "load.h"
#include "gpu.h"
#include "../app/clock.h"

/** Frames the update system keeps running after a change, for content that follows it late */
#define BOX_FPS_SETTLE (2)

/** Column the parent of the bars may reach while several samples at once rotate the bars. A bar
 * stands at most BOX_FPS_BARS columns further, and 4 points per column stay whole numbers. */
#define BOX_FPS_COLUMNS (65536)

/** The bars of a chart, which show a series of samples, and what was written to them */
typedef struct box_fps_chart_t {
    const char *path;           /**< Path of the parent of the bars */
    ecs_entity_t bars[BOX_FPS_BARS];    /**< Bars of the chart by index, bar_0 first */
    double bar_ms[BOX_FPS_BARS];        /**< Sample last written to each bar */
    int32_t bar_col[BOX_FPS_BARS];      /**< Column last written to each bar */
    int32_t head;               /**< Index of the bar of the newest sample */
    ecs_entity_t bar_mut;       /**< Mut variables of the bar template, BOX_FPS_BAR_MUT */
    ecs_size_t bar_size;        /**< Size of the bar mut variables */
    ecs_size_t bar_ms_offset;   /**< Offset of ms in the bar mut variables */
    ecs_size_t bar_col_offset;  /**< Offset of col in the bar mut variables */
    ecs_entity_t parent;        /**< Parent of the bars */
    ecs_entity_t parent_mut;    /**< Mut variables of the parent template, BOX_FPS_BARS_MUT */
    int32_t first;              /**< First column last written to the parent */
    bool ready;                 /**< The bars, their parent and what was written are current */
} box_fps_chart_t;

/** A panel in the screen: the fps, load or GPU stats panel */
typedef struct box_fps_panel_t {
    const char *name;           /**< Name of the panel in the screen */
    const char *tmpl;           /**< Path of the template of the script it instantiates */
    ecs_entity_t entity;        /**< The panel while it is shown, else 0 */
    int32_t chart_count;        /**< Charts of the panel */
    double refreshed;           /**< Time the samples last reached the panel, 0 before */
    box_fps_chart_t charts[BOX_LOAD_ROWS]; /**< Its charts, in the order of their samples */
} box_fps_panel_t;

/** State of the panels of a world, owned by the module */
typedef struct box_fps_t {
    ecs_entity_t overlay;       /**< Entity of the Overlay of box.ui that shows the panels */
    ecs_entity_t screen;        /**< Screen of the overlay the panels are in, 0 for none */
    int32_t loads;              /**< OverlayStatus.loads the panels were found for */
    box_fps_panel_t fps;        /**< The fps panel */
    box_fps_panel_t load;       /**< The load panel */
    box_fps_panel_t gpu;        /**< The GPU stats panel, which has no charts */
    bool dirty;                 /**< A panel singleton or the overlay changed since the last
                                 *   update */
    int32_t settle;             /**< Frames the update still runs after the last change */
} box_fps_t;

/** Paths of the parents of the bars of the load panel, in the order of LoadSamples */
static const char *box_load_bars[BOX_LOAD_ROWS] = {
    BOX_LOAD_MAIN ".chart.bars",
    BOX_LOAD_RENDER ".chart.bars",
    BOX_LOAD_GPU ".chart.bars",
    BOX_LOAD_AUDIO ".chart.bars",
    BOX_LOAD_JOBS ".chart.bars"
};

void box_fps_summarize(
    const FrameSamples *samples,
    FpsSummary *out)
{
    double sum = 0, worst = 0;
    int32_t age, frames = 0;
    for (age = 0; samples && age < BOX_FRAME_WINDOW && sum < BOX_FPS_SUMMARY_MS; age ++) {
        double ms = box_frame_sample(samples, age);
        if (ms <= 0) {
            break;
        }

        sum += ms;
        worst = ms > worst ? ms : worst;
        frames ++;
    }

    out->frames = frames;
    out->mean_ms = frames ? sum / (double)frames : 0;
    out->worst_ms = worst;
    out->fps = sum > 0 ? 1000.0 * (double)frames / sum : 0;
}

int32_t box_fps_level(
    double ms)
{
    return ms > BOX_FPS_SLOW_MS ? 2 : (ms > BOX_FPS_FAST_MS ? 1 : 0);
}

/** Whether the panel shows two summaries differently: the frames, the times and the rate as the
 * script formats them, or the color of the rate.
 *
 * @param a A summary
 * @param b Another summary
 * @return Whether what the panel shows of them differs
 */
static bool box_fps_summary_differs(
    const FpsSummary *a,
    const FpsSummary *b)
{
    char ta[96], tb[96];
    ecs_os_snprintf(ta, sizeof(ta), "%d %.1f %.1f %.0f %d", a->frames, a->mean_ms, a->worst_ms,
        a->fps, box_fps_level(a->mean_ms));
    ecs_os_snprintf(tb, sizeof(tb), "%d %.1f %.1f %.0f %d", b->frames, b->mean_ms, b->worst_ms,
        b->fps, box_fps_level(b->mean_ms));

    return ecs_os_strcmp(ta, tb) != 0;
}

/** Write the summary of the frame samples to FpsSummary when the panel shows it differently.
 *
 * @param world The world
 */
static void box_fps_summary_sync(
    ecs_world_t *world)
{
    FpsSummary sum;
    const FpsSummary *cur = ecs_singleton_get(world, FpsSummary);
    box_fps_summarize(ecs_singleton_get(world, FrameSamples), &sum);
    if (!cur || box_fps_summary_differs(cur, &sum)) {
        ecs_singleton_set_ptr(world, FpsSummary, &sum);
    }
}

/** Whether new samples reach a panel now: always when its interval is 0 or less or the samples
 * are held, else when the interval passed since they last did.
 *
 * @param panel The panel
 * @param interval Seconds between two updates of the panel
 * @param held The engine adds no samples, so they changed because someone wrote them
 * @return Whether the panel shows the samples now
 */
static bool box_fps_panel_due(
    box_fps_panel_t *panel,
    float interval,
    bool held)
{
    bool result = interval <= 0 || held;
    if (!result) {
        double now = box_app_wall_time();
        result = now - panel->refreshed >= (double)interval;
        if (result) {
            panel->refreshed = now;
        }
    }

    return result;
}

/** Largest size of the bar mut variables, which C fills on the stack */
#define BOX_FPS_BAR_MUT_MAX (64)

/** Find a member of the struct of mut variables.
 *
 * @param world The world
 * @param mut The mut variables
 * @param count Number of members the struct must have
 * @param name Name of the member
 * @param type Type of the member
 * @return The member, NULL when the struct has another number of members or not this one
 */
static const ecs_member_t* box_fps_member(
    const ecs_world_t *world,
    ecs_entity_t mut,
    int32_t count,
    const char *name,
    ecs_entity_t type)
{
    const EcsStruct *st = mut ? ecs_get(world, mut, EcsStruct) : NULL;
    const ecs_member_t *result = NULL;
    int32_t i;
    if (!st || ecs_vec_count(&st->members) != count) {
        goto done;
    }

    for (i = 0; i < count && !result; i ++) {
        const ecs_member_t *m = ecs_vec_get_t(&st->members, ecs_member_t, i);
        if (!ecs_os_strcmp(m->name, name) && m->type == type) {
            result = m;
        }
    }

done:
    return result;
}

/** Find the bars, their parent and the mut variables of the bar and parent templates.
 *
 * The bar mut variables must be ms, an f64, and col, an i32, and the parent mut variables first,
 * an i32, alone, since C sets them as a whole: a mut has an on_replace hook, so it cannot be
 * changed in place.
 *
 * @param world The world
 * @param chart The chart
 * @return Whether the script created the bars and their parent, which have the mut variables
 */
static bool box_fps_bars_resolve(
    ecs_world_t *world,
    box_fps_chart_t *chart)
{
    ecs_entity_t mut = ecs_lookup(world, BOX_FPS_BAR_MUT);
    ecs_entity_t parent_mut = ecs_lookup(world, BOX_FPS_BARS_MUT);
    ecs_entity_t parent = ecs_lookup(world, chart->path);
    const ecs_member_t *ms = box_fps_member(world, mut, 2, "ms", ecs_id(ecs_f64_t));
    const ecs_member_t *col = box_fps_member(world, mut, 2, "col", ecs_id(ecs_i32_t));
    const ecs_member_t *first = box_fps_member(world, parent_mut, 1, "first",
        ecs_id(ecs_i32_t));
    const ecs_type_info_t *ti = ms ? ecs_get_type_info(world, mut) : NULL;
    bool result = false;
    char name[32];
    int32_t i;
    if (!ms || !col || !first || !ti || ti->size > BOX_FPS_BAR_MUT_MAX || !parent ||
        !ecs_has_id(world, parent, parent_mut))
    {
        goto done;
    }

    for (i = 0; i < BOX_FPS_BARS; i ++) {
        ecs_os_snprintf(name, sizeof(name), "bar_%d", i);
        chart->bars[i] = ecs_lookup_child(world, parent, name);
        if (!chart->bars[i] || !ecs_has_id(world, chart->bars[i], mut)) {
            goto done;
        }
    }

    chart->bar_mut = mut;
    chart->bar_size = ti->size;
    chart->bar_ms_offset = ms->offset;
    chart->bar_col_offset = col->offset;
    chart->parent = parent;
    chart->parent_mut = parent_mut;
    result = true;

done:
    return result;
}

/** Whether the bars that were found are still those of the content.
 *
 * @param world The world
 * @param chart The chart
 * @return Whether the bars and the mut variables of the bar template are alive
 */
static bool box_fps_bars_valid(
    const ecs_world_t *world,
    const box_fps_chart_t *chart)
{
    return chart->ready && ecs_is_alive(world, chart->bar_mut) &&
        ecs_is_alive(world, chart->parent_mut) && ecs_is_alive(world, chart->parent) &&
        ecs_is_alive(world, chart->bars[0]) &&
        ecs_is_alive(world, chart->bars[BOX_FPS_BARS - 1]);
}

/** Get the bar that shows a sample.
 *
 * @param chart The chart
 * @param age Age of the sample, 0 for the newest, at most BOX_FPS_BARS - 1
 * @return Index of the bar
 */
static int32_t box_fps_bar_of(
    const box_fps_chart_t *chart,
    int32_t age)
{
    return (chart->head - age + BOX_FPS_BARS) % BOX_FPS_BARS;
}

/** Write the sample and column of a bar to its mut variables.
 *
 * @param world The world
 * @param chart The chart
 * @param i Index of the bar
 * @param ms The sample in milliseconds, 0 without a sample
 * @param col The column
 */
static void box_fps_bar_write(
    ecs_world_t *world,
    box_fps_chart_t *chart,
    int32_t i,
    double ms,
    int32_t col)
{
    char value[BOX_FPS_BAR_MUT_MAX];
    ecs_os_memset(value, 0, chart->bar_size);
    ecs_os_memcpy(value + chart->bar_ms_offset, &ms, sizeof(double));
    ecs_os_memcpy(value + chart->bar_col_offset, &col, sizeof(int32_t));
    ecs_set_id(world, chart->bars[i], chart->bar_mut, chart->bar_size, value);
    chart->bar_ms[i] = ms;
    chart->bar_col[i] = col;
}

/** Write the first column to the mut variables of the parent of the bars.
 *
 * @param world The world
 * @param chart The chart
 * @param first The column of the bar at the left of the chart
 */
static void box_fps_first_write(
    ecs_world_t *world,
    box_fps_chart_t *chart,
    int32_t first)
{
    ecs_set_id(world, chart->parent, chart->parent_mut, sizeof(int32_t), &first);
    chart->first = first;
}

/** Find how many samples are new to the bars of a chart: the smallest number of samples the
 * series moved by so that every older sample is the one a bar shows already.
 *
 * @param chart The chart
 * @param ms The samples by age, BOX_FPS_BARS of them
 * @return The new samples, 0 when the bars show the series, BOX_FPS_BARS when no bar can stay
 */
static int32_t box_fps_bars_shift(
    const box_fps_chart_t *chart,
    const double *ms)
{
    int32_t result, age;
    for (result = 0; result < BOX_FPS_BARS; result ++) {
        for (age = result; age < BOX_FPS_BARS; age ++) {
            if (ms[age] != chart->bar_ms[box_fps_bar_of(chart, age - result)]) {
                break;
            }
        }

        if (age == BOX_FPS_BARS) {
            break;
        }
    }

    return result;
}

/** Count the bars that writing the series in place writes: bar_i the sample of age BOX_FPS_BARS
 * - 1 - i in column i, and the parent when it is not at column 0.
 *
 * @param chart The chart
 * @param ms The samples by age, BOX_FPS_BARS of them
 * @return The bars and the parent that would be written
 */
static int32_t box_fps_bars_rebase_cost(
    const box_fps_chart_t *chart,
    const double *ms)
{
    int32_t i, result = chart->first != 0;
    for (i = 0; i < BOX_FPS_BARS; i ++) {
        result += ms[BOX_FPS_BARS - 1 - i] != chart->bar_ms[i] || i != chart->bar_col[i];
    }

    return result;
}

/** Make the bars of a chart show a series of samples, writing only what changed.
 *
 * A new sample goes to the bar of the oldest sample, in the column right of the newest bar, and
 * the parent moves one slot left. Several new samples at once, what a panel with an interval
 * gets, do so when that writes less than the series in place, up to column BOX_FPS_COLUMNS.
 *
 * Otherwise, and when a single new sample would move first to BOX_FPS_BARS, bar_i gets the
 * sample of age BOX_FPS_BARS - 1 - i and column i and the parent first 0: every bar whose sample
 * or column changed is written, every bar when the bars were found again.
 *
 * @param world The world
 * @param chart The chart
 * @param samples The samples, NULL for none
 */
static void box_fps_bars_sync(
    ecs_world_t *world,
    box_fps_chart_t *chart,
    const FrameSamples *samples)
{
    double ms[BOX_FPS_BARS];
    bool all = false, rotate;
    int32_t age, i, shift;
    if (!box_fps_bars_valid(world, chart)) {
        chart->ready = box_fps_bars_resolve(world, chart);
        all = true;
    }

    if (!chart->ready) {
        goto done;
    }

    for (age = 0; age < BOX_FPS_BARS; age ++) {
        ms[age] = samples ? box_frame_sample(samples, age) : 0;
    }

    shift = all ? BOX_FPS_BARS : box_fps_bars_shift(chart, ms);
    if (!shift) {
        goto done;
    }

    rotate = shift == 1 && chart->first + 1 < BOX_FPS_BARS;
    rotate = rotate || (shift > 1 && shift < BOX_FPS_BARS &&
        chart->first + shift < BOX_FPS_COLUMNS &&
        shift + 1 < box_fps_bars_rebase_cost(chart, ms));
    if (rotate) {
        for (age = shift - 1; age >= 0; age --) {
            i = box_fps_bar_of(chart, BOX_FPS_BARS - 1);
            box_fps_bar_write(world, chart, i, ms[age], chart->bar_col[chart->head] + 1);
            chart->head = i;
        }

        box_fps_first_write(world, chart, chart->first + shift);
        goto done;
    }

    for (i = 0; i < BOX_FPS_BARS; i ++) {
        double bar_ms = ms[BOX_FPS_BARS - 1 - i];
        if (all || bar_ms != chart->bar_ms[i] || i != chart->bar_col[i]) {
            box_fps_bar_write(world, chart, i, bar_ms, i);
        }
    }

    chart->head = BOX_FPS_BARS - 1;
    if (all || chart->first) {
        box_fps_first_write(world, chart, 0);
    }

done:
    return;
}

/** Make the charts of a panel show their samples, the frame samples for the fps panel and the
 * series of LoadSamples for the load panel.
 *
 * @param world The world
 * @param fps The panel state
 * @param panel The panel
 * @param stale Only the charts whose bars were not found or are gone
 */
static void box_fps_panel_bars_sync(
    ecs_world_t *world,
    box_fps_t *fps,
    box_fps_panel_t *panel,
    bool stale)
{
    const LoadSamples *load = ecs_singleton_get(world, LoadSamples);
    const FrameSamples *series[BOX_LOAD_ROWS] = {0};
    int32_t i;
    if (panel == &fps->fps) {
        series[0] = ecs_singleton_get(world, FrameSamples);
    } else if (load) {
        series[0] = &load->main;
        series[1] = &load->render;
        series[2] = &load->gpu;
        series[3] = &load->audio;
        series[4] = &load->jobs;
    }

    for (i = 0; panel->entity && i < panel->chart_count; i ++) {
        if (!stale || !box_fps_bars_valid(world, &panel->charts[i])) {
            box_fps_bars_sync(world, &panel->charts[i], series[i]);
        }
    }
}

/** Forget what was written to the charts of a panel, so they are found and written again.
 *
 * @param panel The panel
 */
static void box_fps_panel_reset(
    box_fps_panel_t *panel)
{
    int32_t i;
    for (i = 0; i < panel->chart_count; i ++) {
        panel->charts[i].ready = false;
    }
}

/** FrameSamples was set or notified: while the fps panel is open and its interval passed,
 * summarize them again and write the samples of the bars that changed.
 *
 * @param it Iterator of the observer
 */
static void box_fps_samples_on_set(
    ecs_iter_t *it)
{
    box_fps_t *fps = it->ctx;
    if (fps->fps.entity) {
        const FpsPanel *panel = ecs_singleton_get(it->world, FpsPanel);
        const FrameSamples *samples = ecs_singleton_get(it->world, FrameSamples);
        if (box_fps_panel_due(&fps->fps, panel ? panel->interval : 0,
            !samples || samples->hold))
        {
            box_fps_summary_sync(it->world);
            box_fps_panel_bars_sync(it->world, fps, &fps->fps, false);
        }
    }
}

/** Whether a panel singleton is open, closed when the event removes it.
 *
 * @param it Iterator of the observer of the event
 * @param panel The open member of the singleton, NULL when there is none
 * @param component The singleton
 * @return Whether it is open
 */
static bool box_fps_panel_open(
    const ecs_iter_t *it,
    const bool *panel,
    ecs_entity_t component)
{
    bool removed = it->event == EcsOnRemove && it->event_id == component;

    return panel && *panel && !removed;
}

/** A panel singleton was set or removed: open the overlay while a panel is open, and let the
 * update system open and close the panels again.
 *
 * @param it Iterator of the observer
 */
static void box_fps_panel_on_set(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    box_fps_t *fps = it->ctx;
    const FpsPanel *f = ecs_singleton_get(world, FpsPanel);
    const LoadPanel *l = ecs_singleton_get(world, LoadPanel);
    const GpuPanel *g = ecs_singleton_get(world, GpuPanel);
    const Overlay *o;
    bool open = box_fps_panel_open(it, f ? &f->open : NULL, ecs_id(FpsPanel)) ||
        box_fps_panel_open(it, l ? &l->open : NULL, ecs_id(LoadPanel)) ||
        box_fps_panel_open(it, g ? &g->open : NULL, ecs_id(GpuPanel));
    fps->dirty = true;
    if (ecs_is_fini(world) || !ecs_is_alive(world, fps->overlay)) {
        goto done;
    }

    o = ecs_get(world, fps->overlay, Overlay);
    if (o && o->open != open) {
        ecs_get_mut(world, fps->overlay, Overlay)->open = open;
        ecs_modified(world, fps->overlay, Overlay);
    }

done:
    return;
}

/** The OverlayStatus of the panels changed: the update system finds the panels again.
 *
 * @param it Iterator of the observer
 */
static void box_fps_overlay_on_set(
    ecs_iter_t *it)
{
    box_fps_t *fps = it->ctx;
    fps->dirty = true;
}

/** LoadSamples was set or notified, which the engine does every interval of the load panel
 * while it is open: summarize them again and write the samples of the bars that changed while
 * the load panel is open.
 *
 * @param it Iterator of the observer
 */
static void box_fps_load_on_set(
    ecs_iter_t *it)
{
    box_fps_t *fps = it->ctx;
    if (fps->load.entity) {
        box_fps_load_summary_sync(it->world);
        box_fps_panel_bars_sync(it->world, fps, &fps->load, false);
    }
}

/** Create a named element of the panel content.
 *
 * @param world The world
 * @param parent The parent
 * @param name The name
 * @return The element
 */
static ecs_entity_t box_fps_element(
    ecs_world_t *world,
    ecs_entity_t parent,
    const char *name)
{
    ecs_entity_t result = ecs_entity(world, { .name = name, .parent = parent });
    ecs_set(world, result, Position, {0, 0, 0});

    return result;
}

/** Make a panel an instance of its template of the script, which the script defines.
 *
 * A template that loaded again with a new entity is not on the panel anymore, so it is added
 * again; one that was redefined in place updates the panel itself.
 *
 * @param world The world
 * @param panel The panel
 */
static void box_fps_template(
    ecs_world_t *world,
    box_fps_panel_t *panel)
{
    ecs_entity_t tmpl = ecs_lookup(world, panel->tmpl);
    if (tmpl && ecs_has(world, tmpl, EcsComponent) && !ecs_has_id(world, panel->entity, tmpl)) {
        ecs_add_id(world, panel->entity, tmpl);
    }
}

/** Put the open panels of the screen in their order: the fps panel above the load panel above
 * the GPU stats panel.
 *
 * @param world The world
 * @param fps The panel state
 */
static void box_fps_panels_order(
    ecs_world_t *world,
    box_fps_t *fps)
{
    ecs_entity_t order[3];
    int32_t count = 0;
    order[count] = fps->fps.entity;
    count += order[count] != 0;
    order[count] = fps->load.entity;
    count += order[count] != 0;
    order[count] = fps->gpu.entity;
    count += order[count] != 0;
    if (count > 1) {
        ecs_set_child_order(world, fps->screen, order, count);
    }
}

/** Open or close a panel in the screen of the shown content. A panel that opens summarizes its
 * samples; its charts are written once its template made them.
 *
 * @param world The world
 * @param fps The panel state
 * @param panel The panel
 * @param open Whether it is open
 */
static void box_fps_panel_sync(
    ecs_world_t *world,
    box_fps_t *fps,
    box_fps_panel_t *panel,
    bool open)
{
    if (panel->entity && !ecs_is_alive(world, panel->entity)) {
        panel->entity = 0;
        box_fps_panel_reset(panel);
    }

    if (!open && panel->entity) {
        ecs_delete(world, panel->entity);
        panel->entity = 0;
        box_fps_panel_reset(panel);
    }

    if (!open) {
        goto done;
    }

    if (!panel->entity) {
        panel->entity = box_fps_element(world, fps->screen, panel->name);
        box_fps_panels_order(world, fps);
        if (panel == &fps->fps) {
            box_fps_summary_sync(world);
        } else if (panel == &fps->load) {
            box_fps_load_summary_sync(world);
        }
    }

    box_fps_template(world, panel);
    box_fps_panel_bars_sync(world, fps, panel, true);
done:
    return;
}

/** Whether the entities of a panel that is shown are alive: the panel and the first bar and the
 * parent of the bars of every chart that was found.
 *
 * @param world The world
 * @param panel The panel
 * @return Whether nothing of it was deleted
 */
static bool box_fps_panel_alive(
    const ecs_world_t *world,
    const box_fps_panel_t *panel)
{
    bool result = !panel->entity || ecs_is_alive(world, panel->entity);
    int32_t i;
    for (i = 0; panel->entity && result && i < panel->chart_count; i ++) {
        const box_fps_chart_t *chart = &panel->charts[i];
        result = !chart->ready || (ecs_is_alive(world, chart->bars[0]) &&
            ecs_is_alive(world, chart->parent));
    }

    return result;
}

/** Whether the update system has work: a panel singleton or the overlay changed, a change
 * still settles, or, while the panels are in a screen, an entity of them was deleted.
 *
 * @param world The world
 * @param fps The panel state
 * @return Whether the panels must be opened, closed or found again
 */
static bool box_fps_update_due(
    ecs_world_t *world,
    box_fps_t *fps)
{
    bool changed = fps->dirty;
    if (fps->screen && !changed) {
        changed = !box_fps_panel_alive(world, &fps->fps) ||
            !box_fps_panel_alive(world, &fps->load) || !box_fps_panel_alive(world, &fps->gpu);
    }

    if (changed) {
        fps->settle = BOX_FPS_SETTLE + 1;
    }

    fps->dirty = false;
    if (fps->settle > 0) {
        fps->settle --;
        changed = true;
    }

    return changed;
}

/** Follow the content of the overlay: panels of another screen than the current one are gone,
 * and a script that loaded again made new charts.
 *
 * @param fps The panel state
 * @param s The OverlayStatus of the panels
 */
static void box_fps_overlay_sync(
    box_fps_t *fps,
    const OverlayStatus *s)
{
    if (s->screen != fps->screen) {
        fps->screen = s->screen;
        fps->fps.entity = 0;
        fps->load.entity = 0;
        fps->gpu.entity = 0;
        fps->fps.refreshed = 0;
        fps->load.refreshed = 0;
        fps->gpu.refreshed = 0;
        fps->loads = -1;
    }

    if (s->loads != fps->loads) {
        fps->loads = s->loads;
        box_fps_panel_reset(&fps->fps);
        box_fps_panel_reset(&fps->load);
        box_fps_panel_reset(&fps->gpu);
    }
}

/** Open and close the panels from the FpsPanel, LoadPanel and GpuPanel singletons in the screen
 * of the overlay, which is open while a panel is open.
 *
 * Returns at once unless box_fps_update_due: a frame in which nothing changed reads no
 * singleton, looks nothing up and writes nothing.
 *
 * @param it Iterator of the system, which has no terms
 */
static void BoxFpsUpdate(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    box_fps_t *fps = it->ctx;
    const FpsPanel *fps_panel;
    const LoadPanel *load_panel;
    const GpuPanel *gpu_panel;
    const OverlayStatus *status;
    if (!box_fps_update_due(world, fps)) {
        goto done;
    }

    status = ecs_get(world, fps->overlay, OverlayStatus);
    box_fps_overlay_sync(fps, status);
    if (!status->view) {
        fps->settle = 0;
        goto done;
    }

    fps_panel = ecs_singleton_get(world, FpsPanel);
    load_panel = ecs_singleton_get(world, LoadPanel);
    gpu_panel = ecs_singleton_get(world, GpuPanel);
    box_fps_panel_sync(world, fps, &fps->fps, fps_panel && fps_panel->open);
    box_fps_panel_sync(world, fps, &fps->load, load_panel && load_panel->open);
    box_fps_panel_sync(world, fps, &fps->gpu, gpu_panel && gpu_panel->open);
done:
    return;
}

/** Construct FpsPanel: closed, showing new samples every BOX_FPS_INTERVAL.
 *
 * @param ptr The panels
 * @param count Number of panels
 * @param ti Type info, unused
 */
static void box_fps_panel_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    FpsPanel *panels = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        panels[i] = (FpsPanel){ .interval = BOX_FPS_INTERVAL };
    }
}

/** Construct LoadPanel: closed, showing new samples every BOX_FPS_INTERVAL.
 *
 * @param ptr The panels
 * @param count Number of panels
 * @param ti Type info, unused
 */
static void box_fps_load_panel_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    LoadPanel *panels = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        panels[i] = (LoadPanel){ .interval = BOX_FPS_INTERVAL };
    }
}

/** Free the panel state when the world is deleted.
 *
 * @param world The world
 * @param ctx The panel state
 */
static void box_fps_free(
    ecs_world_t *world,
    void *ctx)
{
    (void)world;
    ecs_os_free(ctx);
}

/** Export a color to the script as a constant of the module.
 *
 * @param world The world
 * @param module The box.fps module
 * @param name Name of the constant
 * @param color The color
 */
static void box_fps_export_color(
    ecs_world_t *world,
    ecs_entity_t module,
    const char *name,
    rgb color)
{
    Rgb value = { color.r, color.g, color.b };
    ecs_const_var(world, {
        .name = name,
        .parent = module,
        .type = ecs_id(Rgb),
        .value = &value
    });
}

/** Export a number of milliseconds to the script as a constant of the module.
 *
 * @param world The world
 * @param module The box.fps module
 * @param name Name of the constant
 * @param ms The milliseconds
 */
static void box_fps_export_ms(
    ecs_world_t *world,
    ecs_entity_t module,
    const char *name,
    double ms)
{
    ecs_const_var(world, {
        .name = name,
        .parent = module,
        .type = ecs_id(ecs_f64_t),
        .value = &ms
    });
}

void BoxFpsImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, BoxFps);
    ECS_IMPORT(world, BoxTypes);
    ECS_IMPORT(world, BoxTransform);
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxCamera);
    ECS_IMPORT(world, BoxSurface);
    ECS_IMPORT(world, BoxView);
    ECS_IMPORT(world, BoxMaterial);
    ECS_IMPORT(world, BoxLayout);
    ECS_IMPORT(world, BoxText);
    ECS_IMPORT(world, BoxApp);
    ECS_IMPORT(world, BoxUi);
    ECS_IMPORT(world, BoxSpatial);
    ECS_IMPORT(world, BoxTask);
    ECS_IMPORT(world, BoxRender);

    ecs_set_name_prefix(world, "Fps");
    ECS_META_COMPONENT(world, FpsPanel);
    ECS_META_COMPONENT(world, FpsSummary);
    ecs_set_name_prefix(world, NULL);
    ECS_META_COMPONENT(world, LoadPanel);
    ECS_META_COMPONENT(world, LoadSamples);
    ECS_META_COMPONENT(world, LoadStat);
    ECS_META_COMPONENT(world, LoadSummary);
    ECS_META_COMPONENT(world, GpuPanel);
    ECS_META_COMPONENT(world, GpuSceneStats);
    ECS_META_COMPONENT(world, GpuCommandStats);
    ECS_META_COMPONENT(world, GpuPacketStats);
    ECS_META_COMPONENT(world, GpuShadowStats);
    ECS_META_COMPONENT(world, GpuTextureGraphStats);
    ECS_META_COMPONENT(world, GpuMeshGraphStats);
    ECS_META_COMPONENT(world, GpuMemoryStats);
    ECS_META_COMPONENT(world, GpuGrassLevel);
    ECS_META_COMPONENT(world, GpuGrassStats);
    ECS_META_COMPONENT(world, GpuTimeStats);
    ECS_META_COMPONENT(world, GpuStats);
    ecs_set_hooks(world, FpsPanel, { .ctor = box_fps_panel_ctor });
    ecs_set_hooks(world, FpsSummary, { .ctor = flecs_default_ctor });
    ecs_set_hooks(world, LoadPanel, { .ctor = box_fps_load_panel_ctor });
    ecs_set_hooks(world, LoadSamples, { .ctor = flecs_default_ctor });
    ecs_set_hooks(world, LoadSummary, { .ctor = flecs_default_ctor });

    ecs_entity_t module = ecs_id(BoxFps);
    box_fps_export_color(world, module, "green", BOX_FPS_GREEN);
    box_fps_export_color(world, module, "yellow", BOX_FPS_YELLOW);
    box_fps_export_color(world, module, "red", BOX_FPS_RED);
    box_fps_export_ms(world, module, "fast_ms", BOX_FPS_FAST_MS);
    box_fps_export_ms(world, module, "slow_ms", BOX_FPS_SLOW_MS);

    box_fps_t *fps = ecs_os_calloc_t(box_fps_t);
    int32_t i;
    fps->fps.name = "panel";
    fps->fps.tmpl = BOX_FPS_TEMPLATE;
    fps->fps.chart_count = 1;
    fps->fps.charts[0].path = BOX_FPS_CHART_BARS;
    fps->load.name = "load";
    fps->load.tmpl = BOX_LOAD_TEMPLATE;
    fps->load.chart_count = BOX_LOAD_ROWS;
    for (i = 0; i < BOX_LOAD_ROWS; i ++) {
        fps->load.charts[i].path = box_load_bars[i];
    }

    fps->gpu.name = "gpu";
    fps->gpu.tmpl = BOX_GPU_TEMPLATE;
    fps->overlay = ecs_entity(world, { .name = "overlay" });
    ecs_set(world, fps->overlay, Overlay, {
        .scope = ECS_CONST_CAST(char*, BOX_FPS_SCOPE),
        .script = ECS_CONST_CAST(char*, BOX_FPS_SCRIPT_PATH),
        .layout = {
            .direction = DirectionColumn,
            .padding = { BOX_FPS_MARGIN, BOX_FPS_MARGIN, BOX_FPS_MARGIN, BOX_FPS_MARGIN },
            .spacing = BOX_FPS_MARGIN,
            .h = AlignRight,
            .v = VAlignTop
        },
        .order = BOX_VIEW_ORDER_FPS,
        .pass_through = true
    });

    ecs_atfini(world, box_fps_free, fps);
    ecs_singleton_add(world, FpsPanel);
    ecs_singleton_set(world, FpsSummary, {0});
    ecs_singleton_add(world, LoadPanel);
    ecs_singleton_add(world, LoadSamples);
    ecs_singleton_set(world, LoadSummary, {0});
    fps->dirty = true;
    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "OverlayOnSet" }),
        .query.terms = {{
            .id = ecs_id(OverlayStatus),
            .src.id = fps->overlay,
            .inout = EcsInOutNone
        }},
        .events = { EcsOnSet },
        .callback = box_fps_overlay_on_set,
        .ctx = fps
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "PanelOnSet" }),
        .query.terms = {{
            .id = ecs_id(FpsPanel),
            .src.id = ecs_id(FpsPanel),
            .inout = EcsInOutNone
        }},
        .events = { EcsOnSet, EcsOnRemove },
        .callback = box_fps_panel_on_set,
        .ctx = fps
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "LoadPanelOnSet" }),
        .query.terms = {{
            .id = ecs_id(LoadPanel),
            .src.id = ecs_id(LoadPanel),
            .inout = EcsInOutNone
        }},
        .events = { EcsOnSet, EcsOnRemove },
        .callback = box_fps_panel_on_set,
        .ctx = fps
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "GpuPanelOnSet" }),
        .query.terms = {{
            .id = ecs_id(GpuPanel),
            .src.id = ecs_id(GpuPanel),
            .inout = EcsInOutNone
        }},
        .events = { EcsOnSet, EcsOnRemove },
        .callback = box_fps_panel_on_set,
        .ctx = fps
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "SamplesOnSet" }),
        .query.terms = {{
            .id = ecs_id(FrameSamples),
            .src.id = ecs_id(FrameSamples),
            .inout = EcsInOutNone
        }},
        .events = { EcsOnSet },
        .callback = box_fps_samples_on_set,
        .ctx = fps
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "LoadSamplesOnSet" }),
        .query.terms = {{
            .id = ecs_id(LoadSamples),
            .src.id = ecs_id(LoadSamples),
            .inout = EcsInOutNone
        }},
        .events = { EcsOnSet },
        .callback = box_fps_load_on_set,
        .ctx = fps
    });

    box_fps_load_init(world);
    box_fps_gpu_init(world, module);

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "Update" }),
        .phase = EcsPostLoad,
        .run = BoxFpsUpdate,
        .ctx = fps,
        .immediate = true
    });
}
