/**
 * @file audio/module.h
 * @brief The state of the box.audio module, which holds the states of its subsystems, and the
 * functions of its buses, meters, synths, wavetables and listener.
 */

#ifndef BOX_AUDIO_MODULE_H
#define BOX_AUDIO_MODULE_H

#include <box.h>
#include "../jobs/jobs.h"
#include "../portal/portal.h"
#include "output.h"
#include "analyze.h"
#include "meter_span.h"
#include "timeline.h"
#include "voices.h"
#include "sound.h"
#include "effects.h"
#include "modulators.h"
#include "automation.h"
#include "sequencer.h"
#include "song.h"

/** Bytes the module reserves in its batch before it writes a command, room for the largest,
 * a synth patch of BOX_AUDIO_SYNTH_LAYERS layers and its LFOs */
#define BOX_AUDIO_COMMAND_RESERVE (2048)

/** What box.audio sent for a bus */
typedef struct AudioBusState {
    uint8_t index;          /**< Index of the bus in the core, 0 when it has none */
    bool sent;              /**< The parameters were sent to the output */
    ecs_entity_t output;    /**< AudioBus.output the order was compiled with */
    ecs_entity_t sends[BOX_AUDIO_SENDS]; /**< Bus of each AudioBus.sends the order was
                             *   compiled with, 0 for none */
    uint8_t pre_fader;      /**< Pre-fader sends the order was compiled with, bit j for send j */
    float volume;           /**< Volume sent */
    float pan;              /**< Pan sent */
    float width;            /**< Width sent */
    bool mute;              /**< Mute sent, a Disabled bus and the solo included */
    float send_level[BOX_AUDIO_SENDS]; /**< Send levels sent */
    bool sends_refused;     /**< The error of too many sends was logged */
} AudioBusState;

/** What box.audio compiled for a SynthSound */
typedef struct AudioSynth {
    box_audio_synth_patch_t patch;  /**< The patch of the last compile, the sound ids of its
                                     *   wavetables those of the current output */
    bool compiled;          /**< The patch holds the components; false once one changed */
    bool pending;           /**< The patch changed since it was last sent */
    uint32_t table_layers;  /**< Bit of each SynthWavetable layer of the patch */
    ecs_entity_t tables[BOX_AUDIO_SYNTH_LAYERS]; /**< SynthTable.table of each wavetable
                                     *   layer, 0 for none */
} AudioSynth;

/** The table box.audio built for a Wavetable and what it sent of it */
typedef struct AudioWavetable {
    box_audio_buffer_t *table; /**< The built table, kept for the next output, NULL until
                             *   built or when its sound makes none */
    int32_t table_frames;   /**< Frames of the built table */
    bool built;             /**< The table was built, also when it makes none */
    bool building;          /**< A build of the table is in flight on box.jobs */
    uint32_t revision;      /**< Stamp of the last build submitted, which its result must
                             *   carry to be kept; 0 before the first */
    uint32_t id;            /**< Sound id of the table in the core, 0 when not sent */
    bool sent;              /**< The table was handed to the output, or it has none to
                             *   hand */
    int32_t frames;         /**< Frames of the table sent, 0 while it has none */
    bool logged;            /**< The error or the warning of its sound was logged */
} AudioWavetable;

/** Samples per frame of the sound of a Wavetable: the default and the limits */
#define BOX_AUDIO_WAVETABLE_FRAME_SIZE 2048
#define BOX_AUDIO_WAVETABLE_FRAME_SIZE_MIN 64
#define BOX_AUDIO_WAVETABLE_FRAME_SIZE_MAX 4096

extern ECS_COMPONENT_DECLARE(AudioSynth);
extern ECS_COMPONENT_DECLARE(AudioWavetable);
extern ECS_COMPONENT_DECLARE(AudioBusState);

/** The listener the spatial sources are heard from */
typedef struct box_audio_listener_t {
    ecs_entity_t entity;    /**< Entity that listens, 0 for none */
    WorldTransform t;       /**< Its world transform, identity without a listener */
} box_audio_listener_t;

/** What the listener hears of the sectors of its scene (sectors.c) */
typedef struct box_audio_sectors_t {
    const box_portal_index_t *index; /**< The portal index, NULL without a listener or without
                             *   sectors in its scene */
    int32_t builds;         /**< builds of the index the paths were found in */
    box_portal_paths_t paths; /**< The ways from the listener through the portals */
    ecs_vec_t last;         /**< box_portal_step_t, the steps of the paths of the last frame */
    ecs_vec_t place;        /**< bool per sector, whether the place of the sector of the listener
                             *   holds it (box_portal_place) */
} box_audio_sectors_t;

/** Counters of the module, for the tests */
typedef struct box_audio_module_stats_t {
    int64_t batches;        /**< Batches handed to an output */
    int64_t commands;       /**< Commands written */
    int64_t bytes;          /**< Bytes of the batches */
    int64_t orders;         /**< ORDER commands written */
    int64_t cycles;         /**< Compiles that found a cycle */
    int64_t dropped;        /**< Plays dropped before a gesture */
    int64_t spatial_updates; /**< Spatial sources and plays whose gain was computed */
    int64_t out_of_range;   /**< Spatial plays that did not start beyond max_distance */
    int64_t effects;        /**< EFFECT commands written */
    int64_t not_ready;      /**< Plays dropped while their sound file loaded */
    int64_t decodes;        /**< Decodes of sound files submitted */
    int64_t music_starts;   /**< Voices of streams started */
    int64_t synths;         /**< Compiles of synth sounds */
    int64_t notes;          /**< Notes of instruments sent */
} box_audio_module_stats_t;

/** A capture that waits for its frames */
typedef struct box_audio_capture_job_t {
    float seconds;          /**< Seconds to record */
    char *path;             /**< File to write, NULL when no capture waits */
    bool started;           /**< The output records it */
    bool has_song;          /**< Whether it started while a song played */
    box_audio_wav_song_t song; /**< The beat and tempo it started at, when has_song */
} box_audio_capture_job_t;

/** Slices of output the window of a meter keeps, one per frame that rendered: at 60 frames
 * per second over a second, so the window of BOX_AUDIO_METER_WINDOW is full up to 200 */
#define BOX_AUDIO_METER_SLICES 64

/** The sums of squares of a bus over the frames of one frame of the module */
typedef struct box_audio_meter_slice_t {
    double square_left;     /**< Sum of the squares of the left samples */
    double square_right;    /**< Sum of the squares of the right samples */
    uint32_t frames;        /**< Frames of the sums */
} box_audio_meter_slice_t;

/** The levels of a bus index, which the module keeps for every bus and writes into the
 * AudioMeter of its entity when it has one */
typedef struct box_audio_meter_window_t {
    ecs_entity_t entity;    /**< Bus entity of the index the window measures; another one
                             *   starts it over */
    box_audio_meter_slice_t slices[BOX_AUDIO_METER_SLICES]; /**< Newest at head */
    int32_t head;           /**< Slice written last */
    int32_t count;          /**< Slices that hold frames */
    float peak_left;        /**< Left peak of the last frame */
    float peak_right;       /**< Right peak of the last frame */
    float rms_left;         /**< Left RMS over the window */
    float rms_right;        /**< Right RMS over the window */
} box_audio_meter_window_t;

/** Channels a measurement over a span follows: every bus and the master */
#define BOX_AUDIO_METER_JOB_MAX (BOX_AUDIO_BUS_MAX + 1)

/** Longest measurement over a span in seconds */
#define BOX_AUDIO_METER_JOB_SECONDS (600.0)

/** A measurement of the levels of channels over a span of the output, for the audio meter
 * command: it reads the meters the module takes once per frame, turns on the loudness meters
 * of its buses in the core while it runs and leaves the AudioMeter of the entities alone */
typedef struct box_audio_meter_job_t {
    bool running;           /**< It measures */
    bool done;              /**< It measured its span and waits to be read */
    double target;          /**< Frames of output to measure */
    double frames;          /**< Frames of output measured */
    float sample_rate;      /**< Frames per second of the output */
    int32_t skip;           /**< Reads of the meters to skip before the span starts, so the
                             *   loudness meters and a seek apply first */
    int32_t count;          /**< Channels, the master last */
    bool master_listed;     /**< The master was asked for, it is measured anyway for the
                             *   limiter */
    ecs_entity_t channels[BOX_AUDIO_METER_JOB_MAX]; /**< The channels, the master last */
    box_audio_span_level_t levels[BOX_AUDIO_METER_JOB_MAX]; /**< Levels of each channel */
    bool lost[BOX_AUDIO_METER_JOB_MAX]; /**< The channel lost its bus index during the span */
    ecs_entity_t effects[BOX_AUDIO_EFFECT_MAX]; /**< Effect measured in each slot, 0 for none */
    box_audio_span_reduction_t reduction[BOX_AUDIO_EFFECT_MAX]; /**< Reduction of each slot */
    float limiter;          /**< Largest gain reduction of the limiter of the master in dB */
    int32_t stalls;         /**< Reads during which the output did not run */
    uint64_t loudness;      /**< Bus indices whose loudness meter is on in the core */
} box_audio_meter_job_t;

/** The state of the module in a world */
struct box_audio_module_t {
    ecs_query_t *buses;           /**< AudioBus, disabled ones included */
    ecs_query_t *sources;         /**< AudioSource, disabled ones included, change detected */
    ecs_query_t *listeners;       /**< AudioListener with WorldTransform */
    ecs_query_t *views;           /**< Enabled views, for a camera that listens */
    ecs_query_t *sounds;          /**< AudioPcm */
    ecs_query_t *synths;          /**< SynthSound, prefabs included */
    ecs_query_t *wavetables;      /**< Wavetable, prefabs included */
    ecs_query_t *meter_query;     /**< AudioMeter, disabled entities included */
    ecs_query_t *emitters;        /**< AudioEmitter with its state, disabled ones included */
    box_audio_meter_window_t meters[BOX_AUDIO_BUS_MAX]; /**< Levels of each bus index */
    float reduction[BOX_AUDIO_EFFECT_MAX]; /**< Gain reduction of each effect slot in the last
                                   *   frame, dB */
    box_audio_slots_t effect_pool; /**< The owners of the effect slots of the core */
    box_audio_effect_sent_t effects[BOX_AUDIO_EFFECT_MAX]; /**< What each effect slot of the
                                   *   core got */
    bool effect_beat;             /**< An effect of this frame reads the beat clock of the
                                   *   core: a pattern gate or a beat repeat */
    uint32_t serial;              /**< Serial of the output the state was sent to */
    box_audio_writer_t writer;    /**< The batch of the frame, grown as needed */
    uint32_t next_voice;          /**< Next voice handle */
    uint8_t sound_used[BOX_AUDIO_SOUND_MAX];   /**< Sound ids in use in the core */
    ecs_entity_t bus_entity[BOX_AUDIO_BUS_MAX]; /**< Entity of each bus index, 0 for free */
    uint64_t bus_freed;           /**< Bus indices freed this frame, not reused before next */
    ecs_entity_t master;          /**< box.audio.master, whose AudioBus sets bus 0 */
    uint8_t route_out[BOX_AUDIO_BUS_MAX]; /**< Output of each bus index at the last compile,
                                   *   cycles included, 0 for the master */
    uint8_t route_sends[BOX_AUDIO_BUS_MAX][BOX_AUDIO_SENDS]; /**< Sends of each bus index at
                                   *   the last compile, BOX_AUDIO_BUS_NONE for none */
    ecs_entity_t sidechains[BOX_AUDIO_BUS_MAX][BOX_AUDIO_EFFECT_SLOTS]; /**< Sidechain of the
                                   *   Compressor, or modulator of the Vocoder, in each insert
                                   *   slot of each bus index at the last compile, 0 for none */
    ecs_entity_t sidechain_refused[BOX_AUDIO_BUS_MAX][BOX_AUDIO_EFFECT_SLOTS]; /**< Sidechain
                                   *   whose cycle was logged for each insert slot, 0 for none */
    uint8_t keys[BOX_AUDIO_BUS_MAX][BOX_AUDIO_EFFECT_SLOTS]; /**< Key bus of the compressor or
                                   *   the vocoder in each insert slot of each bus index,
                                   *   BOX_AUDIO_BUS_NONE for none */
    int32_t sidechain_count;      /**< Insert slots with a sidechain at the last compile */
    bool sidechains_dirty;        /**< A Compressor, Vocoder, AudioBus or effect component
                                   *   changed since the last sidechain check */
    uint64_t solo;                /**< Bus indices soloed this frame */
    uint64_t solo_safe;           /**< Bus indices of returns and SFX buses this frame */
    uint64_t audible;             /**< Bus indices the solo keeps, all when none is soloed */
    bool order_dirty;             /**< The buses or their routes changed */
    bool bus_overflow;            /**< The error of too many buses was logged */
    bool sound_overflow;          /**< The error of too many sounds was logged */
    uint8_t order[BOX_AUDIO_BUS_MAX]; /**< Bus indices of the last valid order, master last */
    int32_t order_count;          /**< Buses in order */
    box_audio_voices_t voices;    /**< The voice handles of the sources, of the plays the
                                   *   timeline scheduled and of the sequencer */
    ecs_vec_t oneshots;           /**< box_audio_oneshot_t, in no order */
    ecs_map_t oneshot_index;      /**< Voice handle to the index of its one shot */
    uint64_t oneshot_age;         /**< Stamp of the last one shot added */
    ecs_vec_t plays;              /**< box_audio_play_t */
    ecs_vec_t notes;              /**< box_audio_note_t */
    ecs_vec_t stops;              /**< uint32_t voice handles of deleted sources */
    ecs_vec_t releases;           /**< uint32_t sound ids */
    ecs_vec_t moved;              /**< ecs_entity_t spatial sources whose static transform moved */
    ecs_vec_t fades;              /**< uint32_t ids of deleted sounds whose one shots fade */
    ecs_vec_t samples;            /**< box_audio_sample_t*, the decoded sound files */
    uint64_t next_sample;         /**< Key of the next sample */
    box_job_group_t decodes;      /**< Job group of the sound and stream decodes */
    box_job_group_t tables;       /**< Job group of the wavetable builds */
    uint32_t table_revision;      /**< Stamp of the last wavetable build submitted */
    ecs_query_t *sample_users;    /**< AudioSample, to update the status of its entities */
    ecs_vec_t music;              /**< box_audio_music_t*, the streams, retired ones included */
    uint64_t next_music;          /**< Key of the next stream */
    box_audio_music_t *music_active; /**< The stream of an entity, the one that may play */
    AudioSettings settings;       /**< Settings sent */
    bool settings_sent;           /**< settings holds what the output has */
    AudioBus master_bus;          /**< AudioBus of the master sent, its sends left empty */
    int64_t voices_stolen;        /**< Steals the core reported */
    int64_t voices_refused;       /**< Refusals the core reported */
    box_audio_capture_job_t capture; /**< The capture that waits */
    box_audio_meter_job_t meter_job; /**< The measurement over a span of the audio meter
                                   *   command */
    box_audio_listener_t listener;   /**< The listener of the last frame */
    box_audio_sectors_t sectors;     /**< What it hears of the sectors of its scene */
    box_audio_timeline_t timeline;   /**< The timeline of the Transport */
    box_audio_sequencer_t sequencer; /**< The tracks of the timeline */
    box_audio_automation_t automation; /**< The automation lanes of the timeline */
    box_audio_modulators_t modulators; /**< The modulators */
    box_audio_macros_t macros;    /**< The macros and their maps */
    box_audio_song_t song;           /**< The song of AudioSong */
    bool listener_warned;         /**< The warning of several listeners was logged */
    bool sources_dirty;           /**< Update every source, not only changed ones */
    bool waiting;                 /**< The page waited for a gesture in the last frame */
    double time;                  /**< Seconds of output since the module started */
    float rate;                   /**< Frames per second of the output */
    box_audio_module_stats_t stats;  /**< Counters */
};

/** Singleton that owns the state of the module */
typedef struct AudioModuleState {
    box_audio_module_t *state;  /**< The state */
} AudioModuleState;

extern ECS_COMPONENT_DECLARE(AudioModuleState);

/** Create the observers that mark the sidechains dirty when a Compressor, Vocoder or AudioBus
 * changes.
 *
 * @param world The world
 */
void box_audio_sidechains_init(
    ecs_world_t *world);

/** Mark the order dirty when the sidechain of a Compressor, or the modulator of a Vocoder, in
 * an insert slot changed since the last compile. Costs nothing while no Compressor, Vocoder,
 * AudioBus or effect component changed since the last check.
 *
 * @param world The world
 * @param state The state
 */
void box_audio_sidechains_check(
    ecs_world_t *world,
    box_audio_module_t *state);

/** Find the sidechains of the compressors and the modulators of the vocoders in the insert
 * slots, after the routes of the compile are known: an edge from each key to the bus it ducks
 * or vocodes, so the key runs first.
 *
 * A sidechain that would form a cycle, or that is the master, logs one error and keys on the own
 * input; so does such a modulator, or one that is the bus of its vocoder, and the vocoder passes
 * its input.
 *
 * @param world The world
 * @param state The state, with route_out and route_sends of this compile
 * @param keyed Receives the buses each bus index is the sidechain of, a bit each
 */
void box_audio_sidechains_compile(
    ecs_world_t *world,
    box_audio_module_t *state,
    uint64_t *keyed);

/** Get the state of the module of a world.
 *
 * @param world The world
 * @return The state, NULL when box.audio is not imported
 */
box_audio_module_t* box_audio_module_get(
    const ecs_world_t *world);

/** Count the bus indices in use, the master excluded, for the tests.
 *
 * @param world The world
 * @return Bus slots that have an entity
 */
int32_t box_audio_module_buses(
    const ecs_world_t *world);

/** Count the effect slots in use, for the tests.
 *
 * @param world The world
 * @return Effect slots that have an entity
 */
int32_t box_audio_module_effects(
    const ecs_world_t *world);

/** Get the counters of the module of a world, for the tests.
 *
 * @param world The world
 * @return The counters, zero when box.audio is not imported
 */
box_audio_module_stats_t box_audio_module_stats(
    const ecs_world_t *world);

/** Get the buses of the last valid order, in processing order, without the master.
 *
 * @param world The world
 * @param buses Receives the bus entities
 * @param max Room in buses
 * @return Number of buses written
 */
int32_t box_audio_module_order(
    const ecs_world_t *world,
    ecs_entity_t *buses,
    int32_t max);

/** Get the index of a bus in the core.
 *
 * @param world The world
 * @param bus The bus entity
 * @return The index, 0 for the master or an entity that is no bus
 */
int32_t box_audio_module_bus_index(
    const ecs_world_t *world,
    ecs_entity_t bus);

/** Get the clock of the output of a world: the frame of its core that renders now, as far as
 * the main thread can tell, which commands with a when are scheduled against.
 *
 * @param world The world
 * @return Frames of the core clock, 0 when the world has no output
 */
uint64_t box_audio_module_clock(
    const ecs_world_t *world);

/** Find the listener of the frame: the first AudioListener, else the camera of the first
 * enabled View that has one.
 *
 * @param world The world
 * @param state The state
 * @param listener Receives the listener
 */
void box_audio_listener_find(
    ecs_world_t *world,
    box_audio_module_t *state,
    box_audio_listener_t *listener);

/** Create the state of the sectors.
 *
 * @param s The state
 */
void box_audio_sectors_init(
    box_audio_sectors_t *s);

/** Free the state of the sectors.
 *
 * @param s The state
 */
void box_audio_sectors_fini(
    box_audio_sectors_t *s);

/** Find the ways from the listener of the frame through the portals of its scene.
 *
 * @param world The world
 * @param state The state, with the listener
 * @return Whether what is heard of another sector may have changed: the listener or a portal moved,
 *     the listener changed sector, or a cover opened or shut
 */
bool box_audio_sectors_update(
    ecs_world_t *world,
    box_audio_module_t *state);

/** Find the sector a sound is in: that of the listener when it owns the entity of the sound or has
 * the door that does, else the one that owns or carries the entity, else the one that holds the
 * position, that of the listener first, but never an apart one (SectorApart) for an entity.
 *
 * @param world The world
 * @param state The state
 * @param e The entity the sound comes from, 0 for none
 * @param position World position of the sound
 * @return Index of the sector, 0 for the outdoors, -1 without sectors and for an entity of
 *     another scene, which is heard as without them
 */
int32_t box_audio_sectors_of(
    ecs_world_t *world,
    const box_audio_module_t *state,
    ecs_entity_t e,
    const dvec3 position);

/** Gain, pan and distance filter of a sound in a sector (box_audio_spatial_place): from the first
 * opening of the shortest way through the portals, as far as that is long, down to half the gain
 * and a cutoff of 2200 Hz as a cover on it shuts.
 *
 * @param state The state, with a listener
 * @param spatial The distances, NULL for the defaults
 * @param sector Index of the sector (box_audio_sectors_of), -1 to hear it as without sectors
 * @param position World position of the sound
 * @param pan Receives the pan
 * @param cutoff Receives the cutoff in Hz, 0 for an open filter
 * @return The gain, 0 for a sector the listener does not hear
 */
float box_audio_sectors_place(
    const box_audio_module_t *state,
    const AudioSpatial *spatial,
    int32_t sector,
    const dvec3 position,
    float *pan,
    float *cutoff);

/** Take the meters of the output, update the levels of every bus and write them into each
 * entity with AudioMeter: the master, a channel with a bus index, an effect with a slot.
 *
 * @param world The world
 * @param state The state, whose bus indices and effect slots are current
 * @param t The transport, NULL for none
 */
void box_audio_meters_update(
    ecs_world_t *world,
    box_audio_module_t *state,
    box_audio_transport_t *t);

/** Turn the loudness meters of the core on for the buses of a measurement over a span that
 * runs, and off for the others, into the batch of the frame.
 *
 * @param state The state, whose bus indices are current
 */
void box_audio_meter_job_sync(
    box_audio_module_t *state);

/** Free a measurement over a span.
 *
 * @param state The state
 */
void box_audio_meter_job_fini(
    box_audio_module_t *state);

/** Start a measurement of the levels of channels over a span of the output. A measurement that
 * waits to be read is dropped.
 *
 * @param world The world
 * @param channels Bus entities and the master to measure
 * @param count Number of channels
 * @param seconds Seconds of output to measure
 * @param skip Reads of the meters to skip first, at least 2 so the loudness meters apply
 * @return Zero on success, nonzero with an error logged
 */
int box_audio_meter_job_start(
    ecs_world_t *world,
    const ecs_entity_t *channels,
    int32_t count,
    double seconds,
    int32_t skip);

/** Get the measurement over a span.
 *
 * @param world The world
 * @return The measurement, NULL when box.audio is not imported
 */
const box_audio_meter_job_t* box_audio_meter_job_get(
    const ecs_world_t *world);

/** Drop the measurement over a span, measured or not, and turn its loudness meters off.
 *
 * @param world The world
 */
void box_audio_meter_job_clear(
    ecs_world_t *world);

/** Get the levels of a channel the module measured in the last frame, with or without an
 * AudioMeter.
 *
 * @param world The world
 * @param channel The master or a bus entity
 * @param meter Receives the levels, zero for an entity that is no channel
 * @return Whether the entity is a channel with a bus index
 */
bool box_audio_module_meter(
    const ecs_world_t *world,
    ecs_entity_t channel,
    AudioMeter *meter);

/** Register the sync system and the observers of the module.
 *
 * @param world The world
 * @param state The state, freed when the world is
 */
void box_audio_sync_init(
    ecs_world_t *world,
    box_audio_module_t *state);

/** Make box.audio.synth, a child module of box.audio, the scope of new entities and Synth
 * their name prefix, creating it the first time.
 *
 * @param world The world
 * @return The scope before, for box_audio_synth_scope_pop
 */
ecs_entity_t box_audio_synth_scope_push(
    ecs_world_t *world);

/** Restore the scope of box_audio_synth_scope_push and the Audio name prefix.
 *
 * @param world The world
 * @param scope The scope before
 */
void box_audio_synth_scope_pop(
    ecs_world_t *world,
    ecs_entity_t scope);

/** Register the observers that mark a synth sound for a new compile when a component of it
 * or of one of its layers changes.
 *
 * @param world The world
 */
void box_audio_synth_init(
    ecs_world_t *world);

/** Compile a synth sound into a patch: the root and its children with a SynthOscillator as
 * layers, the root first. Logs one error per problem: too many layers, a layer that would
 * never end, an envelope longer than the core plays.
 *
 * @param world The world
 * @param state The state, for the counters
 * @param e The root, with SynthSound
 * @param synth What was compiled for it, receives the patch
 * @return Whether the patch differs from the one compiled before
 */
bool box_audio_synth_compile(
    ecs_world_t *world,
    box_audio_module_t *state,
    ecs_entity_t e,
    AudioSynth *synth);

/** Look up the sound ids of the wavetables of the layers of a compiled synth sound in the
 * current output: the id of the Wavetable of each SynthTable.table, 0 while it has none.
 *
 * @param world The world
 * @param synth What was compiled for the sound, whose patch takes the ids
 * @return Whether an id of the patch changed
 */
bool box_audio_synth_tables(
    ecs_world_t *world,
    AudioSynth *synth);

/** Frames of a built-in wavetable.
 *
 * @param kind A WavetableKind
 * @return Frames, 1..BOX_AUDIO_TABLE_FRAMES_MAX
 */
int32_t box_audio_wavetable_frames(
    int32_t kind);

/** Build the mip levels of wavetable frames from their harmonics, in the layout the core reads
 * (BOX_AUDIO_TABLE_FLOATS): level k of each frame keeps the harmonics up to
 * BOX_AUDIO_TABLE_HARMONICS >> k, without DC, so a loaded table fits as well as a built-in one.
 *
 * @param frames Frames of the table, 1..BOX_AUDIO_TABLE_FRAMES_MAX
 * @param cosines Amplitude of the cosine of harmonic n of frame j at
 *        j (BOX_AUDIO_TABLE_HARMONICS + 1) + n, n 1..BOX_AUDIO_TABLE_HARMONICS
 * @param sines Amplitude of the sine of each harmonic, the same way
 * @return The floats, freed with ecs_os_free, NULL for an invalid count of frames
 */
float* box_audio_wavetable_build(
    int32_t frames,
    const double *cosines,
    const double *sines);

/** Samples per frame of the sound of a Wavetable: 0 for the default, else clamped.
 *
 * @param frame_size Wavetable.frame_size
 * @return Samples, BOX_AUDIO_WAVETABLE_FRAME_SIZE_MIN..BOX_AUDIO_WAVETABLE_FRAME_SIZE_MAX
 */
int32_t box_audio_wavetable_frame_size(
    int32_t frame_size);

/** Build a wavetable from the frames of a sound: cut into frames of frame_size samples, at
 * most BOX_AUDIO_TABLE_FRAMES_MAX, summed to mono, each without its DC, normalized to a peak
 * of 1 over all frames.
 *
 * A forward FFT band limits each frame to the harmonics under the Nyquist of a frame, at most
 * BOX_AUDIO_TABLE_HARMONICS; a frame_size that is not a power of 2 is resampled to the next
 * one first.
 *
 * @param data Frames of the sound, interleaved when it has more than one channel
 * @param frames Number of frames of the sound
 * @param channels Channels, 1 or more
 * @param frame_size Samples per frame, from box_audio_wavetable_frame_size
 * @param table_frames Receives the frames of the table
 * @param floats Receives the floats of the table, BOX_AUDIO_TABLE_FLOATS of its frames
 * @return The floats, freed with ecs_os_free, NULL when the sound is shorter than a frame
 */
float* box_audio_wavetable_load(
    const float *data,
    int32_t frames,
    int32_t channels,
    int32_t frame_size,
    int32_t *table_frames,
    int32_t *floats);

/** Submit a Wavetable build to box.jobs using its kind or a retained copy of its sound frames. Keep
 * only the result with the latest stamp.
 *
 * Wait for decoding. Report an error and leave the table empty for missing, failed or empty sounds.
 * Warn when the sound exceeds the table capacity.
 *
 * @param world The world
 * @param state The state
 * @param e The Wavetable entity
 * @param table Its Wavetable
 * @param w Its table
 */
void box_audio_wavetable_submit(
    ecs_world_t *world,
    box_audio_module_t *state,
    ecs_entity_t e,
    const Wavetable *table,
    AudioWavetable *w);

/** Check whether a Wavetable of the world has no table yet: its build is in flight, waits for
 * its sound or was not submitted yet.
 *
 * @param world The world
 * @return Whether one is not built
 */
bool box_audio_wavetables_building(
    ecs_world_t *world);

/** Forget the table of a Wavetable so the next sync builds it again, and release what the
 * output has of it.
 *
 * @param state The state
 * @param w The table
 */
void box_audio_wavetable_reset(
    box_audio_module_t *state,
    AudioWavetable *w);

/** Create the job group of the wavetable builds and register the observers that build the
 * Wavetables of a sound again when it becomes ready, changes or is removed. Needs the query of
 * the wavetables of the state.
 *
 * @param world The world
 * @param state The state
 */
void box_audio_wavetable_init(
    ecs_world_t *world,
    box_audio_module_t *state);

/** Build a built-in wavetable by additive synthesis.
 *
 * @param kind A WavetableKind
 * @param floats Receives the floats of the table, BOX_AUDIO_TABLE_FLOATS of its frames
 * @return The floats, freed with ecs_os_free
 */
float* box_audio_wavetable_kind(
    int32_t kind,
    int32_t *floats);

/** Write a command that sets a parameter of a bus.
 *
 * @param state The state
 * @param bus Index of the bus
 * @param param The parameter
 * @param value The value
 */
void box_audio_bus_set(
    box_audio_module_t *state,
    uint32_t bus,
    box_audio_param_t param,
    float value);

/** Give buses their indices, notice route changes and note the solos and the solo safe buses.
 *
 * @param world The world
 * @param state The state
 */
void box_audio_buses(
    ecs_world_t *world,
    box_audio_module_t *state);

/** Compute the buses the solo keeps: without a solo all of them, else the soloed buses, the
 * buses that feed them, the returns and SFX buses, and every bus downstream of these. Walks the
 * routes of the last compile until nothing changes, so a cycle ends too.
 *
 * @param state The state
 */
void box_audio_solo(
    box_audio_module_t *state);

/** Send the parameters of the buses that changed, the solo in their mute.
 *
 * @param world The world
 * @param state The state
 */
void box_audio_buses_send(
    ecs_world_t *world,
    box_audio_module_t *state);

/** Compile the buses into a processing order: every bus before its output and its sends, the
 * deepest first, the master last. A cycle logs an error and keeps the last valid order.
 *
 * @param world The world
 * @param state The state
 */
void box_audio_compile(
    ecs_world_t *world,
    box_audio_module_t *state);

#endif
