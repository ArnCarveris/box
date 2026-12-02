/**
 * @file app/stats.h
 * @brief Distribution of a series of samples, as the timed runs of box report it.
 */

#ifndef BOX_APP_STATS_H
#define BOX_APP_STATS_H

#include <box.h>

/** Distribution of a series of samples, percentiles by the nearest rank */
typedef struct box_series_stats_t {
    double min;   /**< Smallest sample */
    double mean;  /**< Mean of the samples */
    double p50;   /**< Median */
    double p75;   /**< 75th percentile */
    double p90;   /**< 90th percentile */
    double p95;   /**< 95th percentile */
    double p99;   /**< 99th percentile */
    double max;   /**< Largest sample */
} box_series_stats_t;

/** Sort samples, smallest first.
 *
 * @param values The samples
 * @param count Number of samples
 */
void box_series_sort(
    double *values,
    int32_t count);

/** Compute the distribution of a series of samples.
 *
 * @param values The samples, which are not changed
 * @param count Number of samples
 * @param stats The distribution to fill, zero when there are no samples
 */
void box_series_stats(
    const double *values,
    int32_t count,
    box_series_stats_t *stats);

#endif
