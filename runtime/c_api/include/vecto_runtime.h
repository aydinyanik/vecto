/*
 * vecto_runtime.h: the plain C API of the Vecto character runtime (GAME-070).
 *
 * One header, C99, also usable from C++. It wraps the C++ runtime core
 * (runtime/core) for engine bindings that cannot link C++ (Unity's native plugin, a
 * Web player, scripting languages). Nothing of the core leaks through it: handles are
 * opaque, every function returns a vrt_result, outputs go into caller-owned memory.
 *
 * Spaces. Character space: X right, Y down, document units, rotations in degrees
 * clockwise. Every position and transform below is in character space unless stated;
 * the engine binding converts to its own space (Unity flips Y at its edge, for
 * example with VRT_LAYOUT_FLIP_Y). Page UVs have their origin at the top left.
 * Triangles are wound counter-clockwise in the Y-up sense.
 *
 * Ownership and lifetime (see also runtime/c_api/README.md):
 *   - The caller owns the file bytes given to vrt_character_create. The library reads
 *     them in place and does not copy them: they must stay valid and unchanged until
 *     vrt_character_destroy returns. Any alignment works.
 *   - A vrt_character is created and destroyed by the caller. It cannot be destroyed
 *     while instances made from it exist (VRT_ERROR_STATE).
 *   - A vrt_instance is created and destroyed by the caller.
 *   - Strings (vrt_string) point into the file bytes. They are UTF-8, NOT
 *     NUL-terminated, and valid as long as the character exists.
 *   - Every output buffer belongs to the caller; the library only writes into it.
 *
 * Threading:
 *   - A vrt_character is immutable after creation: any number of threads may use it and
 *     the instances made from it at the same time.
 *   - A vrt_instance is used by one thread at a time (any thread; no thread affinity).
 *   - vrt_set_allocator is called once, before any other function that allocates.
 *   - vrt_last_error is per thread.
 *
 * Errors: every function checks its handles and arguments; a NULL handle or pointer
 * gives VRT_ERROR_INVALID_ARGUMENT, never a crash. On failure the outputs are left
 * unchanged (except the documented "needed size" counts) and vrt_last_error() on the
 * calling thread describes the failure.
 *
 * Allocation: creating characters and instances allocates; so may the first pose, the
 * first use of a mixer track, a queue or the crossfade table, and driven layers beyond
 * the previous largest count. After that warm-up, playing, mixing, posing, events,
 * targets, controls, overrides and every output function allocate nothing.
 */
#ifndef VECTO_RUNTIME_H
#define VECTO_RUNTIME_H

#include <stddef.h>
#include <stdint.h>

/* ---- Linkage --------------------------------------------------------------------- */

/* Define VRT_STATIC when linking the static library (CMake does it for the target
 * vecto_runtime_c). The shared library exports exactly the functions below. */
#if defined(VRT_STATIC)
#define VRT_API
#elif defined(_WIN32)
#if defined(VRT_BUILDING_LIBRARY)
#define VRT_API __declspec(dllexport)
#else
#define VRT_API __declspec(dllimport)
#endif
#elif defined(__GNUC__) || defined(__clang__)
#define VRT_API __attribute__((visibility("default")))
#else
#define VRT_API
#endif

/* The calling convention: the platform's C convention, stated explicitly on Windows. */
#if defined(_WIN32)
#define VRT_CALL __cdecl
#else
#define VRT_CALL
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Versions -------------------------------------------------------------------- */

#define VRT_VERSION_MAJOR 0
#define VRT_VERSION_MINOR 1
#define VRT_VERSION_PATCH 0
#define VRT_MAKE_VERSION(major, minor, patch) \
  ((((uint32_t)(major)) << 16) | (((uint32_t)(minor)) << 8) | ((uint32_t)(patch)))
#define VRT_VERSION VRT_MAKE_VERSION(VRT_VERSION_MAJOR, VRT_VERSION_MINOR, VRT_VERSION_PATCH)

/* "No element": an optional index, the setup pose, the empty mixer track. */
#define VRT_NONE 0xFFFFFFFFu

/* ---- Results --------------------------------------------------------------------- */

typedef int32_t vrt_result;
enum {
  VRT_OK = 0,
  VRT_ERROR_INVALID_ARGUMENT = 1,  /* NULL handle or pointer, value not finite, bad layout */
  VRT_ERROR_OUT_OF_RANGE = 2,      /* an index at or above its count */
  VRT_ERROR_NOT_FOUND = 3,         /* no element of that name */
  VRT_ERROR_BUFFER_TOO_SMALL = 4,  /* the count output holds the needed capacity */
  VRT_ERROR_OUT_OF_MEMORY = 5,     /* the allocator returned NULL */
  VRT_ERROR_STATE = 6,             /* not now: no pose yet, instances alive, allocator in use */
  /* Loading (vrt_character_create). */
  VRT_ERROR_TRUNCATED = 16,
  VRT_ERROR_BAD_MAGIC = 17,
  VRT_ERROR_UNSUPPORTED_VERSION = 18,
  VRT_ERROR_UNSUPPORTED_FEATURE = 19,
  VRT_ERROR_CORRUPT = 20,
  VRT_ERROR_CHECKSUM_MISMATCH = 21,
  VRT_ERROR_MISSING_CHUNK = 22,
  VRT_ERROR_INVALID_DATA = 23
};

/* VRT_VERSION of the library at run time (compare with the header's VRT_VERSION). */
VRT_API uint32_t VRT_CALL vrt_library_version(void);
/* The format versions it loads: major `major`, minors 0 to `minor`. */
VRT_API vrt_result VRT_CALL vrt_format_version(uint32_t* major, uint32_t* minor);
/* Feature bits it implements (runtime/spec/format.md, "Feature bits"). */
VRT_API uint64_t VRT_CALL vrt_feature_bits(void);
/* Name of a feature bit ("" for an unassigned bit), NUL-terminated, static. */
VRT_API const char* VRT_CALL vrt_feature_name(uint32_t bit);
/* Name of a result ("VRT_OK", ...), NUL-terminated, static. */
VRT_API const char* VRT_CALL vrt_result_name(vrt_result result);
/* The message of the last failed call on this thread, NUL-terminated ("" if none). The
 * text stays valid until the next failing call on this thread. */
VRT_API const char* VRT_CALL vrt_last_error(void);

/* ---- Allocator ------------------------------------------------------------------- */

/* `allocate` returns memory of `size` bytes aligned to `alignment` (a power of two), or
 * NULL. `release` frees it; it receives the same alignment. Both may be called from
 * any thread. */
typedef void*(VRT_CALL* vrt_allocate_fn)(void* user, size_t size, size_t alignment);
typedef void(VRT_CALL* vrt_release_fn)(void* user, void* memory, size_t alignment);

typedef struct vrt_allocator {
  uint32_t struct_size; /* sizeof(vrt_allocator) */
  void* user;
  vrt_allocate_fn allocate;
  vrt_release_fn release;
} vrt_allocator;

/* Replaces malloc/free for the library. Call once at start, before anything allocates;
 * VRT_ERROR_STATE afterwards. NULL restores the default. What it covers: the shared
 * library on Windows routes every allocation of the library and the core through it;
 * the static library and the shared library on other platforms route the handles,
 * while the core's internal containers use the program's global operator new. */
VRT_API vrt_result VRT_CALL vrt_set_allocator(const vrt_allocator* allocator);

/* ---- Characters ------------------------------------------------------------------ */

typedef struct vrt_character vrt_character;
typedef struct vrt_instance vrt_instance;

typedef struct vrt_string {
  const char* data; /* UTF-8, not NUL-terminated; NULL only when length is 0 */
  uint32_t length;
} vrt_string;

typedef struct vrt_bounds {
  float min_x;
  float min_y;
  float max_x;
  float max_y;
  int32_t empty; /* 1: nothing, the four values are 0 */
} vrt_bounds;

/* Loads and validates a binary .vchar file in place (see Ownership above). */
VRT_API vrt_result VRT_CALL vrt_character_create(const void* bytes, size_t size, vrt_character** out);
VRT_API vrt_result VRT_CALL vrt_character_destroy(vrt_character* character);
/* Factors the Live Mesh systems now (for example on a loading thread); otherwise the first
 * pose that shows a solve mesh does it. Safe while instances pose on other threads. */
VRT_API vrt_result VRT_CALL vrt_character_prepare(const vrt_character* character);

enum { VRT_ALPHA_PREMULTIPLIED = 0, VRT_ALPHA_STRAIGHT = 1 };
enum { VRT_EXPORT_CUTOUT = 0, VRT_EXPORT_LIVE_MESH = 1, VRT_EXPORT_CORRECTIONS = 2, VRT_EXPORT_BOTH = 3 };

typedef struct vrt_character_info {
  uint32_t struct_size; /* the caller sets sizeof(vrt_character_info) */
  uint32_t format_major;
  uint32_t format_minor;
  uint32_t alpha_mode;  /* VRT_ALPHA_* */
  uint64_t required_features;
  uint64_t optional_features;
  vrt_string name;
  double frame_rate;
  vrt_bounds rest_bounds; /* the authored rest bounds of the file */
  uint32_t export_mode;   /* VRT_EXPORT_* */
} vrt_character_info;

VRT_API vrt_result VRT_CALL vrt_character_get_info(const vrt_character* character, vrt_character_info* out);

/* Element kinds with names. Targets are the nodes constraints follow (external targets
 * and every constraint target), in node order; vrt_character_target_node maps them. */
enum {
  VRT_ELEMENT_NODE = 0,
  VRT_ELEMENT_SLOT = 1,
  VRT_ELEMENT_ACTION = 2,
  VRT_ELEMENT_EVENT = 3,
  VRT_ELEMENT_CONTROL = 4,
  VRT_ELEMENT_TARGET = 5,
  VRT_ELEMENT_PAGE = 6,      /* name: the page's image path, relative to the file */
  VRT_ELEMENT_ATTACHMENT = 7,
  /* GAME-034: clips, bounds and attach points (runtime/spec/format.md section 23). */
  VRT_ELEMENT_CLIP = 8,
  VRT_ELEMENT_BOUNDS = 9,
  VRT_ELEMENT_ATTACH_POINT = 10
};

VRT_API vrt_result VRT_CALL vrt_character_count(const vrt_character* character, uint32_t element, uint32_t* count);
VRT_API vrt_result VRT_CALL vrt_character_name(const vrt_character* character, uint32_t element, uint32_t index,
                                               vrt_string* name);
/* Index of the element with this NUL-terminated name; VRT_ERROR_NOT_FOUND otherwise. */
VRT_API vrt_result VRT_CALL vrt_character_find(const vrt_character* character, uint32_t element, const char* name,
                                               uint32_t* index);
VRT_API vrt_result VRT_CALL vrt_character_target_node(const vrt_character* character, uint32_t target,
                                                      uint32_t* node);

enum { VRT_NODE_BONE = 0, VRT_NODE_GROUP = 1, VRT_NODE_EXTERNAL_TARGET = 2, VRT_NODE_CONTROL = 3 };

typedef struct vrt_node_info {
  uint32_t struct_size;
  uint32_t kind;   /* VRT_NODE_* */
  uint32_t parent; /* node index or VRT_NONE */
  vrt_string name;
  double length; /* a bone's rest length; 0 for other nodes */
} vrt_node_info;

typedef struct vrt_action_info {
  uint32_t struct_size;
  int32_t loop;
  vrt_string name;
  double frame_rate;
  double duration_frames;
  double duration_seconds;
} vrt_action_info;

enum { VRT_CONTROL_SLIDER = 0, VRT_CONTROL_REGION = 1 };

typedef struct vrt_control_info {
  uint32_t struct_size;
  uint32_t kind; /* VRT_CONTROL_*; a slider uses x only */
  uint32_t node; /* the controller node or VRT_NONE */
  vrt_string name;
  double rest_x, rest_y;
  double min_x, max_x, min_y, max_y;
  double neutral_x, neutral_y;
  double step;
} vrt_control_info;

typedef struct vrt_event_info {
  uint32_t struct_size;
  int32_t integer; /* default payload */
  vrt_string name;
  double number;
  vrt_string text;
} vrt_event_info;

enum { VRT_FILTER_LINEAR = 0, VRT_FILTER_NEAREST = 1 };

typedef struct vrt_page_info {
  uint32_t struct_size;
  uint32_t width;
  uint32_t height;
  uint32_t filter; /* VRT_FILTER_* */
  vrt_string path;
  double scale;
} vrt_page_info;

VRT_API vrt_result VRT_CALL vrt_character_node(const vrt_character* character, uint32_t node, vrt_node_info* out);
VRT_API vrt_result VRT_CALL vrt_character_action(const vrt_character* character, uint32_t action,
                                                 vrt_action_info* out);
VRT_API vrt_result VRT_CALL vrt_character_control(const vrt_character* character, uint32_t control,
                                                  vrt_control_info* out);
VRT_API vrt_result VRT_CALL vrt_character_event(const vrt_character* character, uint32_t event,
                                                vrt_event_info* out);
VRT_API vrt_result VRT_CALL vrt_character_page(const vrt_character* character, uint32_t page, vrt_page_info* out);

/* ---- Instances and simple playback ------------------------------------------------ */

VRT_API vrt_result VRT_CALL vrt_instance_create(const vrt_character* character, vrt_instance** out);
VRT_API vrt_result VRT_CALL vrt_instance_destroy(vrt_instance* instance);

/* The single action (VRT_NONE: the setup pose); selecting one rewinds to 0. While the
 * mixer is active the pose comes from the mixer instead. */
VRT_API vrt_result VRT_CALL vrt_instance_set_action(vrt_instance* instance, uint32_t action);
VRT_API vrt_result VRT_CALL vrt_instance_get_action(const vrt_instance* instance, uint32_t* action);
/* Play position of the single action in seconds or in action frames (unbounded: posing
 * wraps a looping action and clamps a one-shot). Seeking fires no events. */
VRT_API vrt_result VRT_CALL vrt_instance_set_time(vrt_instance* instance, double seconds);
VRT_API vrt_result VRT_CALL vrt_instance_get_time(const vrt_instance* instance, double* seconds);
VRT_API vrt_result VRT_CALL vrt_instance_set_frame(vrt_instance* instance, double frame);
VRT_API vrt_result VRT_CALL vrt_instance_get_frame(const vrt_instance* instance, double* frame);
/* Playback rate of vrt_instance_advance (default 1; negative plays backwards). */
VRT_API vrt_result VRT_CALL vrt_instance_set_speed(vrt_instance* instance, double speed);
VRT_API vrt_result VRT_CALL vrt_instance_get_speed(const vrt_instance* instance, double* speed);
/* One game frame: moves the mixer (when active) or the single action by seconds * speed,
 * firing the events it passes, and gives secondary motion `seconds` (not scaled). */
VRT_API vrt_result VRT_CALL vrt_instance_advance(vrt_instance* instance, double seconds);

/* ---- Mixer (runtime/spec/format.md section 12) ------------------------------------- */

#define VRT_MAX_TRACKS 64u
/* A mix time of VRT_TABLE_MIX takes the crossfade table's time for the pair. */
#define VRT_TABLE_MIX (-1.0)

/* Starts `action` (VRT_NONE: fades the track out) on track 0..63 over `mix` seconds. */
VRT_API vrt_result VRT_CALL vrt_mixer_play(vrt_instance* instance, uint32_t track, uint32_t action, double mix);
/* Plays `action` when the track's current action ends (at once on an empty track). */
VRT_API vrt_result VRT_CALL vrt_mixer_queue(vrt_instance* instance, uint32_t track, uint32_t action, double mix);
VRT_API vrt_result VRT_CALL vrt_mixer_clear_track(vrt_instance* instance, uint32_t track, double mix);
/* Empties every track and leaves driven mode; the crossfade table stays. */
VRT_API vrt_result VRT_CALL vrt_mixer_clear(vrt_instance* instance);

enum {
  VRT_TRACK_WEIGHT = 0,     /* 0..1, default 1 */
  VRT_TRACK_TIME_SCALE = 1, /* default 1 */
  VRT_TRACK_ADDITIVE = 2,   /* 0 or 1 */
  VRT_TRACK_LOOP = 3,       /* 0 or 1; of the current action */
  VRT_TRACK_TIME = 4        /* seconds of the current action */
};
VRT_API vrt_result VRT_CALL vrt_mixer_set_track(vrt_instance* instance, uint32_t track, uint32_t setting,
                                                double value);

typedef struct vrt_track_info {
  uint32_t struct_size;
  uint32_t action; /* current action or VRT_NONE */
  uint32_t queue_size;
  int32_t additive;
  int32_t loop;
  double weight;
  double time_scale;
  double time;  /* seconds */
  double frame; /* action frames, unbounded */
} vrt_track_info;

VRT_API vrt_result VRT_CALL vrt_mixer_get_track(const vrt_instance* instance, uint32_t track, vrt_track_info* out);
VRT_API vrt_result VRT_CALL vrt_mixer_set_default_mix(vrt_instance* instance, double seconds);
VRT_API vrt_result VRT_CALL vrt_mixer_get_default_mix(const vrt_instance* instance, double* seconds);
/* Crossfade time between two actions (VRT_NONE: the empty track); negative removes it. */
VRT_API vrt_result VRT_CALL vrt_mixer_set_mix(vrt_instance* instance, uint32_t from, uint32_t to, double seconds);
VRT_API vrt_result VRT_CALL vrt_mixer_get_mix(const vrt_instance* instance, uint32_t from, uint32_t to,
                                              double* seconds);

/* Driven mode: the caller supplies the layers each frame and the mixer only evaluates. */
typedef struct vrt_driven_layer {
  uint32_t action;
  int32_t additive;
  double time; /* seconds from the action's start */
  double weight;
} vrt_driven_layer;

VRT_API vrt_result VRT_CALL vrt_mixer_set_driven(vrt_instance* instance, const vrt_driven_layer* layers,
                                                 uint32_t count);
VRT_API vrt_result VRT_CALL vrt_mixer_clear_driven(vrt_instance* instance);
/* active: posing takes its values from the mixer; driven: driven mode is on. */
VRT_API vrt_result VRT_CALL vrt_mixer_get_state(const vrt_instance* instance, int32_t* active, int32_t* driven);
/* An entry fires its events while its weight is at least this (0..1, default 0.5). */
VRT_API vrt_result VRT_CALL vrt_mixer_set_event_threshold(vrt_instance* instance, double threshold);
VRT_API vrt_result VRT_CALL vrt_mixer_get_event_threshold(const vrt_instance* instance, double* threshold);

/* ---- Events (runtime/spec/format.md section 13) ------------------------------------ */

#define VRT_EVENT_CAPACITY 256u

typedef struct vrt_event {
  uint32_t event;  /* index of the character's event */
  uint32_t key;    /* index of the event key */
  uint32_t action; /* the action whose key fired */
  uint32_t track;  /* mixer track, or VRT_NONE for the single action */
  double frame;    /* the key's action-local frame */
  double weight;   /* the entry's weight when it fired */
  int32_t integer;
  float number;
  vrt_string name;
  vrt_string text;
} vrt_event;

/* Moves the events fired since the last drain, in firing order, into `out`. With too
 * little capacity nothing is drained: VRT_ERROR_BUFFER_TOO_SMALL and *count = needed.
 * `overflowed` (may be NULL) is 1 when more than VRT_EVENT_CAPACITY fired. */
VRT_API vrt_result VRT_CALL vrt_instance_drain_events(vrt_instance* instance, vrt_event* out, uint32_t capacity,
                                                      uint32_t* count, int32_t* overflowed);

/* ---- Targets, controls and bone overrides ------------------------------------------- */

/* A node takes a position in character space, or a world rotation in degrees, until it
 * is cleared (runtime/spec/format.md, "Constraints"). */
VRT_API vrt_result VRT_CALL vrt_instance_set_target(vrt_instance* instance, uint32_t node, double x, double y);
VRT_API vrt_result VRT_CALL vrt_instance_set_target_rotation(vrt_instance* instance, uint32_t node,
                                                             double degrees);
VRT_API vrt_result VRT_CALL vrt_instance_clear_target(vrt_instance* instance, uint32_t node);
VRT_API vrt_result VRT_CALL vrt_instance_clear_targets(vrt_instance* instance);

/* A control's value replaces the action's, clamped to its range, until cleared.
 * set_control leaves a region's y as it is. */
VRT_API vrt_result VRT_CALL vrt_instance_set_control(vrt_instance* instance, uint32_t control, double x);
VRT_API vrt_result VRT_CALL vrt_instance_set_control_2d(vrt_instance* instance, uint32_t control, double x,
                                                        double y);
VRT_API vrt_result VRT_CALL vrt_instance_clear_control(vrt_instance* instance, uint32_t control);
VRT_API vrt_result VRT_CALL vrt_instance_clear_controls(vrt_instance* instance);
/* The game's value, else the one the last pose used (the rest value before a pose). */
VRT_API vrt_result VRT_CALL vrt_instance_get_control(const vrt_instance* instance, uint32_t control, double* x,
                                                     double* y);

enum {
  VRT_BONE_TRANSLATE = 0, /* x, y */
  VRT_BONE_ROTATE = 1,    /* x in degrees */
  VRT_BONE_SCALE = 2,     /* x, y */
  VRT_BONE_ALL = -1       /* vrt_instance_clear_bone_override only */
};
/* Blends value = (1 - weight) * sampled + weight * override into a node's local channel
 * after the actions, mixer, controls and pose sets, before constraints (spec section
 * 19). Not for external targets (VRT_ERROR_INVALID_ARGUMENT); weight clamps to 0..1. */
VRT_API vrt_result VRT_CALL vrt_instance_set_bone_override(vrt_instance* instance, uint32_t node, int32_t channel,
                                                           double x, double y, double weight);
VRT_API vrt_result VRT_CALL vrt_instance_clear_bone_override(vrt_instance* instance, uint32_t node,
                                                             int32_t channel);
VRT_API vrt_result VRT_CALL vrt_instance_clear_bone_overrides(vrt_instance* instance);
VRT_API vrt_result VRT_CALL vrt_instance_get_bone_overridden(const vrt_instance* instance, uint32_t node,
                                                             int32_t* overridden);

/* ---- Deformation and secondary motion ------------------------------------------------ */

enum {
  VRT_DEFORMATION_AUTOMATIC = 0, /* Live Mesh where a mesh carries both data sets */
  VRT_DEFORMATION_LIVE_MESH = 1,
  VRT_DEFORMATION_CORRECTIONS = 2,
  VRT_DEFORMATION_SKINNING = 3   /* weights only, the cheapest */
};
VRT_API vrt_result VRT_CALL vrt_instance_set_deformation(vrt_instance* instance, int32_t mode);
VRT_API vrt_result VRT_CALL vrt_instance_get_deformation(const vrt_instance* instance, int32_t* mode);
/* The data set the meshes use under the mode (AUTOMATIC: no mesh any mode changes). */
VRT_API vrt_result VRT_CALL vrt_instance_get_deformation_in_effect(const vrt_instance* instance, int32_t* mode);

/* A 2D affine map: x' = a x + c y + tx, y' = b x + d y + ty. */
typedef struct vrt_transform {
  double a, b, c, d, tx, ty;
} vrt_transform;

/* Spring, Delay and Spring Chain (spec section 14.6). Placement: character space to the
 * game world, so moving the character swings world-space entries. */
VRT_API vrt_result VRT_CALL vrt_secondary_set_placement(vrt_instance* instance, const vrt_transform* placement);
VRT_API vrt_result VRT_CALL vrt_secondary_reset(vrt_instance* instance);
/* Extra time for secondary motion only (vrt_instance_advance already gives it time). */
VRT_API vrt_result VRT_CALL vrt_secondary_advance(vrt_instance* instance, double seconds);

enum {
  VRT_SECONDARY_PREROLL = 0,           /* seconds; negative: each chain's own */
  VRT_SECONDARY_TELEPORT_DISTANCE = 1, /* a longer move resets; 0 never */
  VRT_SECONDARY_WORLD_GRAVITY = 2      /* 0 or 1 */
};
VRT_API vrt_result VRT_CALL vrt_secondary_set(vrt_instance* instance, uint32_t setting, double value);
VRT_API vrt_result VRT_CALL vrt_secondary_get(const vrt_instance* instance, uint32_t setting, double* value);
/* Whether the character has stateful entries at all. */
VRT_API vrt_result VRT_CALL vrt_secondary_get_active(const vrt_instance* instance, int32_t* active);

/* ---- Posing and output ------------------------------------------------------------ */

enum {
  VRT_CHANGED_VERTICES = 1u,   /* the pose wrote new vertices (positions, UVs, colours) */
  VRT_CHANGED_INDICES = 2u,    /* indices or draws differ */
  VRT_CHANGED_TRANSFORMS = 4u  /* a node's world transform differs */
};
/* Evaluates the current pose. `changed` (may be NULL) gets VRT_CHANGED_* bits against the
 * previous pose of this instance (all bits on the first pose), so a binding can skip
 * uploads. 0 means nothing changed: the runtime ran no mesh solve, no skinning and wrote no
 * vertex, and every output is bit for bit the previous one. VRT_CHANGED_VERTICES is set
 * whenever the runtime wrote new output (an input of the drawing changed); the vertices then
 * usually differ, but may in rare cases repeat the previous bits. The outputs below read the
 * last pose. */
VRT_API vrt_result VRT_CALL vrt_instance_pose(vrt_instance* instance, uint32_t* changed);

/* Poses a range of a frame's instances for a game's job system (the core's pose_jobs): jobs
 * [first, first + count) of `instances`, an array of `job_count` instances, in order, each
 * exactly as vrt_instance_pose. The range is cut at the array's end. `changed` (may be NULL)
 * is an array of `job_count` entries: entry i gets instance i's VRT_CHANGED_* bits; entries
 * outside the range are left alone. A job system splits a frame's instances into ranges and
 * runs them on its workers; how it splits them changes no result. The threading rules at the
 * top apply: one instance must not be in two ranges that run at the same time. Every instance
 * of the range is checked first; a NULL one fails the call and nothing is posed. */
VRT_API vrt_result VRT_CALL vrt_pose_jobs(vrt_instance* const* instances, uint32_t job_count, uint32_t first,
                                          uint32_t count, uint32_t* changed);

typedef struct vrt_output_sizes {
  uint32_t struct_size;
  uint32_t vertex_count;
  uint32_t index_count;
  uint32_t draw_count;  /* one per drawn slot */
  uint32_t range_count; /* runs of draws sharing page and blend mode: one draw call each */
  uint32_t node_count;
} vrt_output_sizes;

VRT_API vrt_result VRT_CALL vrt_instance_get_output_sizes(const vrt_instance* instance, vrt_output_sizes* out);

#define VRT_SKIP 0xFFFFFFFFu
enum { VRT_COLOR_FLOAT4 = 0, VRT_COLOR_RGBA8 = 1 };
enum {
  VRT_LAYOUT_FLIP_Y = 1u, /* writes -y (a Y-up engine) */
  VRT_LAYOUT_FLIP_V = 2u  /* writes 1 - v (UV origin at the bottom left) */
};

/* Where the vertex attributes go in the caller's interleaved buffer. Offsets are in
 * bytes from the vertex start; VRT_SKIP leaves an attribute out. Positions are 2 or 3
 * floats (z = 0), UVs 2 floats, colours straight RGBA as 4 floats or 4 bytes. */
typedef struct vrt_vertex_layout {
  uint32_t struct_size;
  uint32_t stride;
  uint32_t position_offset;
  uint32_t position_components;
  uint32_t uv_offset;
  uint32_t color_offset;
  uint32_t color_format; /* VRT_COLOR_* */
  uint32_t flags;        /* VRT_LAYOUT_* */
} vrt_vertex_layout;

/* Each writer: `capacity` in elements; VRT_ERROR_BUFFER_TOO_SMALL with *count = needed
 * (query with NULL and 0); otherwise *count = written. */
VRT_API vrt_result VRT_CALL vrt_instance_write_vertices(const vrt_instance* instance,
                                                        const vrt_vertex_layout* layout, void* destination,
                                                        uint32_t capacity, uint32_t* count);
/* index_size 2 (uint16; VRT_ERROR_OUT_OF_RANGE beyond 65535 vertices) or 4 (uint32). */
VRT_API vrt_result VRT_CALL vrt_instance_write_indices(const vrt_instance* instance, void* destination,
                                                       uint32_t index_size, uint32_t capacity, uint32_t* count);

enum { VRT_BLEND_NORMAL = 0, VRT_BLEND_ADD = 1, VRT_BLEND_MULTIPLY = 2, VRT_BLEND_SCREEN = 3 };

/* One drawn slot, back to front. */
typedef struct vrt_draw {
  uint32_t slot;
  uint32_t attachment;
  uint32_t page;
  uint32_t blend; /* VRT_BLEND_* */
  uint32_t first_index;
  uint32_t index_count;
} vrt_draw;

/* One draw call: consecutive draws with the same page and blend mode. */
typedef struct vrt_draw_range {
  uint32_t page;
  uint32_t blend;
  uint32_t first_index;
  uint32_t index_count;
} vrt_draw_range;

VRT_API vrt_result VRT_CALL vrt_instance_write_draws(const vrt_instance* instance, vrt_draw* destination,
                                                     uint32_t capacity, uint32_t* count);
VRT_API vrt_result VRT_CALL vrt_instance_write_draw_ranges(const vrt_instance* instance,
                                                           vrt_draw_range* destination, uint32_t capacity,
                                                           uint32_t* count);

/* ---- Queries on the last pose ------------------------------------------------------ */

enum {
  VRT_SPACE_LOCAL = 0,    /* relative to the frame the parent gives (a Bone under a Bone:
                             the parent's joint frame; otherwise its carried frame) */
  VRT_SPACE_CHARACTER = 1
};
/* The node's joint frame (for a Bone: origin at its joint, X along it). */
VRT_API vrt_result VRT_CALL vrt_instance_get_node_transform(const vrt_instance* instance, uint32_t node,
                                                            int32_t space, vrt_transform* out);
/* A Bone's tip: its joint plus its length times its stretch along its X axis. */
VRT_API vrt_result VRT_CALL vrt_instance_get_bone_tip(const vrt_instance* instance, uint32_t node, int32_t space,
                                                      double* x, double* y);
/* Bounds of the drawn vertices. */
VRT_API vrt_result VRT_CALL vrt_instance_get_pose_bounds(const vrt_instance* instance, vrt_bounds* out);

enum { VRT_HIT_DRAWN = 0 };

typedef struct vrt_hit {
  uint32_t slot;
  uint32_t attachment;
  uint32_t draw; /* index into vrt_instance_write_draws */
  uint32_t kind; /* VRT_HIT_* */
} vrt_hit;

/* Every slot whose drawn triangles contain the point (character space), topmost first; a
 * triangle with three fully transparent vertices does not hit (texture alpha is not
 * read). Writes at most `capacity` hits; *count = all hits. */
VRT_API vrt_result VRT_CALL vrt_instance_hit_test(const vrt_instance* instance, double x, double y, vrt_hit* out,
                                                  uint32_t capacity, uint32_t* count);

/* ---- Clips, bounds and attach points (GAME-034, runtime/spec/format.md section 23) ----- */

enum { VRT_FILL_NON_ZERO = 0, VRT_FILL_EVEN_ODD = 1 };

typedef struct vrt_shape_info {
  uint32_t struct_size;
  uint32_t node;          /* the points are in this node's carried frame */
  uint32_t fill_rule;     /* VRT_FILL_* */
  uint32_t contour_count;
  uint32_t point_count;   /* over all contours */
  uint32_t slot_count;    /* the slots a clip clips; 0 for bounds */
  vrt_string name;
} vrt_shape_info;

/* `element` is VRT_ELEMENT_CLIP or VRT_ELEMENT_BOUNDS; `index` counts within that kind. */
VRT_API vrt_result VRT_CALL vrt_character_shape(const vrt_character* character, uint32_t element, uint32_t index,
                                                vrt_shape_info* out);
/* Copies a shape's data: each contour's point count (contour_count values), its points as
 * x, y pairs (2 * point_count floats) and, for a clip, its slots ascending (slot_count
 * values). Any pointer may be NULL to skip that array; the others must hold the counts of
 * vrt_character_shape. Closed contours: the last point joins the first. */
VRT_API vrt_result VRT_CALL vrt_character_shape_data(const vrt_character* character, uint32_t element,
                                                     uint32_t index, uint32_t* contour_point_counts, float* xy,
                                                     uint32_t* slots);
/* The node an attach point follows (it names the node by the point's name). */
VRT_API vrt_result VRT_CALL vrt_character_attach_point_node(const vrt_character* character, uint32_t point,
                                                            uint32_t* node);

/* Whether the character-space point is inside the clip or bounds shape in the last pose
 * (*inside 1 or 0). */
VRT_API vrt_result VRT_CALL vrt_instance_point_in_shape(const vrt_instance* instance, uint32_t element,
                                                        uint32_t index, double x, double y, int32_t* inside);
/* The first bounds shape, in file order, that contains the character-space point, as a
 * VRT_ELEMENT_BOUNDS index, or VRT_NONE. */
VRT_API vrt_result VRT_CALL vrt_instance_hit_test_bounds(const vrt_instance* instance, double x, double y,
                                                         uint32_t* bounds);
/* An attach point's frame in the last pose, in character space (its node's joint frame). */
VRT_API vrt_result VRT_CALL vrt_instance_get_attach_point_transform(const vrt_instance* instance, uint32_t point,
                                                                    vrt_transform* out);
/* Character space to the frame a clip's or bounds' points are given in, in the last pose: an
 * engine maps each drawn fragment by it before testing the shape. */
VRT_API vrt_result VRT_CALL vrt_instance_get_shape_inverse_transform(const vrt_instance* instance, uint32_t element,
                                                                     uint32_t index, vrt_transform* out);

#ifdef __cplusplus
}
#endif

#endif /* VECTO_RUNTIME_H */
