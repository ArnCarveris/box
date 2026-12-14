/**
 * @file audio/analyze.h
 * @brief Analysis of recordings in plain C: a real FFT, K-weighting, loudness (EBU R128 /
 * ITU-R BS.1770), true peak, band energies, stereo, onsets, tails, clicks and pitch, and a
 * reader of WAV files. No Flecs and no platform code; the per sample loops do not allocate.
 *
 * The audio.analyze command prints the result; audio.plot, meter, diff and render reuse it.
 */

#ifndef BOX_AUDIO_ANALYZE_H
#define BOX_AUDIO_ANALYZE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Bands of the spectrum: sub, low, low-mid, mid, presence, brilliance and air */
#define BOX_AUDIO_ANALYZE_BANDS (7)

/** Onsets kept in a result; more are counted only */
#define BOX_AUDIO_ANALYZE_ONSETS (16)

/** Discontinuities kept in a result; more are counted only */
#define BOX_AUDIO_ANALYZE_JUMPS (8)

/** Floor of every level in dB: a level at or below it is silence, -inf in a report */
#define BOX_AUDIO_ANALYZE_FLOOR (-150.0f)

/** Size of the FFT of the spectrum, 8192 samples */
#define BOX_AUDIO_ANALYZE_FFT (8192)

/** Level a first or last sample must reach to be a click, in dBFS */
#define BOX_AUDIO_ANALYZE_CLICK_DB (-40.0f)

/** Level below which a sample is silence for the leading and trailing silence, in dBFS */
#define BOX_AUDIO_ANALYZE_SILENCE_DB (-60.0f)

/** Absolute gate of the integrated loudness of BS.1770, in LUFS */
#define BOX_AUDIO_LOUDNESS_GATE (-70.0f)

/** Relative gate of the integrated loudness of BS.1770, in LU under the loudness of the
 * blocks over the absolute gate */
#define BOX_AUDIO_LOUDNESS_RELATIVE (10.0f)

/** Relative gate of the loudness range of EBU Tech 3342, in LU */
#define BOX_AUDIO_LOUDNESS_RANGE_RELATIVE (20.0f)

/** Hops of a second of a loudness accumulator, a hop of 10 ms */
#define BOX_AUDIO_LOUDNESS_HOPS_PER_S (100)

/** Hops of a gating block of 400 ms, the window of the momentary loudness */
#define BOX_AUDIO_LOUDNESS_BLOCK_HOPS (40)

/** Hops of the step of the gating blocks and the short-term windows, 100 ms */
#define BOX_AUDIO_LOUDNESS_STEP_HOPS (10)

/** Hops of a short-term window of 3 s */
#define BOX_AUDIO_LOUDNESS_SHORT_HOPS (300)

/** Id of the WAV chunk of a capture of a song: its start beat, tempo and bar length */
#define BOX_AUDIO_WAV_SONG_CHUNK "bxsg"

/** Bytes of the data of the song chunk: a double and two floats, little endian */
#define BOX_AUDIO_WAV_SONG_BYTES (16)

/** Where a capture of a song started, as it is stored in its WAV file */
typedef struct box_audio_wav_song_t {
    double start_beat;      /**< Beat of the transport at the first frame */
    float tempo;            /**< Quarter notes per minute at the first frame */
    float bar_beats;        /**< Beats of a bar, beats_per_bar * 4 / beat_unit */
} box_audio_wav_song_t;

/** A WAV file read into float frames */
typedef struct box_audio_wav_t {
    float *data;            /**< Interleaved frames, freed with box_audio_wav_fini */
    int32_t frames;         /**< Number of frames */
    int32_t channels;       /**< 1 or 2 */
    float sample_rate;      /**< Frames per second */
    bool has_song;          /**< Whether the file has a song chunk */
    box_audio_wav_song_t song; /**< The song chunk, when has_song */
} box_audio_wav_t;

/** A bar of a capture of a song within a span of its WAV */
typedef struct box_audio_wav_bar_t {
    int32_t start;          /**< First frame of the bar in the span */
    int32_t end;            /**< Frame after the bar in the span */
    int64_t number;         /**< Number of the bar, from 1 */
    bool partial;           /**< Whether the span holds only a part of the bar */
} box_audio_wav_bar_t;

/** A real FFT of a power of two size, with its tables */
typedef struct box_audio_fft_t {
    int32_t size;           /**< Real samples in, size / 2 + 1 bins out */
    float *cos;             /**< Twiddles of the half size complex FFT, then of the split */
    float *sin;             /**< Sines that go with cos */
    int32_t *rev;           /**< Bit reversed index of the half size complex FFT */
    float *re;              /**< Scratch of the half size complex FFT */
    float *im;              /**< Scratch of the half size complex FFT */
} box_audio_fft_t;

/** The scratch of a spectrum: an FFT, its window and the summed power per bin */
typedef struct box_audio_spectrum_t {
    box_audio_fft_t fft;    /**< The FFT */
    float *window;          /**< Hann window of the size of the FFT */
    float *frame;           /**< Windowed samples */
    float *re;              /**< Real parts of the bins */
    float *im;              /**< Imaginary parts of the bins */
    double *power;          /**< Power per bin summed over the frames and channels */
} box_audio_spectrum_t;

/** A biquad in direct form 1, in double */
typedef struct box_audio_biquad_t {
    double b0;              /**< Feed forward coefficient of x[n] */
    double b1;              /**< Feed forward coefficient of x[n-1] */
    double b2;              /**< Feed forward coefficient of x[n-2] */
    double a1;              /**< Feedback coefficient of y[n-1] */
    double a2;              /**< Feedback coefficient of y[n-2] */
    double x1;              /**< x[n-1] */
    double x2;              /**< x[n-2] */
    double y1;              /**< y[n-1] */
    double y2;              /**< y[n-2] */
} box_audio_biquad_t;

/** The K-weighting of BS.1770 of one channel: a high shelf and a high pass */
typedef struct box_audio_kweight_t {
    box_audio_biquad_t shelf; /**< The pre-filter, +4 dB above about 1.5 kHz */
    box_audio_biquad_t high_pass; /**< The RLB high pass at about 38 Hz */
} box_audio_kweight_t;

/** An onset: where a sound starts */
typedef struct box_audio_onset_t {
    float time;             /**< Seconds from the start of the span */
    float strength;         /**< Rise of the level in dB */
} box_audio_onset_t;

/** A discontinuity: a sample step far above the local slope */
typedef struct box_audio_jump_t {
    float time;             /**< Seconds from the start of the span */
    float size;             /**< Size of the step in dBFS */
} box_audio_jump_t;

/** The analysis of a recording. Levels are in dB, at least BOX_AUDIO_ANALYZE_FLOOR. */
typedef struct box_audio_analysis_t {
    int32_t frames;         /**< Frames analyzed */
    int32_t channels;       /**< 1 or 2 */
    float sample_rate;      /**< Frames per second */
    float integrated;       /**< Integrated loudness in LUFS */
    float range;            /**< Loudness range in LU */
    float short_term_max;   /**< Highest short-term (3 s) loudness in LUFS */
    float momentary_max;    /**< Highest momentary (400 ms) loudness in LUFS */
    float sample_peak;      /**< Highest absolute sample in dBFS */
    float true_peak;        /**< Highest absolute sample, 4x oversampled, in dBFS */
    float rms;              /**< RMS of every sample in dBFS */
    float crest;            /**< Sample peak over RMS in dB */
    int32_t clipped;        /**< Samples at full scale next to another one, or above it */
    float dc[2];            /**< Mean of each channel, full scale is 1 */
    float bands[BOX_AUDIO_ANALYZE_BANDS]; /**< Energy per band in dB relative to the total */
    float centroid;         /**< Spectral centroid in Hz */
    float rolloff;          /**< Frequency below which 85% of the energy is, in Hz */
    float correlation;      /**< Correlation of left and right, -1..1; 1 for mono */
    float side_mid;         /**< Energy of the side over the mid in dB */
    float mono_loss;        /**< Loudness lost when summed to mono in dB, at most 100 */
    int32_t onset_count;    /**< Onsets found */
    box_audio_onset_t onsets[BOX_AUDIO_ANALYZE_ONSETS]; /**< The first onsets */
    float attack;           /**< 10% to 90% rise of the first onset in seconds, -1 for none */
    float tail;             /**< Seconds from the peak after the last onset to -60 dB below
                             *   it, -1 without onsets */
    bool tail_cut;          /**< The span ends before the tail falls 60 dB */
    float tail_drop;        /**< dB the tail fell by at the end of the span when cut */
    float tail_onset;       /**< Time of the last onset in seconds */
    float leading;          /**< Seconds before the first sample over -60 dBFS */
    float trailing;         /**< Seconds after the last sample over -60 dBFS */
    float first;            /**< Largest absolute first sample of the channels */
    float last;             /**< Largest absolute last sample of the channels */
    int32_t jump_count;     /**< Discontinuities found */
    box_audio_jump_t jumps[BOX_AUDIO_ANALYZE_JUMPS]; /**< The first discontinuities */
    bool pitched;           /**< Whether there is a stable pitch */
    float pitch;            /**< The fundamental in Hz, when pitched */
    float pitch_spread;     /**< Standard deviation of the pitch over the span in cents */
    float hnr;              /**< Harmonic to noise ratio in dB */
    float voiced;           /**< Fraction of the loud frames with a pitch, 0..1 */
} box_audio_analysis_t;

/** The loudness of BS.1770 measured as the frames come: the K-weighted squares summed over
 * the channels per hop of 10 ms, from which the gating blocks of 400 ms and
 * the short-term windows of 3 s, a step of 100 ms apart, and any window of hops are taken */
typedef struct box_audio_loudness_acc_t {
    box_audio_kweight_t k[2]; /**< K-weighting of the left and the right channel */
    int32_t channels;       /**< 1 or 2 */
    int32_t hop;            /**< Frames of a hop */
    double sum;             /**< K-weighted squares of the hop that fills */
    double filled;          /**< Frames in the hop that fills */
    double frames;          /**< Frames measured */
    double *hops;           /**< K-weighted squares of each full hop */
    int32_t hop_count;      /**< Full hops */
    int32_t hop_capacity;   /**< Hops hops holds room for */
} box_audio_loudness_acc_t;

/** The loudness of the frames of a loudness accumulator */
typedef struct box_audio_loudness_result_t {
    float integrated;       /**< Integrated loudness in LUFS */
    float momentary_max;    /**< Highest momentary (400 ms) loudness in LUFS */
    float short_term_max;   /**< Highest short-term (3 s) loudness in LUFS */
    float range;            /**< Loudness range (LRA) in LU */
} box_audio_loudness_result_t;

/** A part of a recording, such as a bar, with its loudness and bands */
typedef struct box_audio_analyze_segment_t {
    int32_t start;          /**< First frame */
    int32_t end;            /**< Frame after the last one */
    float loudness;         /**< Loudness of the part in LUFS, ungated */
    float bands[BOX_AUDIO_ANALYZE_BANDS]; /**< Energy per band in dB relative to the total */
} box_audio_analyze_segment_t;

/** Get the lowest frequency of a band.
 *
 * @param band The band, 0..BOX_AUDIO_ANALYZE_BANDS - 1
 * @return Its lowest frequency in Hz
 */
float box_audio_analyze_band_low(
    int32_t band);

/** Get the highest frequency of a band.
 *
 * @param band The band, 0..BOX_AUDIO_ANALYZE_BANDS - 1
 * @return Its highest frequency in Hz
 */
float box_audio_analyze_band_high(
    int32_t band);

/** Get the name of a band, such as "low-mid".
 *
 * @param band The band, 0..BOX_AUDIO_ANALYZE_BANDS - 1
 * @return Its name
 */
const char* box_audio_analyze_band_name(
    int32_t band);

/** Fill a periodic Hann window, the window of the spectrum of the analysis.
 *
 * @param window Receives size values
 * @param size Size of the window
 */
void box_audio_hann(
    float *window,
    int32_t size);

/** Set up a real FFT.
 *
 * @param fft The FFT
 * @param size Real samples, a power of two of at least 4
 * @return 0 on success, -1 for a bad size or out of memory
 */
int box_audio_fft_init(
    box_audio_fft_t *fft,
    int32_t size);

/** Free the tables of a real FFT.
 *
 * @param fft The FFT
 */
void box_audio_fft_fini(
    box_audio_fft_t *fft);

/** Transform real samples. Does not allocate.
 *
 * @param fft The FFT
 * @param in fft->size real samples
 * @param re Receives the real parts of the size / 2 + 1 bins
 * @param im Receives the imaginary parts of the size / 2 + 1 bins
 */
void box_audio_fft_real(
    box_audio_fft_t *fft,
    const float *in,
    float *re,
    float *im);

/** Set up the scratch of a spectrum, with no power summed.
 *
 * @param s The scratch
 * @param size Size of the FFT, a power of two
 * @return 0 on success, -1 when out of memory
 */
int box_audio_spectrum_init(
    box_audio_spectrum_t *s,
    int32_t size);

/** Free the scratch of a spectrum.
 *
 * @param s The scratch
 */
void box_audio_spectrum_fini(
    box_audio_spectrum_t *s);

/** Add the power per bin of a frame of every channel to s->power: width samples from start,
 * Hann windowed over width and zero padded to the size of the FFT. Samples outside 0..frames
 * are 0. Does not allocate.
 *
 * @param s The scratch
 * @param data Interleaved frames
 * @param frames Number of frames
 * @param channels Number of channels
 * @param start First frame, may be outside the frames
 * @param width Samples of the frame, at most the size of the FFT
 */
void box_audio_spectrum_add(
    box_audio_spectrum_t *s,
    const float *data,
    int64_t frames,
    int32_t channels,
    int64_t start,
    int32_t width);

/** Set up the K-weighting of BS.1770 for a sample rate.
 *
 * @param k The filter
 * @param sample_rate Frames per second
 */
void box_audio_kweight_init(
    box_audio_kweight_t *k,
    double sample_rate);

/** Filter a sample with the K-weighting.
 *
 * @param k The filter
 * @param x The sample
 * @return The weighted sample
 */
double box_audio_kweight(
    box_audio_kweight_t *k,
    double x);

/** Get the loudness of a mean square of K-weighted samples summed over the channels.
 *
 * @param power The sum over the channels of the mean squares
 * @return The loudness in LUFS, at least BOX_AUDIO_ANALYZE_FLOOR
 */
float box_audio_loudness(
    double power);

/** Set up a loudness accumulator.
 *
 * @param acc The accumulator
 * @param channels 1 or 2
 * @param sample_rate Frames per second
 */
void box_audio_loudness_acc_init(
    box_audio_loudness_acc_t *acc,
    int32_t channels,
    float sample_rate);

/** Measure a frame: K-weight its samples and add their squares. Grows the hops once per hop at
 * most, never per sample.
 *
 * @param acc The accumulator
 * @param left The left sample, or the only one
 * @param right The right sample, unused for mono
 * @param weighted Receives the K-weighted samples, NULL for none
 * @return The K-weighted squares of the frame summed over the channels
 */
double box_audio_loudness_acc_frame(
    box_audio_loudness_acc_t *acc,
    float left,
    float right,
    double *weighted);

/** Add frames that are K-weighted already, by the sum of their squares over the channels,
 * spread evenly over the frames.
 *
 * @param acc The accumulator
 * @param squares The K-weighted squares of the frames summed over the channels
 * @param frames Number of frames
 */
void box_audio_loudness_acc_power(
    box_audio_loudness_acc_t *acc,
    double squares,
    double frames);

/** Get the K-weighted power of a window of hops: their squares over their frames. A window
 * that reaches past the full hops takes the hop that fills.
 *
 * @param acc The accumulator
 * @param first First hop
 * @param count Hops of the window
 * @return The power, as box_audio_loudness takes it
 */
double box_audio_loudness_acc_window(
    const box_audio_loudness_acc_t *acc,
    int32_t first,
    int32_t count);

/** Get the loudness of the frames measured: the integrated loudness of the gating blocks over
 * the absolute gate of BOX_AUDIO_LOUDNESS_GATE and over the relative gate of
 * BOX_AUDIO_LOUDNESS_RELATIVE under their mean, the momentary and short-term maxima and the
 * loudness range. Frames shorter than a block or a window are one block or window.
 *
 * @param acc The accumulator
 * @param out Receives the loudness, BOX_AUDIO_ANALYZE_FLOOR and a range of 0 for silence
 * @return 0 on success, -1 when out of memory
 */
int box_audio_loudness_acc_get(
    const box_audio_loudness_acc_t *acc,
    box_audio_loudness_result_t *out);

/** Free the hops of a loudness accumulator.
 *
 * @param acc The accumulator
 */
void box_audio_loudness_acc_fini(
    box_audio_loudness_acc_t *acc);

/** Analyze interleaved frames.
 *
 * @param data Interleaved frames
 * @param frames Number of frames, at least 1
 * @param channels 1 or 2
 * @param sample_rate Frames per second
 * @param out Receives the analysis
 * @return 0 on success, -1 for bad arguments or out of memory
 */
int box_audio_analyze(
    const float *data,
    int32_t frames,
    int32_t channels,
    float sample_rate,
    box_audio_analysis_t *out);

/** Measure the loudness and the bands of parts of a recording.
 *
 * @param data Interleaved frames
 * @param frames Number of frames
 * @param channels 1 or 2
 * @param sample_rate Frames per second
 * @param segments The parts, start and end set by the caller, the rest receives the measures
 * @param count Number of parts
 * @return 0 on success, -1 for bad arguments or out of memory
 */
int box_audio_analyze_segments(
    const float *data,
    int32_t frames,
    int32_t channels,
    float sample_rate,
    box_audio_analyze_segment_t *segments,
    int32_t count);

/** Get the name and the cents of the note nearest to a frequency, A4 at 440 Hz.
 *
 * @param hz The frequency
 * @param name Receives the name and octave, such as "A4", at least 8 bytes
 * @return The cents from the note, -50..50
 */
float box_audio_note_name(
    float hz,
    char *name);

/** Read a WAV file in memory: PCM of 8, 16, 24 or 32 bits or float of 32 or 64 bits, with
 * 1 or 2 channels, and the song chunk of a capture.
 *
 * @param bytes The file
 * @param size Bytes of the file
 * @param out Receives the frames
 * @return NULL on success, else why it cannot be read: "not a WAV file", "unsupported WAV
 * format: ..." or "no samples"
 */
const char* box_audio_wav_read(
    const uint8_t *bytes,
    size_t size,
    box_audio_wav_t *out);

/** Free the frames of a WAV file.
 *
 * @param wav The file
 */
void box_audio_wav_fini(
    box_audio_wav_t *wav);

/** Cut the span of seconds from..to out of a WAV, rounded to frames.
 *
 * @param wav The WAV
 * @param from First second
 * @param to Last second, below 0 for the end, receives it clamped to the length
 * @param start Receives the first frame
 * @param end Receives the frame after the span
 * @return Whether the span holds a frame
 */
bool box_audio_wav_span(
    const box_audio_wav_t *wav,
    double from,
    double *to,
    int32_t *start,
    int32_t *end);

/** Find the bars of a span of a capture of a song from the beat and tempo it started at.
 * Bars that hold no frame of the span are left out.
 *
 * @param song The song chunk
 * @param sample_rate Frames per second
 * @param start First frame of the span in its WAV
 * @param frames Frames of the span
 * @param bars Receives the bars
 * @param max Bars that fit in bars
 * @param more Receives the bars of the span past those found
 * @return The bars found
 */
int32_t box_audio_wav_bars(
    const box_audio_wav_song_t *song,
    float sample_rate,
    int32_t start,
    int32_t frames,
    box_audio_wav_bar_t *bars,
    int32_t max,
    int64_t *more);

#ifdef __cplusplus
}
#endif

#endif
