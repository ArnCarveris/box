/**
 * @file app/stats.c
 * @brief Distribution of a series of samples, as the timed runs of box report it.
 */

#include "stats.h"
#include <math.h>
#include <stdlib.h>

/** Order two samples for qsort.
 *
 * @param a The first sample
 * @param b The second sample
 * @return Negative when a is smaller, positive when larger, 0 when equal
 */
static int box_series_compare(
    const void *a,
    const void *b)
{
    double x = *(const double*)a, y = *(const double*)b;

    return (x > y) - (x < y);
}

/** Get a percentile of sorted samples by the nearest rank.
 *
 * @param sorted The samples, smallest first
 * @param count Number of samples, at least 1
 * @param percentile The percentile, 0 to 100
 * @return The sample at the percentile
 */
static double box_series_percentile(
    const double *sorted,
    int32_t count,
    double percentile)
{
    int32_t rank = (int32_t)ceil(percentile / 100.0 * (double)count);
    rank = rank < 1 ? 1 : (rank > count ? count : rank);

    return sorted[rank - 1];
}

void box_series_sort(
    double *values,
    int32_t count)
{
    if (count > 1) {
        qsort(values, (size_t)count, sizeof(double), box_series_compare);
    }
}

void box_series_stats(
    const double *values,
    int32_t count,
    box_series_stats_t *stats)
{
    double *sorted = NULL;
    double sum = 0;
    *stats = (box_series_stats_t){0};
    if (count <= 0) {
        goto done;
    }

    sorted = ecs_os_memdup_n(values, double, count);
    box_series_sort(sorted, count);
    for (int32_t i = 0; i < count; i ++) {
        sum += sorted[i];
    }

    stats->min = sorted[0];
    stats->max = sorted[count - 1];
    stats->mean = sum / (double)count;
    stats->p50 = box_series_percentile(sorted, count, 50);
    stats->p75 = box_series_percentile(sorted, count, 75);
    stats->p90 = box_series_percentile(sorted, count, 90);
    stats->p95 = box_series_percentile(sorted, count, 95);
    stats->p99 = box_series_percentile(sorted, count, 99);
done:
    ecs_os_free(sorted);
}
