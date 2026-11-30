#pragma once
// Minimal, ABI-exact C declarations for OBS Studio 30-33+ (verified against OBS 33.0.1 exports)

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MAKE_SEMANTIC_VERSION(major, minor, patch) \
    (((uint32_t)(major) << 24) | ((uint32_t)(minor) << 16) | (uint32_t)(patch))

#define LIBOBS_API_VER MAKE_SEMANTIC_VERSION(33, 0, 1)

#define OBS_MODULE_EXPORT __declspec(dllexport)

#define OBS_SOURCE_AUDIO (1 << 1)
#define MAX_AV_PLANES    8

#define OBS_ALIGN_CENTER 0
#define OBS_ALIGN_LEFT   (1 << 0)
#define OBS_ALIGN_RIGHT  (1 << 1)
#define OBS_ALIGN_TOP    (1 << 2)
#define OBS_ALIGN_BOTTOM (1 << 3)

typedef struct obs_module      obs_module_t;
typedef struct obs_source      obs_source_t;
typedef struct obs_scene       obs_scene_t;
typedef struct obs_scene_item  obs_sceneitem_t;
typedef struct obs_data        obs_data_t;
typedef struct obs_properties  obs_properties_t;
typedef struct obs_property    obs_property_t;
typedef struct audio_output    audio_t;
typedef struct gs_effect       gs_effect_t;
struct obs_source_frame;

struct vec2 {
    float x;
    float y;
};

#ifdef __cplusplus
struct alignas(16) obs_vec4 {
    float x;
    float y;
    float z;
    float w;
};

struct alignas(16) obs_matrix4 {
    struct obs_vec4 x;
    struct obs_vec4 y;
    struct obs_vec4 z;
    struct obs_vec4 t;
};
#else
struct obs_vec4 {
    float x, y, z, w;
};
struct obs_matrix4 {
    struct obs_vec4 x, y, z, t;
};
#endif

struct obs_sceneitem_crop {
    int left;
    int top;
    int right;
    int bottom;
};

struct obs_audio_data {
    uint8_t *data[MAX_AV_PLANES];
    uint32_t frames;
    uint64_t timestamp;
};

enum obs_source_type {
    OBS_SOURCE_TYPE_INPUT = 0,
    OBS_SOURCE_TYPE_FILTER,
    OBS_SOURCE_TYPE_TRANSITION,
    OBS_SOURCE_TYPE_SCENE
};

enum obs_bounds_type {
    OBS_BOUNDS_NONE = 0,
    OBS_BOUNDS_STRETCH,
    OBS_BOUNDS_SCALE_INNER,
    OBS_BOUNDS_SCALE_OUTER,
    OBS_BOUNDS_SCALE_TO_WIDTH,
    OBS_BOUNDS_SCALE_TO_HEIGHT,
    OBS_BOUNDS_MAX_ONLY
};

// Prefix of struct obs_source_info (passed with sizeof(info) to obs_register_source_s)
struct obs_source_info {
    const char *id;
    enum obs_source_type type;
    uint32_t output_flags;
    const char *(*get_name)(void *type_data);
    void *(*create)(obs_data_t *settings, obs_source_t *source);
    void (*destroy)(void *data);
    uint32_t (*get_width)(void *data);
    uint32_t (*get_height)(void *data);
    void (*get_defaults)(obs_data_t *settings);
    obs_properties_t *(*get_properties)(void *data);
    void (*update)(void *data, obs_data_t *settings);
    void (*activate)(void *data);
    void (*deactivate)(void *data);
    void (*show)(void *data);
    void (*hide)(void *data);
    void (*video_tick)(void *data, float seconds);
    void (*video_render)(void *data, gs_effect_t *effect);
    struct obs_source_frame *(*filter_video)(void *data, struct obs_source_frame *frame);
    struct obs_audio_data *(*filter_audio)(void *data, struct obs_audio_data *audio);
};

enum {
    LOG_ERROR   = 100,
    LOG_WARNING = 200,
    LOG_INFO    = 300,
    LOG_DEBUG   = 400
};

enum obs_task_type {
    OBS_TASK_UI       = 0,
    OBS_TASK_GRAPHICS = 1,
    OBS_TASK_AUDIO    = 2,
    OBS_TASK_DESTROY  = 3
};

enum obs_frontend_event {
    OBS_FRONTEND_EVENT_STREAMING_STARTING = 0,
    OBS_FRONTEND_EVENT_STREAMING_STARTED,
    OBS_FRONTEND_EVENT_STREAMING_STOPPING,
    OBS_FRONTEND_EVENT_STREAMING_STOPPED,
    OBS_FRONTEND_EVENT_RECORDING_STARTING,
    OBS_FRONTEND_EVENT_RECORDING_STARTED,
    OBS_FRONTEND_EVENT_RECORDING_STOPPING,
    OBS_FRONTEND_EVENT_RECORDING_STOPPED,
    OBS_FRONTEND_EVENT_SCENE_CHANGED,
    OBS_FRONTEND_EVENT_SCENE_LIST_CHANGED,
    OBS_FRONTEND_EVENT_TRANSITION_CHANGED,
    OBS_FRONTEND_EVENT_TRANSITION_STOPPED,
    OBS_FRONTEND_EVENT_TRANSITION_LIST_CHANGED,
    OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED,
    OBS_FRONTEND_EVENT_SCENE_COLLECTION_LIST_CHANGED,
    OBS_FRONTEND_EVENT_PROFILE_CHANGED,
    OBS_FRONTEND_EVENT_PROFILE_LIST_CHANGED,
    OBS_FRONTEND_EVENT_EXIT,
    OBS_FRONTEND_EVENT_REPLAY_BUFFER_STARTING,
    OBS_FRONTEND_EVENT_REPLAY_BUFFER_STARTED,
    OBS_FRONTEND_EVENT_REPLAY_BUFFER_STOPPING,
    OBS_FRONTEND_EVENT_REPLAY_BUFFER_STOPPED,
    OBS_FRONTEND_EVENT_STUDIO_MODE_ENABLED,
    OBS_FRONTEND_EVENT_STUDIO_MODE_DISABLED,
    OBS_FRONTEND_EVENT_PREVIEW_SCENE_CHANGED,
    OBS_FRONTEND_EVENT_SCENE_COLLECTION_CLEANUP,
    OBS_FRONTEND_EVENT_FINISHED_LOADING
};

typedef void (*obs_task_t)(void *param);
typedef bool (*obs_enum_source_cb)(void *param, obs_source_t *source);
typedef void (*obs_source_enum_proc_t)(obs_source_t *parent, obs_source_t *child, void *param);
typedef void (*obs_frontend_cb)(void *private_data);
typedef void (*obs_frontend_event_cb)(enum obs_frontend_event event, void *private_data);

// libobs imports (obs.dll)
void blog(int log_level, const char *format, ...);
void bfree(void *ptr);

char *obs_module_get_config_path(obs_module_t *module, const char *file);

void obs_register_source_s(const struct obs_source_info *info, size_t size);
audio_t *obs_get_audio(void);
uint32_t audio_output_get_sample_rate(const audio_t *audio);
size_t audio_output_get_channels(const audio_t *audio);

void obs_queue_task(enum obs_task_type type, obs_task_t task, void *param, bool wait);

void obs_enum_sources(obs_enum_source_cb enum_proc, void *param);
void obs_enum_scenes(obs_enum_source_cb enum_proc, void *param);
obs_source_t *obs_get_source_by_name(const char *name);
obs_source_t *obs_source_create(const char *id, const char *name, obs_data_t *settings, obs_data_t *hotkey_data);
void obs_source_release(obs_source_t *source);
const char *obs_source_get_name(const obs_source_t *source);
const char *obs_source_get_unversioned_id(const obs_source_t *source);
uint32_t obs_source_get_output_flags(const obs_source_t *source);
bool obs_source_is_group(const obs_source_t *source);
bool obs_source_active(const obs_source_t *source);
bool obs_source_showing(const obs_source_t *source);
uint32_t obs_source_get_width(const obs_source_t *source);
uint32_t obs_source_get_height(const obs_source_t *source);

obs_source_t *obs_source_get_filter_by_name(obs_source_t *source, const char *name);
void obs_source_filter_add(obs_source_t *source, obs_source_t *filter);
void obs_source_filter_remove(obs_source_t *source, obs_source_t *filter);
void obs_source_enum_filters(obs_source_t *source, obs_source_enum_proc_t callback, void *param);
void obs_source_set_enabled(obs_source_t *source, bool enabled);
bool obs_source_enabled(const obs_source_t *source);

obs_scene_t *obs_scene_from_source(const obs_source_t *source);
obs_sceneitem_t *obs_scene_add(obs_scene_t *scene, obs_source_t *source);
obs_sceneitem_t *obs_scene_find_source(obs_scene_t *scene, const char *name);
obs_sceneitem_t *obs_scene_find_source_recursive(obs_scene_t *scene, const char *name);
bool obs_sceneitem_set_visible(obs_sceneitem_t *item, bool visible);
obs_source_t *obs_sceneitem_get_source(const obs_sceneitem_t *item);
void obs_sceneitem_get_pos(const obs_sceneitem_t *item, struct vec2 *pos);
void obs_sceneitem_set_pos(obs_sceneitem_t *item, const struct vec2 *pos);
void obs_sceneitem_get_scale(const obs_sceneitem_t *item, struct vec2 *scale);
void obs_sceneitem_get_bounds(const obs_sceneitem_t *item, struct vec2 *bounds);
void obs_sceneitem_set_bounds(obs_sceneitem_t *item, const struct vec2 *bounds);
enum obs_bounds_type obs_sceneitem_get_bounds_type(const obs_sceneitem_t *item);
void obs_sceneitem_set_bounds_type(obs_sceneitem_t *item, enum obs_bounds_type type);
void obs_sceneitem_set_bounds_alignment(obs_sceneitem_t *item, uint32_t alignment);
uint32_t obs_sceneitem_get_alignment(const obs_sceneitem_t *item);
void obs_sceneitem_get_crop(const obs_sceneitem_t *item, struct obs_sceneitem_crop *crop);
void obs_sceneitem_get_box_transform(const obs_sceneitem_t *item, struct obs_matrix4 *transform);
float obs_sceneitem_get_rot(const obs_sceneitem_t *item);

void obs_source_media_restart(obs_source_t *source);
void obs_source_media_stop(obs_source_t *source);
float obs_source_get_volume(const obs_source_t *source);
void obs_source_set_volume(obs_source_t *source, float volume);

obs_data_t *obs_data_create(void);
obs_data_t *obs_source_get_settings(const obs_source_t *source);
void obs_source_update(obs_source_t *source, obs_data_t *settings);
void obs_data_set_string(obs_data_t *data, const char *name, const char *val);
const char *obs_data_get_string(obs_data_t *data, const char *name);
void obs_data_set_int(obs_data_t *data, const char *name, long long val);
void obs_data_set_double(obs_data_t *data, const char *name, double val);
double obs_data_get_double(obs_data_t *data, const char *name);
void obs_data_set_default_double(obs_data_t *data, const char *name, double val);
void obs_data_set_bool(obs_data_t *data, const char *name, bool val);
bool obs_data_get_bool(obs_data_t *data, const char *name);
void obs_data_set_default_bool(obs_data_t *data, const char *name, bool val);
void obs_data_set_obj(obs_data_t *data, const char *name, obs_data_t *obj);
void obs_data_release(obs_data_t *data);

obs_properties_t *obs_properties_create(void);
obs_properties_t *obs_source_properties(const obs_source_t *source);
obs_property_t *obs_properties_get(obs_properties_t *props, const char *property);
void obs_properties_destroy(obs_properties_t *props);
bool obs_property_button_clicked(obs_property_t *p, void *obj);
obs_property_t *obs_properties_add_float_slider(obs_properties_t *props, const char *name, const char *description, double min, double max, double step);
obs_property_t *obs_properties_add_bool(obs_properties_t *props, const char *name, const char *description);

// obs-frontend-api imports (obs-frontend-api.dll)
void *obs_frontend_get_main_window_handle(void);
obs_source_t *obs_frontend_get_current_scene(void);
void obs_frontend_add_tools_menu_item(const char *name, obs_frontend_cb callback, void *private_data);
void obs_frontend_add_event_callback(obs_frontend_event_cb callback, void *private_data);
void obs_frontend_remove_event_callback(obs_frontend_event_cb callback, void *private_data);

#ifdef __cplusplus
}
#endif
