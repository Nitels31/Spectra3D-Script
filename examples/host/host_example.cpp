// Spectra3D Script - the API of the engine
//
// A complete example of the API: the classes of the engine (Entity, Scene,
// Camera, Light, Rigidbody, Collider, Trigger, AudioSource, Label, Button,
// Vector3, Color), the functions (the input, the time, the sound, the
// movement, the resources) and the hooks the engine calls in the script.

#include "sps/sps.h"
#include "engine.hpp"

#include <cstdio>
#include <cstring>
#include <string>

// ------------------------------------------------------------------
// the helpers
// ------------------------------------------------------------------

static engine::Engine g_engine;
static SpsContext*    g_context = nullptr;

static SpsHostClass* g_entity_class = nullptr;
static SpsHostClass* g_scene_class = nullptr;
static SpsHostClass* g_camera_class = nullptr;
static SpsHostClass* g_light_class = nullptr;
static SpsHostClass* g_rigidbody_class = nullptr;
static SpsHostClass* g_collider_class = nullptr;
static SpsHostClass* g_trigger_class = nullptr;
static SpsHostClass* g_audio_source_class = nullptr;
static SpsHostClass* g_label_class = nullptr;
static SpsHostClass* g_button_class = nullptr;
static SpsHostClass* g_vec3_class = nullptr;
static SpsHostClass* g_color_class = nullptr;
static SpsHostClass* g_sprite2d_class = nullptr;
static SpsHostClass* g_camera2d_class = nullptr;
static SpsHostClass* g_texture_class = nullptr;
static SpsHostClass* g_audio_bus_class = nullptr;


static engine::Entity* to_entity(SpsValue value) {
    return (engine::Entity*)sps_value_to_userdata(value);
}

static engine::Vec3 to_vec3(SpsValue value) {
    engine::Vec3* vec = (engine::Vec3*)sps_value_to_userdata(value);
    return vec ? *vec : engine::Vec3();
}

static engine::Color to_color(SpsValue value) {
    engine::Color* color = (engine::Color*)sps_value_to_userdata(value);
    return color ? *color : engine::Color();
}

static SpsValue make_vec3(const engine::Vec3& value) {
    engine::Vec3* copy = new engine::Vec3(value);
    return sps_host_class_new_object(g_vec3_class, copy);
}

static SpsValue make_color(const engine::Color& value) {
    engine::Color* copy = new engine::Color(value);
    return sps_host_class_new_object(g_color_class, copy);
}

// The text of a value, copied into a static buffer (the rules of the API:
// the text lives until the next call).
static std::string text_of(SpsValue value) {
    return std::string(sps_value_to_text(g_context, value));
}

// Script callbacks: a handler may be a closure value (stored heap-allocated
// here) or the name of a global function (the historical form). Both work
// everywhere a handler is accepted: timers, events, triggers, widgets.
static void* store_callable(SpsValue value) {
    return new SpsValue(value);
}

static void release_callable(void* slot) {
    delete (SpsValue*)slot;
}

static SpsValue resolve_callback(const std::string& name, void* callback) {
    if (callback) return *(SpsValue*)callback;
    if (name.empty()) return sps_nil();
    return sps_context_get_global(g_context, name.c_str());
}

static void set_callback_property(std::string& name, void*& slot, SpsValue value) {
    release_callable(slot);
    slot = nullptr;
    if (value.type == SPS_FUNCTION) {
        slot = store_callable(value);
        name.clear();
    } else {
        name = text_of(value);
    }
}

static SpsValue get_callback_property(const std::string& name, void* slot) {
    if (slot) return *(SpsValue*)slot;
    return sps_string(name.c_str());
}

static std::map<std::string, std::vector<SpsValue>> g_callable_handlers;

// ------------------------------------------------------------------
// the classes of the engine
// ------------------------------------------------------------------

// ------------------------------------------------------------------
// the Scene, the Camera and the Light
// ------------------------------------------------------------------

static SpsValue scene_get_name(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    std::string* name = (std::string*)sps_value_to_userdata(object);
    return sps_string(name ? name->c_str() : "");
}

static void scene_set_name(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    std::string* name = (std::string*)sps_value_to_userdata(object);
    if (name) *name = text_of(value);
}

static SpsValue scene_get_gravity(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    return sps_float(g_engine.gravity_);
}

static void scene_set_gravity(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    (void)object;
    g_engine.gravity_ = (float)sps_value_to_float(value);
}

static SpsValue camera_constructor(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)args;
    (void)user;
    g_engine.cameras_.push_back(engine::Camera());
    return sps_host_class_new_object(g_camera_class, &g_engine.cameras_.back());
}

static SpsValue camera_get_fov(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Camera* camera = (engine::Camera*)sps_value_to_userdata(object);
    return sps_float(camera ? camera->fov : 0.0);
}

static void camera_set_fov(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Camera* camera = (engine::Camera*)sps_value_to_userdata(object);
    if (camera) camera->fov = (float)sps_value_to_float(value);
}

static SpsValue camera_get_far(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Camera* camera = (engine::Camera*)sps_value_to_userdata(object);
    return sps_float(camera ? camera->far : 0.0);
}

static void camera_set_far(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Camera* camera = (engine::Camera*)sps_value_to_userdata(object);
    if (camera) camera->far = (float)sps_value_to_float(value);
}

static SpsValue camera_look_at(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    engine::Camera* camera = (engine::Camera*)sps_value_to_userdata(args[0]);
    if (!camera || argc < 2) return sps_nil();
    if (camera->entity) {
        engine::Vec3 target = to_vec3(args[1]);
        engine::Vec3 direction = (target - camera->entity->position).normalized();
        camera->entity->rotation = engine::Vec3(0.0f, std::atan2(direction.x, direction.z) * 57.2958f, 0.0f);
    }
    return sps_nil();
}

static SpsValue light_constructor(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)args;
    (void)user;
    g_engine.lights_.push_back(engine::Light());
    return sps_host_class_new_object(g_light_class, &g_engine.lights_.back());
}

static SpsValue light_get_type(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Light* light = (engine::Light*)sps_value_to_userdata(object);
    return sps_string(light ? light->type.c_str() : "");
}

static void light_set_type(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Light* light = (engine::Light*)sps_value_to_userdata(object);
    if (light) light->type = text_of(value);
}

static SpsValue light_get_intensity(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Light* light = (engine::Light*)sps_value_to_userdata(object);
    return sps_float(light ? light->intensity : 0.0);
}

static void light_set_intensity(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Light* light = (engine::Light*)sps_value_to_userdata(object);
    if (light) light->intensity = (float)sps_value_to_float(value);
}

static SpsValue light_get_range(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Light* light = (engine::Light*)sps_value_to_userdata(object);
    return sps_float(light ? light->range : 0.0);
}

static void light_set_range(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Light* light = (engine::Light*)sps_value_to_userdata(object);
    if (light) light->range = (float)sps_value_to_float(value);
}

// ------------------------------------------------------------------
// the Entity class
// ------------------------------------------------------------------

static SpsValue entity_constructor(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)user;
    const std::string name = argc > 0 ? text_of(args[0]) : "entity";
    return sps_host_class_new_object(g_entity_class, g_engine.create_entity(name));
}

static SpsValue entity_get_name(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Entity* entity = to_entity(object);
    return sps_string(entity ? entity->name.c_str() : "");
}

static void entity_set_name(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Entity* entity = to_entity(object);
    if (entity) entity->name = text_of(value);
}

static SpsValue entity_get_position(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Entity* entity = to_entity(object);
    return make_vec3(entity ? entity->position : engine::Vec3());
}

static void entity_set_position(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Entity* entity = to_entity(object);
    if (entity) entity->position = to_vec3(value);
}

static SpsValue entity_get_rotation(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Entity* entity = to_entity(object);
    return make_vec3(entity ? entity->rotation : engine::Vec3());
}

static void entity_set_rotation(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Entity* entity = to_entity(object);
    if (entity) entity->rotation = to_vec3(value);
}

static SpsValue entity_get_size(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Entity* entity = to_entity(object);
    return make_vec3(entity ? entity->size : engine::Vec3());
}

static void entity_set_size(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Entity* entity = to_entity(object);
    if (entity) entity->size = to_vec3(value);
}

static SpsValue entity_get_color(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Entity* entity = to_entity(object);
    return make_color(entity ? entity->color : engine::Color());
}

static void entity_set_color(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Entity* entity = to_entity(object);
    if (entity) entity->color = to_color(value);
}

static SpsValue entity_get_material(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Entity* entity = to_entity(object);
    return sps_string(entity ? entity->material.c_str() : "");
}

static void entity_set_material(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Entity* entity = to_entity(object);
    if (entity) entity->material = text_of(value);
}

static SpsValue entity_get_texture(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Entity* entity = to_entity(object);
    return sps_string(entity ? entity->texture.c_str() : "");
}

static void entity_set_texture(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Entity* entity = to_entity(object);
    if (entity) entity->texture = text_of(value);
}

static SpsValue entity_get_tag(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Entity* entity = to_entity(object);
    return sps_string(entity ? entity->tag.c_str() : "");
}

static void entity_set_tag(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Entity* entity = to_entity(object);
    if (entity) entity->tag = text_of(value);
}

static SpsValue entity_get_active(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Entity* entity = to_entity(object);
    return sps_bool(entity ? entity->active : false);
}

static void entity_set_active(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Entity* entity = to_entity(object);
    if (entity) entity->active = sps_value_to_bool(value);
}

static SpsValue entity_move(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    engine::Entity* entity = to_entity(args[0]);
    if (!entity) return sps_nil();
    if (argc > 1) entity->position.x += (float)sps_value_to_float(args[1]);
    if (argc > 2) entity->position.y += (float)sps_value_to_float(args[2]);
    if (argc > 3) entity->position.z += (float)sps_value_to_float(args[3]);
    return sps_nil();
}

static SpsValue entity_rotate(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    engine::Entity* entity = to_entity(args[0]);
    if (!entity) return sps_nil();
    if (argc > 1) entity->rotation.x += (float)sps_value_to_float(args[1]);
    if (argc > 2) entity->rotation.y += (float)sps_value_to_float(args[2]);
    if (argc > 3) entity->rotation.z += (float)sps_value_to_float(args[3]);
    return sps_nil();
}

static SpsValue entity_scale(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    engine::Entity* entity = to_entity(args[0]);
    if (!entity) return sps_nil();
    if (argc > 1) entity->size.x *= (float)sps_value_to_float(args[1]);
    if (argc > 2) entity->size.y *= (float)sps_value_to_float(args[2]);
    if (argc > 3) entity->size.z *= (float)sps_value_to_float(args[3]);
    return sps_nil();
}

static SpsValue entity_look_at(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    engine::Entity* entity = to_entity(args[0]);
    if (!entity) return sps_nil();
    engine::Vec3 target;
    if (argc > 1 && sps_value_to_host_class(args[1]) == g_vec3_class) {
        target = to_vec3(args[1]);
    } else {
        target = engine::Vec3((float)sps_value_to_float(args[1]), (float)sps_value_to_float(args[2]),
                              (float)sps_value_to_float(args[3]));
    }
    engine::Vec3 direction = (target - entity->position).normalized();
    entity->rotation = engine::Vec3(0.0f, std::atan2(direction.x, direction.z) * 57.2958f, 0.0f);
    return sps_nil();
}

static SpsValue entity_destroy(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)user;
    engine::Entity* entity = to_entity(args[0]);
    if (entity) entity->active = false;
    return sps_nil();
}

// ------------------------------------------------------------------
// the Scene class
// ------------------------------------------------------------------

static SpsValue scene_constructor(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)args;
    (void)user;
    return sps_host_class_new_object(g_scene_class, new std::string("scene"));
}

static SpsValue scene_find(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 1) return sps_nil();
    engine::Entity* entity = g_engine.find_entity(text_of(args[0]));
    if (!entity) return sps_nil();
    return sps_host_class_new_object(g_entity_class, entity);
}

static SpsValue scene_count(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)args;
    (void)user;
    return sps_int((int64_t)g_engine.entities_.size());
}

// ------------------------------------------------------------------
// the Rigidbody class
// ------------------------------------------------------------------

static SpsValue rigidbody_constructor(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    engine::Rigidbody body;
    if (argc > 0) body.entity = to_entity(args[0]);
    g_engine.rigidbodies_.push_back(body);
    return sps_host_class_new_object(g_rigidbody_class, &g_engine.rigidbodies_.back());
}

static SpsValue rigidbody_get_velocity(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Rigidbody* body = (engine::Rigidbody*)sps_value_to_userdata(object);
    return make_vec3(body ? body->velocity : engine::Vec3());
}

static void rigidbody_set_velocity(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Rigidbody* body = (engine::Rigidbody*)sps_value_to_userdata(object);
    if (body) body->velocity = to_vec3(value);
}

static SpsValue rigidbody_get_mass(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Rigidbody* body = (engine::Rigidbody*)sps_value_to_userdata(object);
    return sps_float(body ? body->mass : 0.0);
}

static void rigidbody_set_mass(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Rigidbody* body = (engine::Rigidbody*)sps_value_to_userdata(object);
    if (body) body->mass = (float)sps_value_to_float(value);
}

static SpsValue rigidbody_get_gravity(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Rigidbody* body = (engine::Rigidbody*)sps_value_to_userdata(object);
    return sps_float(body ? body->gravity : 0.0);
}

static void rigidbody_set_gravity(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Rigidbody* body = (engine::Rigidbody*)sps_value_to_userdata(object);
    if (body) body->gravity = (float)sps_value_to_float(value);
}

static SpsValue rigidbody_get_kinematic(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Rigidbody* body = (engine::Rigidbody*)sps_value_to_userdata(object);
    return sps_bool(body ? body->kinematic : false);
}

static void rigidbody_set_kinematic(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Rigidbody* body = (engine::Rigidbody*)sps_value_to_userdata(object);
    if (body) body->kinematic = sps_value_to_bool(value);
}

static SpsValue rigidbody_apply_force(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    engine::Rigidbody* body = (engine::Rigidbody*)sps_value_to_userdata(args[0]);
    if (!body) return sps_nil();
    if (argc > 1) body->force.x += (float)sps_value_to_float(args[1]);
    if (argc > 2) body->force.y += (float)sps_value_to_float(args[2]);
    if (argc > 3) body->force.z += (float)sps_value_to_float(args[3]);
    return sps_nil();
}

static SpsValue rigidbody_set_velocity(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    engine::Rigidbody* body = (engine::Rigidbody*)sps_value_to_userdata(args[0]);
    if (body) body->velocity = to_vec3(args[1]);
    return sps_nil();
}

// ------------------------------------------------------------------
// the Collider class
// ------------------------------------------------------------------

static SpsValue collider_constructor(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    engine::Collider collider;
    if (argc > 0) collider.entity = to_entity(args[0]);
    g_engine.colliders_.push_back(collider);
    return sps_host_class_new_object(g_collider_class, &g_engine.colliders_.back());
}

static SpsValue collider_get_shape(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Collider* collider = (engine::Collider*)sps_value_to_userdata(object);
    return sps_string(collider ? collider->shape.c_str() : "");
}

static void collider_set_shape(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Collider* collider = (engine::Collider*)sps_value_to_userdata(object);
    if (collider) collider->shape = text_of(value);
}

static SpsValue collider_get_size(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Collider* collider = (engine::Collider*)sps_value_to_userdata(object);
    return make_vec3(collider ? collider->size : engine::Vec3());
}

static void collider_set_size(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Collider* collider = (engine::Collider*)sps_value_to_userdata(object);
    if (collider) collider->size = to_vec3(value);
}

static SpsValue collider_get_radius(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Collider* collider = (engine::Collider*)sps_value_to_userdata(object);
    return sps_float(collider ? collider->radius : 0.0);
}

static void collider_set_radius(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Collider* collider = (engine::Collider*)sps_value_to_userdata(object);
    if (collider) collider->radius = (float)sps_value_to_float(value);
}

static SpsValue collider_get_is_trigger(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Collider* collider = (engine::Collider*)sps_value_to_userdata(object);
    return sps_bool(collider ? collider->isTrigger : false);
}

static void collider_set_is_trigger(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Collider* collider = (engine::Collider*)sps_value_to_userdata(object);
    if (collider) collider->isTrigger = sps_value_to_bool(value);
}

// ------------------------------------------------------------------
// the Trigger class
// ------------------------------------------------------------------

static SpsValue trigger_constructor(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    engine::Trigger trigger;
    if (argc > 0) trigger.entity = to_entity(args[0]);
    g_engine.triggers_.push_back(trigger);
    return sps_host_class_new_object(g_trigger_class, &g_engine.triggers_.back());
}

static SpsValue trigger_get_size(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Trigger* trigger = (engine::Trigger*)sps_value_to_userdata(object);
    return make_vec3(trigger ? trigger->size : engine::Vec3());
}

static void trigger_set_size(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Trigger* trigger = (engine::Trigger*)sps_value_to_userdata(object);
    if (trigger) trigger->size = to_vec3(value);
}

static SpsValue trigger_get_on_enter(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Trigger* trigger = (engine::Trigger*)sps_value_to_userdata(object);
    if (!trigger) return sps_string("");
    return get_callback_property(trigger->onEnter, trigger->onEnterCallback);
}

static void trigger_set_on_enter(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Trigger* trigger = (engine::Trigger*)sps_value_to_userdata(object);
    if (trigger) set_callback_property(trigger->onEnter, trigger->onEnterCallback, value);
}

static SpsValue trigger_get_on_exit(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Trigger* trigger = (engine::Trigger*)sps_value_to_userdata(object);
    if (!trigger) return sps_string("");
    return get_callback_property(trigger->onExit, trigger->onExitCallback);
}

static void trigger_set_on_exit(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Trigger* trigger = (engine::Trigger*)sps_value_to_userdata(object);
    if (trigger) set_callback_property(trigger->onExit, trigger->onExitCallback, value);
}

// ------------------------------------------------------------------
// the AudioSource class
// ------------------------------------------------------------------

static SpsValue audio_source_constructor(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)args;
    (void)user;
    engine::AudioSource* source = new engine::AudioSource();
    g_engine.sources_.push_back(source);
    return sps_host_class_new_object(g_audio_source_class, source);
}

static SpsValue audio_source_get_sound(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::AudioSource* source = (engine::AudioSource*)sps_value_to_userdata(object);
    return sps_string(source ? source->sound.c_str() : "");
}

static void audio_source_set_sound(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::AudioSource* source = (engine::AudioSource*)sps_value_to_userdata(object);
    if (source) source->sound = text_of(value);
}

static SpsValue audio_source_get_volume(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::AudioSource* source = (engine::AudioSource*)sps_value_to_userdata(object);
    return sps_float(source ? source->volume : 0.0);
}

static void audio_source_set_volume(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::AudioSource* source = (engine::AudioSource*)sps_value_to_userdata(object);
    if (source) source->volume = (float)sps_value_to_float(value);
}

static SpsValue audio_source_get_pitch(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::AudioSource* source = (engine::AudioSource*)sps_value_to_userdata(object);
    return sps_float(source ? source->pitch : 0.0);
}

static void audio_source_set_pitch(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::AudioSource* source = (engine::AudioSource*)sps_value_to_userdata(object);
    if (source) source->pitch = (float)sps_value_to_float(value);
}

static SpsValue audio_source_get_loop(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::AudioSource* source = (engine::AudioSource*)sps_value_to_userdata(object);
    return sps_bool(source ? source->loop : false);
}

static void audio_source_set_loop(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::AudioSource* source = (engine::AudioSource*)sps_value_to_userdata(object);
    if (source) source->loop = sps_value_to_bool(value);
}

static SpsValue audio_source_get_bus(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::AudioSource* source = (engine::AudioSource*)sps_value_to_userdata(object);
    return sps_string(source ? source->bus.c_str() : "");
}

static void audio_source_set_bus(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::AudioSource* source = (engine::AudioSource*)sps_value_to_userdata(object);
    if (source) source->bus = text_of(value);
}

static SpsValue audio_source_play(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)user;
    engine::AudioSource* source = (engine::AudioSource*)sps_value_to_userdata(args[0]);
    if (!source) return sps_nil();
    source->playing = true;
    source->paused = false;
    g_engine.play_sound(source->sound, g_engine.effective_volume(*source),
                        g_engine.effective_pitch(*source));
    return sps_nil();
}

static SpsValue audio_source_stop(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)user;
    engine::AudioSource* source = (engine::AudioSource*)sps_value_to_userdata(args[0]);
    if (!source) return sps_nil();
    source->playing = false;
    source->paused = false;
    g_engine.stop_sound(source->sound);
    return sps_nil();
}

static SpsValue audio_source_pause(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)user;
    engine::AudioSource* source = (engine::AudioSource*)sps_value_to_userdata(args[0]);
    if (!source || !source->playing) return sps_nil();
    source->playing = false;
    source->paused = true;
    g_engine.stop_sound(source->sound);
    return sps_nil();
}

static SpsValue audio_source_resume(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)user;
    engine::AudioSource* source = (engine::AudioSource*)sps_value_to_userdata(args[0]);
    if (!source || !source->paused) return sps_nil();
    source->playing = true;
    source->paused = false;
    g_engine.play_sound(source->sound, g_engine.effective_volume(*source),
                        g_engine.effective_pitch(*source));
    return sps_nil();
}

static SpsValue audio_source_is_playing(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)user;
    engine::AudioSource* source = (engine::AudioSource*)sps_value_to_userdata(args[0]);
    return sps_bool(source ? source->playing : false);
}

// ------------------------------------------------------------------
// the AudioBus class
// ------------------------------------------------------------------

static engine::AudioBus* to_audio_bus(SpsValue value) {
    return (engine::AudioBus*)sps_value_to_userdata(value);
}

static SpsValue audio_bus_constructor(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)user;
    const std::string name = argc > 0 ? text_of(args[0]) : "bus";
    return sps_host_class_new_object(g_audio_bus_class, g_engine.create_bus(name));
}

static SpsValue audio_bus_get_name(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::AudioBus* bus = to_audio_bus(object);
    return sps_string(bus ? bus->name.c_str() : "");
}

static SpsValue audio_bus_get_volume(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::AudioBus* bus = to_audio_bus(object);
    return sps_float(bus ? bus->volume : 0.0);
}

static void audio_bus_set_volume(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::AudioBus* bus = to_audio_bus(object);
    if (bus) bus->volume = (float)sps_value_to_float(value);
}

static SpsValue audio_bus_get_muted(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::AudioBus* bus = to_audio_bus(object);
    return sps_bool(bus ? bus->muted : false);
}

static void audio_bus_set_muted(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::AudioBus* bus = to_audio_bus(object);
    if (bus) bus->muted = sps_value_to_bool(value);
}

static SpsValue audio_bus_get_pitch(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::AudioBus* bus = to_audio_bus(object);
    return sps_float(bus ? bus->pitch : 0.0);
}

static void audio_bus_set_pitch(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::AudioBus* bus = to_audio_bus(object);
    if (bus) bus->pitch = (float)sps_value_to_float(value);
}

static SpsValue audio_bus_set_volume(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    engine::AudioBus* bus = to_audio_bus(args[0]);
    if (!bus || argc < 2) return sps_nil();
    bus->volume = (float)sps_value_to_float(args[1]);
    return sps_nil();
}

static SpsValue audio_bus_set_muted(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    engine::AudioBus* bus = to_audio_bus(args[0]);
    if (!bus || argc < 2) return sps_nil();
    bus->muted = sps_value_to_bool(args[1]);
    return sps_nil();
}

// The volume of all the sources of the bus.
static SpsValue audio_bus_set_volume_all(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    engine::AudioBus* bus = to_audio_bus(args[0]);
    if (!bus || argc < 2) return sps_nil();
    g_engine.bus_set_volume_all(*bus, (float)sps_value_to_float(args[1]));
    return sps_nil();
}

// The bus plays the sources that are on it.
static SpsValue audio_bus_play(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    engine::AudioBus* bus = to_audio_bus(args[0]);
    if (!bus) return sps_nil();
    const std::string sound = argc > 1 ? text_of(args[1]) : "";
    g_engine.bus_play(*bus, sound);
    return sps_nil();
}

static SpsValue audio_bus_stop(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)user;
    engine::AudioBus* bus = to_audio_bus(args[0]);
    if (!bus) return sps_nil();
    g_engine.bus_stop(*bus);
    return sps_nil();
}

static SpsValue audio_bus_pause(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)user;
    engine::AudioBus* bus = to_audio_bus(args[0]);
    if (!bus) return sps_nil();
    g_engine.bus_pause(*bus);
    return sps_nil();
}

static SpsValue audio_bus_resume(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)user;
    engine::AudioBus* bus = to_audio_bus(args[0]);
    if (!bus) return sps_nil();
    g_engine.bus_resume(*bus);
    return sps_nil();
}

// ------------------------------------------------------------------
// the Label and the Button classes
// ------------------------------------------------------------------

static SpsValue label_constructor(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)args;
    (void)user;
    g_engine.labels_.push_back(engine::Label());
    return sps_host_class_new_object(g_label_class, &g_engine.labels_.back());
}

static SpsValue label_get_text(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Label* label = (engine::Label*)sps_value_to_userdata(object);
    return sps_string(label ? label->text.c_str() : "");
}

static void label_set_text(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Label* label = (engine::Label*)sps_value_to_userdata(object);
    if (label) label->text = text_of(value);
}

static SpsValue label_get_position(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Label* label = (engine::Label*)sps_value_to_userdata(object);
    return make_vec3(label ? label->position : engine::Vec3());
}

static void label_set_position(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Label* label = (engine::Label*)sps_value_to_userdata(object);
    if (label) label->position = to_vec3(value);
}

static SpsValue button_constructor(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)args;
    (void)user;
    g_engine.buttons_.push_back(engine::Button());
    return sps_host_class_new_object(g_button_class, &g_engine.buttons_.back());
}

static SpsValue button_get_text(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Button* button = (engine::Button*)sps_value_to_userdata(object);
    return sps_string(button ? button->text.c_str() : "");
}

static void button_set_text(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Button* button = (engine::Button*)sps_value_to_userdata(object);
    if (button) button->text = text_of(value);
}

static SpsValue button_get_on_click(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Button* button = (engine::Button*)sps_value_to_userdata(object);
    if (!button) return sps_string("");
    return get_callback_property(button->onClick, button->onClickCallback);
}

static void button_set_on_click(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Button* button = (engine::Button*)sps_value_to_userdata(object);
    if (button) set_callback_property(button->onClick, button->onClickCallback, value);
}

// ------------------------------------------------------------------
// the Vector3 and the Color classes
// ------------------------------------------------------------------

static SpsValue vec3_constructor(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    engine::Vec3* vec = new engine::Vec3();
    if (argc > 0) vec->x = (float)sps_value_to_float(args[0]);
    if (argc > 1) vec->y = (float)sps_value_to_float(args[1]);
    if (argc > 2) vec->z = (float)sps_value_to_float(args[2]);
    return sps_host_class_new_object(g_vec3_class, vec);
}

static SpsValue vec3_get_x(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Vec3* vec = (engine::Vec3*)sps_value_to_userdata(object);
    return sps_float(vec ? vec->x : 0.0);
}

static void vec3_set_x(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Vec3* vec = (engine::Vec3*)sps_value_to_userdata(object);
    if (vec) vec->x = (float)sps_value_to_float(value);
}

static SpsValue vec3_get_y(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Vec3* vec = (engine::Vec3*)sps_value_to_userdata(object);
    return sps_float(vec ? vec->y : 0.0);
}

static void vec3_set_y(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Vec3* vec = (engine::Vec3*)sps_value_to_userdata(object);
    if (vec) vec->y = (float)sps_value_to_float(value);
}

static SpsValue vec3_get_z(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Vec3* vec = (engine::Vec3*)sps_value_to_userdata(object);
    return sps_float(vec ? vec->z : 0.0);
}

static void vec3_set_z(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Vec3* vec = (engine::Vec3*)sps_value_to_userdata(object);
    if (vec) vec->z = (float)sps_value_to_float(value);
}

static SpsValue color_constructor(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    engine::Color* color = new engine::Color();
    if (argc > 0) color->r = (float)sps_value_to_float(args[0]);
    if (argc > 1) color->g = (float)sps_value_to_float(args[1]);
    if (argc > 2) color->b = (float)sps_value_to_float(args[2]);
    if (argc > 3) color->a = (float)sps_value_to_float(args[3]);
    return sps_host_class_new_object(g_color_class, color);
}

static SpsValue color_get_r(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Color* color = (engine::Color*)sps_value_to_userdata(object);
    return sps_float(color ? color->r : 0.0);
}

static void color_set_r(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Color* color = (engine::Color*)sps_value_to_userdata(object);
    if (color) color->r = (float)sps_value_to_float(value);
}

static SpsValue color_get_g(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Color* color = (engine::Color*)sps_value_to_userdata(object);
    return sps_float(color ? color->g : 0.0);
}

static void color_set_g(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Color* color = (engine::Color*)sps_value_to_userdata(object);
    if (color) color->g = (float)sps_value_to_float(value);
}

static SpsValue color_get_b(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Color* color = (engine::Color*)sps_value_to_userdata(object);
    return sps_float(color ? color->b : 0.0);
}

static void color_set_b(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Color* color = (engine::Color*)sps_value_to_userdata(object);
    if (color) color->b = (float)sps_value_to_float(value);
}

static SpsValue color_get_a(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Color* color = (engine::Color*)sps_value_to_userdata(object);
    return sps_float(color ? color->a : 0.0);
}

static void color_set_a(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Color* color = (engine::Color*)sps_value_to_userdata(object);
    if (color) color->a = (float)sps_value_to_float(value);
}

// ------------------------------------------------------------------
// the Sprite2D, the Camera2D and the Texture classes
// ------------------------------------------------------------------

static engine::Sprite2D* to_sprite2d(SpsValue value) {
    return (engine::Sprite2D*)sps_value_to_userdata(value);
}

static engine::Camera2D* to_camera2d(SpsValue value) {
    return (engine::Camera2D*)sps_value_to_userdata(value);
}

static engine::Texture* to_texture(SpsValue value) {
    return (engine::Texture*)sps_value_to_userdata(value);
}

static SpsValue sprite2d_constructor(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)args;
    (void)user;
    engine::Sprite2D* sprite = new engine::Sprite2D();
    g_engine.sprites_.push_back(sprite);
    return sps_host_class_new_object(g_sprite2d_class, sprite);
}

static SpsValue sprite2d_get_x(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Sprite2D* sprite = to_sprite2d(object);
    return sps_float(sprite ? sprite->x : 0.0);
}

static void sprite2d_set_x(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Sprite2D* sprite = to_sprite2d(object);
    if (sprite) sprite->x = (float)sps_value_to_float(value);
}

static SpsValue sprite2d_get_y(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Sprite2D* sprite = to_sprite2d(object);
    return sps_float(sprite ? sprite->y : 0.0);
}

static void sprite2d_set_y(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Sprite2D* sprite = to_sprite2d(object);
    if (sprite) sprite->y = (float)sps_value_to_float(value);
}

static SpsValue sprite2d_get_width(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Sprite2D* sprite = to_sprite2d(object);
    return sps_float(sprite ? sprite->width : 0.0);
}

static void sprite2d_set_width(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Sprite2D* sprite = to_sprite2d(object);
    if (sprite) sprite->width = (float)sps_value_to_float(value);
}

static SpsValue sprite2d_get_height(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Sprite2D* sprite = to_sprite2d(object);
    return sps_float(sprite ? sprite->height : 0.0);
}

static void sprite2d_set_height(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Sprite2D* sprite = to_sprite2d(object);
    if (sprite) sprite->height = (float)sps_value_to_float(value);
}

static SpsValue sprite2d_get_rotation(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Sprite2D* sprite = to_sprite2d(object);
    return sps_float(sprite ? sprite->rotation : 0.0);
}

static void sprite2d_set_rotation(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Sprite2D* sprite = to_sprite2d(object);
    if (sprite) sprite->rotation = (float)sps_value_to_float(value);
}

static SpsValue sprite2d_get_visible(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Sprite2D* sprite = to_sprite2d(object);
    return sps_bool(sprite ? sprite->visible : false);
}

static void sprite2d_set_visible(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Sprite2D* sprite = to_sprite2d(object);
    if (sprite) sprite->visible = sps_value_to_bool(value);
}

static SpsValue sprite2d_get_z_index(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Sprite2D* sprite = to_sprite2d(object);
    return sps_int(sprite ? sprite->zIndex : 0);
}

static void sprite2d_set_z_index(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Sprite2D* sprite = to_sprite2d(object);
    if (sprite) sprite->zIndex = (int)sps_value_to_int(value);
}

static SpsValue sprite2d_get_texture(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Sprite2D* sprite = to_sprite2d(object);
    return sps_string(sprite ? sprite->texture.c_str() : "");
}

static void sprite2d_set_texture(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Sprite2D* sprite = to_sprite2d(object);
    if (sprite) sprite->texture = text_of(value);
}

static SpsValue sprite2d_get_tint(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Sprite2D* sprite = to_sprite2d(object);
    return make_color(sprite ? sprite->tint : engine::Color());
}

static void sprite2d_set_tint(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Sprite2D* sprite = to_sprite2d(object);
    if (sprite) sprite->tint = to_color(value);
}

static SpsValue sprite2d_get_flip_x(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Sprite2D* sprite = to_sprite2d(object);
    return sps_bool(sprite ? sprite->flipX : false);
}

static void sprite2d_set_flip_x(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Sprite2D* sprite = to_sprite2d(object);
    if (sprite) sprite->flipX = sps_value_to_bool(value);
}

static SpsValue sprite2d_get_flip_y(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Sprite2D* sprite = to_sprite2d(object);
    return sps_bool(sprite ? sprite->flipY : false);
}

static void sprite2d_set_flip_y(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Sprite2D* sprite = to_sprite2d(object);
    if (sprite) sprite->flipY = sps_value_to_bool(value);
}

static SpsValue sprite2d_draw(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)user;
    engine::Sprite2D* sprite = to_sprite2d(args[0]);
    if (!sprite) return sps_nil();
    printf("[render] draw sprite %s at (%.1f, %.1f) %.1fx%.1f z %d (%s)\n", sprite->texture.c_str(),
           sprite->x, sprite->y, sprite->width, sprite->height, sprite->zIndex,
           engine::color_text(sprite->tint).c_str());
    return sps_nil();
}

static SpsValue sprite2d_set_texture(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    engine::Sprite2D* sprite = to_sprite2d(args[0]);
    if (!sprite || argc < 2) return sps_nil();
    sprite->texture = text_of(args[1]);
    return sps_nil();
}

static SpsValue sprite2d_set_position(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    engine::Sprite2D* sprite = to_sprite2d(args[0]);
    if (!sprite || argc < 3) return sps_nil();
    sprite->x = (float)sps_value_to_float(args[1]);
    sprite->y = (float)sps_value_to_float(args[2]);
    return sps_nil();
}

static SpsValue sprite2d_set_size(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    engine::Sprite2D* sprite = to_sprite2d(args[0]);
    if (!sprite || argc < 3) return sps_nil();
    sprite->width = (float)sps_value_to_float(args[1]);
    sprite->height = (float)sps_value_to_float(args[2]);
    return sps_nil();
}

static SpsValue sprite2d_set_color(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    engine::Sprite2D* sprite = to_sprite2d(args[0]);
    if (!sprite || argc < 2) return sps_nil();
    sprite->tint = to_color(args[1]);
    return sps_nil();
}

static SpsValue sprite2d_is_visible(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)user;
    engine::Sprite2D* sprite = to_sprite2d(args[0]);
    return sps_bool(sprite ? sprite->visible : false);
}

static SpsValue camera2d_constructor(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)args;
    (void)user;
    engine::Camera2D* camera = new engine::Camera2D();
    g_engine.cameras2d_.push_back(camera);
    return sps_host_class_new_object(g_camera2d_class, camera);
}

static SpsValue camera2d_get_x(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Camera2D* camera = to_camera2d(object);
    return sps_float(camera ? camera->x : 0.0);
}

static void camera2d_set_x(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Camera2D* camera = to_camera2d(object);
    if (camera) camera->x = (float)sps_value_to_float(value);
}

static SpsValue camera2d_get_y(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Camera2D* camera = to_camera2d(object);
    return sps_float(camera ? camera->y : 0.0);
}

static void camera2d_set_y(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Camera2D* camera = to_camera2d(object);
    if (camera) camera->y = (float)sps_value_to_float(value);
}

static SpsValue camera2d_get_zoom(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Camera2D* camera = to_camera2d(object);
    return sps_float(camera ? camera->zoom : 0.0);
}

static void camera2d_set_zoom(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Camera2D* camera = to_camera2d(object);
    if (camera) camera->zoom = (float)sps_value_to_float(value);
}

static SpsValue camera2d_get_rotation(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Camera2D* camera = to_camera2d(object);
    return sps_float(camera ? camera->rotation : 0.0);
}

static void camera2d_set_rotation(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Camera2D* camera = to_camera2d(object);
    if (camera) camera->rotation = (float)sps_value_to_float(value);
}

// The camera follows an entity or a sprite.
static SpsValue camera2d_follow(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    engine::Camera2D* camera = to_camera2d(args[0]);
    if (!camera || argc < 2) return sps_nil();
    camera->entity = nullptr;
    camera->sprite = nullptr;
    if (sps_value_to_host_class(args[1]) == g_entity_class) {
        camera->entity = to_entity(args[1]);
    } else if (sps_value_to_host_class(args[1]) == g_sprite2d_class) {
        camera->sprite = to_sprite2d(args[1]);
    }
    g_engine.update_camera(*camera);
    return sps_nil();
}

// The camera looks at the point of the world.
static SpsValue camera2d_look_at(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    engine::Camera2D* camera = to_camera2d(args[0]);
    if (!camera || argc < 3) return sps_nil();
    camera->entity = nullptr;
    camera->sprite = nullptr;
    camera->x = (float)sps_value_to_float(args[1]);
    camera->y = (float)sps_value_to_float(args[2]);
    return sps_nil();
}

// The camera returns to the start.
static SpsValue camera2d_reset(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)user;
    engine::Camera2D* camera = to_camera2d(args[0]);
    if (!camera) return sps_nil();
    camera->entity = nullptr;
    camera->sprite = nullptr;
    camera->x = 0.0f;
    camera->y = 0.0f;
    camera->zoom = 1.0f;
    camera->rotation = 0.0f;
    return sps_nil();
}

static SpsValue camera2d_world_to_screen(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    engine::Camera2D* camera = to_camera2d(args[0]);
    if (!camera) return sps_nil();
    float x = argc > 1 ? (float)sps_value_to_float(args[1]) : 0.0f;
    float y = argc > 2 ? (float)sps_value_to_float(args[2]) : 0.0f;
    g_engine.update_camera(*camera);
    return make_vec3(g_engine.camera_world_to_screen(*camera, x, y));
}

static SpsValue camera2d_screen_to_world(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    engine::Camera2D* camera = to_camera2d(args[0]);
    if (!camera) return sps_nil();
    float x = argc > 1 ? (float)sps_value_to_float(args[1]) : 0.0f;
    float y = argc > 2 ? (float)sps_value_to_float(args[2]) : 0.0f;
    g_engine.update_camera(*camera);
    return make_vec3(g_engine.camera_screen_to_world(*camera, x, y));
}

static SpsValue texture_constructor(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    engine::Texture* texture = new engine::Texture();
    if (argc > 0) texture->name = text_of(args[0]);
    if (argc > 1) texture->width = (int)sps_value_to_int(args[1]);
    if (argc > 2) texture->height = (int)sps_value_to_int(args[2]);
    g_engine.textures_.push_back(texture);
    return sps_host_class_new_object(g_texture_class, texture);
}

static SpsValue texture_get_name(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Texture* texture = to_texture(object);
    return sps_string(texture ? texture->name.c_str() : "");
}

static SpsValue texture_get_width(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Texture* texture = to_texture(object);
    return sps_int(texture ? texture->width : 0);
}

static SpsValue texture_get_height(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Texture* texture = to_texture(object);
    return sps_int(texture ? texture->height : 0);
}

// ------------------------------------------------------------------
// the functions of the engine
// ------------------------------------------------------------------

static SpsValue native_log(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)user;
    for (int i = 0; i < argc; i++) {
        printf("[engine] %s\n", sps_value_to_text(context, args[i]));
    }
    return sps_nil();
}

static SpsValue native_down_key(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 1) return sps_bool(false);
    return sps_bool(g_engine.down_key(text_of(args[0])));
}

static SpsValue native_just_pressed(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 1) return sps_bool(false);
    return sps_bool(g_engine.was_just_pressed(text_of(args[0])));
}

static SpsValue native_just_released(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 1) return sps_bool(false);
    return sps_bool(g_engine.was_just_released(text_of(args[0])));
}

static SpsValue native_mouse_x(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)args;
    (void)user;
    return sps_float(g_engine.mouse_x());
}

static SpsValue native_mouse_y(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)args;
    (void)user;
    return sps_float(g_engine.mouse_y());
}

static SpsValue native_mouse_down(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    int button = argc > 0 ? (int)sps_value_to_int(args[0]) : 0;
    return sps_bool(g_engine.mouse_down(button));
}

static SpsValue native_gamepad_down(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_bool(false);
    return sps_bool(g_engine.gamepad_down((int)sps_value_to_int(args[0]),
                                         (int)sps_value_to_int(args[1])));
}

static SpsValue native_gamepad_axis(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_float(0.0);
    return sps_float(g_engine.gamepad_axis((int)sps_value_to_int(args[0]),
                                           (int)sps_value_to_int(args[1])));
}

static SpsValue native_delta_time(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)args;
    (void)user;
    return sps_float(g_engine.delta_time());
}

static SpsValue native_time(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)args;
    (void)user;
    return sps_float(g_engine.time());
}

static SpsValue native_play_sound(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 1) return sps_nil();
    float volume = argc > 1 ? (float)sps_value_to_float(args[1]) : 1.0f;
    float pitch = argc > 2 ? (float)sps_value_to_float(args[2]) : 1.0f;
    g_engine.play_sound(text_of(args[0]), volume, pitch);
    return sps_nil();
}

static SpsValue native_stop_sound(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 1) return sps_nil();
    g_engine.stop_sound(text_of(args[0]));
    return sps_nil();
}

static SpsValue native_sound_playing(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 1) return sps_bool(false);
    return sps_bool(g_engine.sound_playing(text_of(args[0])));
}

static SpsValue native_set_volume(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_nil();
    g_engine.set_volume(text_of(args[0]), (float)sps_value_to_float(args[1]));
    return sps_nil();
}

static SpsValue native_vec3(SpsContext* context, int argc, const SpsValue* args, void* user) {
    return vec3_constructor(context, argc, args, user);
}

static SpsValue native_color(SpsContext* context, int argc, const SpsValue* args, void* user) {
    return color_constructor(context, argc, args, user);
}

static SpsValue native_vec3_add(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_nil();
    return make_vec3(to_vec3(args[0]) + to_vec3(args[1]));
}

static SpsValue native_vec3_sub(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_nil();
    return make_vec3(to_vec3(args[0]) - to_vec3(args[1]));
}

static SpsValue native_vec3_mul(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_nil();
    if (sps_value_type(args[1]) == SPS_FLOAT || sps_value_type(args[1]) == SPS_INT) {
        return make_vec3(to_vec3(args[0]) * (float)sps_value_to_float(args[1]));
    }
    return make_vec3(to_vec3(args[0]) * to_vec3(args[1]));
}

static SpsValue native_vec3_dot(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_float(0.0);
    return sps_float(engine::Vec3::dot(to_vec3(args[0]), to_vec3(args[1])));
}

static SpsValue native_vec3_cross(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_nil();
    return make_vec3(engine::Vec3::cross(to_vec3(args[0]), to_vec3(args[1])));
}

static SpsValue native_vec3_length(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 1) return sps_float(0.0);
    return sps_float(to_vec3(args[0]).length());
}

static SpsValue native_vec3_normalize(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 1) return sps_nil();
    return make_vec3(to_vec3(args[0]).normalized());
}

static SpsValue native_vec3_lerp(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 3) return sps_nil();
    return make_vec3(engine::Vec3::lerp(to_vec3(args[0]), to_vec3(args[1]),
                                        (float)sps_value_to_float(args[2])));
}

static SpsValue native_distance(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_float(0.0);
    return sps_float((to_vec3(args[0]) - to_vec3(args[1])).length());
}

static SpsValue native_clamp(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 3) return sps_float(0.0);
    double value = sps_value_to_float(args[0]);
    double low = sps_value_to_float(args[1]);
    double high = sps_value_to_float(args[2]);
    if (value < low) value = low;
    if (value > high) value = high;
    return sps_float(value);
}

static SpsValue native_load_material(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)user;
    if (argc < 1) return sps_string("");
    printf("[assets] the material %s is loaded\n", sps_value_to_text(context, args[0]));
    return sps_string(sps_value_to_text(context, args[0]));
}

static SpsValue native_load_texture(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)user;
    if (argc < 1) return sps_string("");
    printf("[assets] the texture %s is loaded\n", sps_value_to_text(context, args[0]));
    // with the size of the texture it returns the object of the texture
    if (argc > 2) return texture_constructor(context, argc, args, user);
    return sps_string(sps_value_to_text(context, args[0]));
}

static SpsValue native_load_model(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)user;
    if (argc < 1) return sps_nil();
    printf("[assets] the model %s is loaded\n", sps_value_to_text(context, args[0]));
    return sps_nil();
}

static SpsValue native_show_message(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)user;
    if (argc < 1) return sps_nil();
    printf("[ui] %s\n", sps_value_to_text(context, args[0]));
    return sps_nil();
}

// ------------------------------------------------------------------
// the 2D render
// ------------------------------------------------------------------

static SpsValue native_render_begin(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)args;
    (void)user;
    g_engine.render_begin();
    return sps_nil();
}

static SpsValue native_render_end(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)args;
    (void)user;
    g_engine.render_end();
    return sps_nil();
}

static SpsValue native_render_clear(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)args;
    (void)user;
    if (argc < 1) return sps_nil();
    g_engine.render_clear(to_color(args[0]));
    return sps_nil();
}

static SpsValue native_render_draw_sprite(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)user;
    if (argc < 1) return sps_nil();
    g_engine.render_draw_sprite(to_sprite2d(args[0]));
    return sps_nil();
}

static SpsValue native_render_draw_text(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 5) return sps_nil();
    const std::string text = text_of(args[0]);
    float x = (float)sps_value_to_float(args[1]);
    float y = (float)sps_value_to_float(args[2]);
    float size = (float)sps_value_to_float(args[3]);
    g_engine.render_draw_text(text, x, y, size, to_color(args[4]));
    return sps_nil();
}

static SpsValue native_render_set_viewport(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 4) return sps_nil();
    g_engine.render_set_viewport((float)sps_value_to_float(args[0]),
                                  (float)sps_value_to_float(args[1]),
                                  (float)sps_value_to_float(args[2]),
                                  (float)sps_value_to_float(args[3]));
    return sps_nil();
}

static SpsValue native_render_draw_line(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 5) return sps_nil();
    g_engine.render_draw_line((float)sps_value_to_float(args[0]), (float)sps_value_to_float(args[1]),
                               (float)sps_value_to_float(args[2]), (float)sps_value_to_float(args[3]),
                               to_color(args[4]));
    return sps_nil();
}

static SpsValue native_render_draw_rect(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 6) return sps_nil();
    g_engine.render_draw_rect((float)sps_value_to_float(args[0]), (float)sps_value_to_float(args[1]),
                              (float)sps_value_to_float(args[2]), (float)sps_value_to_float(args[3]),
                              to_color(args[4]), sps_value_to_bool(args[5]));
    return sps_nil();
}

static SpsValue native_render_draw_circle(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 5) return sps_nil();
    g_engine.render_draw_circle((float)sps_value_to_float(args[0]), (float)sps_value_to_float(args[1]),
                                 (float)sps_value_to_float(args[2]), to_color(args[3]),
                                 sps_value_to_bool(args[4]));
    return sps_nil();
}

// ------------------------------------------------------------------
// the buses of the audio
// ------------------------------------------------------------------

static SpsValue native_create_bus(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 1) return sps_nil();
    return sps_host_class_new_object(g_audio_bus_class, g_engine.create_bus(text_of(args[0])));
}

static SpsValue native_get_bus(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 1) return sps_nil();
    engine::AudioBus* bus = g_engine.find_bus(text_of(args[0]));
    if (!bus) return sps_nil();
    return sps_host_class_new_object(g_audio_bus_class, bus);
}

static SpsValue native_set_master_volume(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 1) return sps_nil();
    g_engine.set_master_volume((float)sps_value_to_float(args[0]));
    return sps_nil();
}

static SpsValue native_get_master_volume(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)args;
    (void)user;
    return sps_float(g_engine.master_volume());
}

static SpsValue native_set_bus_volume(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_nil();
    engine::AudioBus* bus = g_engine.find_bus(text_of(args[0]));
    if (!bus) return sps_nil();
    bus->volume = (float)sps_value_to_float(args[1]);
    return sps_nil();
}

static SpsValue native_mute_bus(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_nil();
    engine::AudioBus* bus = g_engine.find_bus(text_of(args[0]));
    if (!bus) return sps_nil();
    bus->muted = sps_value_to_bool(args[1]);
    return sps_nil();
}

// The names of the buses.
static SpsValue native_list_buses(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)argc;
    (void)args;
    (void)user;
    SpsValue result = sps_value_list(context, 0, nullptr);
    for (const std::string& name : g_engine.bus_names()) {
        sps_value_list_append(context, result, sps_string(name.c_str()));
    }
    return result;
}

// ------------------------------------------------------------------
// the interface and the layers
// ------------------------------------------------------------------

static SpsHostClass* g_panel_class = nullptr;
static SpsHostClass* g_image_class = nullptr;

static SpsValue panel_constructor(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)args;
    (void)user;
    g_engine.panels_.push_back(engine::Panel());
    return sps_host_class_new_object(g_panel_class, &g_engine.panels_.back());
}

static SpsValue panel_get_position(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Panel* panel = (engine::Panel*)sps_value_to_userdata(object);
    return make_vec3(panel ? panel->position : engine::Vec3());
}

static void panel_set_position(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Panel* panel = (engine::Panel*)sps_value_to_userdata(object);
    if (panel) panel->position = to_vec3(value);
}

static SpsValue panel_get_size(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Panel* panel = (engine::Panel*)sps_value_to_userdata(object);
    return make_vec3(panel ? panel->size : engine::Vec3());
}

static void panel_set_size(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Panel* panel = (engine::Panel*)sps_value_to_userdata(object);
    if (panel) panel->size = to_vec3(value);
}

static SpsValue panel_get_color(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Panel* panel = (engine::Panel*)sps_value_to_userdata(object);
    return make_color(panel ? panel->color : engine::Color());
}

static void panel_set_color(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Panel* panel = (engine::Panel*)sps_value_to_userdata(object);
    if (panel) panel->color = to_color(value);
}

static SpsValue panel_get_on_hover(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Panel* panel = (engine::Panel*)sps_value_to_userdata(object);
    if (!panel) return sps_string("");
    return get_callback_property(panel->onHover, panel->onHoverCallback);
}

static void panel_set_on_hover(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Panel* panel = (engine::Panel*)sps_value_to_userdata(object);
    if (panel) set_callback_property(panel->onHover, panel->onHoverCallback, value);
}

static SpsValue image_constructor(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)args;
    (void)user;
    g_engine.images_.push_back(engine::Image());
    return sps_host_class_new_object(g_image_class, &g_engine.images_.back());
}

static SpsValue image_get_texture(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Image* image = (engine::Image*)sps_value_to_userdata(object);
    return sps_string(image ? image->texture.c_str() : "");
}

static void image_set_texture(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Image* image = (engine::Image*)sps_value_to_userdata(object);
    if (image) image->texture = text_of(value);
}

static SpsValue image_get_position(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Image* image = (engine::Image*)sps_value_to_userdata(object);
    return make_vec3(image ? image->position : engine::Vec3());
}

static void image_set_position(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Image* image = (engine::Image*)sps_value_to_userdata(object);
    if (image) image->position = to_vec3(value);
}

static SpsValue image_get_size(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Image* image = (engine::Image*)sps_value_to_userdata(object);
    return make_vec3(image ? image->size : engine::Vec3());
}

static void image_set_size(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Image* image = (engine::Image*)sps_value_to_userdata(object);
    if (image) image->size = to_vec3(value);
}

static SpsValue image_get_color(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Image* image = (engine::Image*)sps_value_to_userdata(object);
    return make_color(image ? image->color : engine::Color());
}

static void image_set_color(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Image* image = (engine::Image*)sps_value_to_userdata(object);
    if (image) image->color = to_color(value);
}

// The layer of an entity and of a collider.
static SpsValue entity_get_layer(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Entity* entity = to_entity(object);
    return sps_int(entity ? entity->layer : 0);
}

static void entity_set_layer(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Entity* entity = to_entity(object);
    if (entity) entity->layer = (int)sps_value_to_int(value);
}

static SpsValue collider_get_layer(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Collider* collider = (engine::Collider*)sps_value_to_userdata(object);
    return sps_int(collider ? collider->layer : 0);
}

static void collider_set_layer(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Collider* collider = (engine::Collider*)sps_value_to_userdata(object);
    if (collider) collider->layer = (int)sps_value_to_int(value);
}

static SpsValue collider_get_mask(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Collider* collider = (engine::Collider*)sps_value_to_userdata(object);
    return sps_int(collider ? collider->mask : -1);
}

static void collider_set_mask(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Collider* collider = (engine::Collider*)sps_value_to_userdata(object);
    if (collider) collider->mask = (int)sps_value_to_int(value);
}

// ------------------------------------------------------------------
// the quaternions, the matrices and the input actions
// ------------------------------------------------------------------

static SpsHostClass* g_quat_class = nullptr;
static SpsHostClass* g_mat4_class = nullptr;

static engine::Quaternion* to_quat(SpsValue value) {
    return (engine::Quaternion*)sps_value_to_userdata(value);
}

static engine::Matrix4* to_mat4(SpsValue value) {
    return (engine::Matrix4*)sps_value_to_userdata(value);
}

static SpsValue quat_constructor(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    engine::Quaternion* quat = new engine::Quaternion();
    if (argc > 0) quat->x = (float)sps_value_to_float(args[0]);
    if (argc > 1) quat->y = (float)sps_value_to_float(args[1]);
    if (argc > 2) quat->z = (float)sps_value_to_float(args[2]);
    if (argc > 3) quat->w = (float)sps_value_to_float(args[3]);
    return sps_host_class_new_object(g_quat_class, quat);
}

static SpsValue quat_from_euler(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 3) return sps_nil();
    engine::Quaternion* quat = new engine::Quaternion(
        engine::Quaternion::from_euler((float)sps_value_to_float(args[0]),
                                      (float)sps_value_to_float(args[1]),
                                      (float)sps_value_to_float(args[2])));
    return sps_host_class_new_object(g_quat_class, quat);
}

static SpsValue quat_get_x(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Quaternion* quat = to_quat(object);
    return sps_float(quat ? quat->x : 0.0);
}

static void quat_set_x(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Quaternion* quat = to_quat(object);
    if (quat) quat->x = (float)sps_value_to_float(value);
}

static SpsValue quat_get_y(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Quaternion* quat = to_quat(object);
    return sps_float(quat ? quat->y : 0.0);
}

static void quat_set_y(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Quaternion* quat = to_quat(object);
    if (quat) quat->y = (float)sps_value_to_float(value);
}

static SpsValue quat_get_z(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Quaternion* quat = to_quat(object);
    return sps_float(quat ? quat->z : 0.0);
}

static void quat_set_z(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Quaternion* quat = to_quat(object);
    if (quat) quat->z = (float)sps_value_to_float(value);
}

static SpsValue quat_get_w(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Quaternion* quat = to_quat(object);
    return sps_float(quat ? quat->w : 0.0);
}

static void quat_set_w(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Quaternion* quat = to_quat(object);
    if (quat) quat->w = (float)sps_value_to_float(value);
}

static SpsValue quat_multiply(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_nil();
    engine::Quaternion* a = to_quat(args[0]);
    engine::Quaternion* b = to_quat(args[1]);
    if (!a || !b) return sps_nil();
    engine::Quaternion* result = new engine::Quaternion(a->multiplied(*b));
    return sps_host_class_new_object(g_quat_class, result);
}

static SpsValue quat_normalize(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)user;
    engine::Quaternion* quat = to_quat(args[0]);
    if (!quat) return sps_nil();
    engine::Quaternion* result = new engine::Quaternion(quat->normalized());
    return sps_host_class_new_object(g_quat_class, result);
}

static SpsValue quat_rotate(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_nil();
    engine::Quaternion* quat = to_quat(args[0]);
    if (!quat) return sps_nil();
    return make_vec3(quat->rotate(to_vec3(args[1])));
}

static SpsValue quat_slerp(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 3) return sps_nil();
    engine::Quaternion* a = to_quat(args[0]);
    engine::Quaternion* b = to_quat(args[1]);
    if (!a || !b) return sps_nil();
    engine::Quaternion* result =
        new engine::Quaternion(engine::Quaternion::slerp(*a, *b, (float)sps_value_to_float(args[2])));
    return sps_host_class_new_object(g_quat_class, result);
}

static SpsValue mat4_constructor(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)args;
    (void)user;
    return sps_host_class_new_object(g_mat4_class, new engine::Matrix4());
}

static SpsValue mat4_translation(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 1) return sps_nil();
    engine::Matrix4* result = new engine::Matrix4(engine::Matrix4::translation(to_vec3(args[0])));
    return sps_host_class_new_object(g_mat4_class, result);
}

static SpsValue mat4_scaling(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 1) return sps_nil();
    engine::Matrix4* result = new engine::Matrix4(engine::Matrix4::scaling(to_vec3(args[0])));
    return sps_host_class_new_object(g_mat4_class, result);
}

static SpsValue mat4_rotation(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 1) return sps_nil();
    engine::Quaternion* quat = to_quat(args[0]);
    if (!quat) return sps_nil();
    engine::Matrix4* result = new engine::Matrix4(engine::Matrix4::rotation(*quat));
    return sps_host_class_new_object(g_mat4_class, result);
}

static SpsValue mat4_perspective(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 4) return sps_nil();
    engine::Matrix4* result = new engine::Matrix4(engine::Matrix4::perspective(
        (float)sps_value_to_float(args[0]), (float)sps_value_to_float(args[1]),
        (float)sps_value_to_float(args[2]), (float)sps_value_to_float(args[3])));
    return sps_host_class_new_object(g_mat4_class, result);
}

static SpsValue mat4_multiply(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_nil();
    engine::Matrix4* a = to_mat4(args[0]);
    engine::Matrix4* b = to_mat4(args[1]);
    if (!a || !b) return sps_nil();
    engine::Matrix4* result = new engine::Matrix4(a->multiplied(*b));
    return sps_host_class_new_object(g_mat4_class, result);
}

static SpsValue mat4_transform(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_nil();
    engine::Matrix4* matrix = to_mat4(args[0]);
    if (!matrix) return sps_nil();
    return make_vec3(matrix->transform(to_vec3(args[1])));
}

// The actions of the input: a named key that can be rebound.
static SpsValue native_bind_action(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_nil();
    g_engine.bind_action(text_of(args[0]), text_of(args[1]));
    return sps_nil();
}

static SpsValue native_down_action(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 1) return sps_bool(false);
    return sps_bool(g_engine.down_action(text_of(args[0])));
}

static SpsValue native_just_pressed_action(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 1) return sps_bool(false);
    return sps_bool(g_engine.was_just_pressed(g_engine.action_key(text_of(args[0]))));
}

static SpsValue native_action_key(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 1) return sps_string("");
    // the text has to stay valid until the next call
    static char buffer[128];
    const std::string key = g_engine.action_key(text_of(args[0]));
    snprintf(buffer, sizeof(buffer), "%s", key.c_str());
    return sps_string(buffer);
}

// ------------------------------------------------------------------
// the shaders and the materials
// ------------------------------------------------------------------

static SpsHostClass* g_shader_class = nullptr;
static SpsHostClass* g_material_class = nullptr;

static engine::Shader* to_shader(SpsValue value) {
    return (engine::Shader*)sps_value_to_userdata(value);
}

static engine::Material* to_material(SpsValue value) {
    return (engine::Material*)sps_value_to_userdata(value);
}

static SpsValue shader_constructor(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    engine::Shader shader;
    if (argc > 0) shader.name = text_of(args[0]);
    g_engine.shaders_.push_back(shader);
    printf("[shader] the shader %s is compiled\n", g_engine.shaders_.back().name.c_str());
    return sps_host_class_new_object(g_shader_class, &g_engine.shaders_.back());
}

static SpsValue shader_get_name(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Shader* shader = to_shader(object);
    return sps_string(shader ? shader->name.c_str() : "");
}

static SpsValue shader_set_float(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_nil();
    engine::Shader* shader = to_shader(args[0]);
    if (shader) shader->floats[text_of(args[1])] = (float)sps_value_to_float(args[2]);
    return sps_nil();
}

static SpsValue shader_set_vec3(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_nil();
    engine::Shader* shader = to_shader(args[0]);
    if (shader) shader->vectors[text_of(args[1])] = to_vec3(args[2]);
    return sps_nil();
}

static SpsValue shader_set_int(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_nil();
    engine::Shader* shader = to_shader(args[0]);
    if (shader) shader->integers[text_of(args[1])] = (int)sps_value_to_int(args[2]);
    return sps_nil();
}

static SpsValue shader_set_bool(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_nil();
    engine::Shader* shader = to_shader(args[0]);
    if (shader) shader->integers[text_of(args[1])] = sps_value_to_bool(args[2]) ? 1 : 0;
    return sps_nil();
}

static SpsValue shader_set_texture(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_nil();
    engine::Shader* shader = to_shader(args[0]);
    if (shader) shader->textures[text_of(args[1])] = text_of(args[2]);
    return sps_nil();
}

static SpsValue material_constructor(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    engine::Material material;
    if (argc > 0) material.name = text_of(args[0]);
    g_engine.materials_.push_back(material);
    printf("[material] the material %s is loaded\n", g_engine.materials_.back().name.c_str());
    return sps_host_class_new_object(g_material_class, &g_engine.materials_.back());
}

static SpsValue material_get_name(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Material* material = to_material(object);
    return sps_string(material ? material->name.c_str() : "");
}

static SpsValue material_get_color(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Material* material = to_material(object);
    return make_color(material ? material->color : engine::Color());
}

static void material_set_color(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Material* material = to_material(object);
    if (material) material->color = to_color(value);
}

static SpsValue material_get_shininess(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Material* material = to_material(object);
    return sps_float(material ? material->shininess : 0.0);
}

static void material_set_shininess(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Material* material = to_material(object);
    if (material) material->shininess = (float)sps_value_to_float(value);
}

static SpsValue material_get_shader(SpsContext* context, SpsValue object, void* user) {
    (void)context;
    (void)user;
    engine::Material* material = to_material(object);
    if (!material || !material->shader) return sps_nil();
    return sps_host_class_new_object(g_shader_class, material->shader);
}

static void material_set_shader(SpsContext* context, SpsValue object, SpsValue value, void* user) {
    (void)context;
    (void)user;
    engine::Material* material = to_material(object);
    if (material) material->shader = to_shader(value);
}

// The uniforms of the material are sent to the shader.
static SpsValue material_set_float(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_nil();
    engine::Material* material = to_material(args[0]);
    if (material) material->uniforms[text_of(args[1])] = (float)sps_value_to_float(args[2]);
    return sps_nil();
}

static SpsValue material_set_vec3(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_nil();
    engine::Material* material = to_material(args[0]);
    if (material) {
        engine::Shader* shader = material->shader;
        if (shader) shader->vectors[text_of(args[1])] = to_vec3(args[2]);
    }
    return sps_nil();
}

static SpsValue material_set_texture(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_nil();
    engine::Material* material = to_material(args[0]);
    if (material && material->shader) {
        material->shader->textures[text_of(args[1])] = text_of(args[2]);
    }
    return sps_nil();
}

// ------------------------------------------------------------------
// the events, the timers and the physics
// ------------------------------------------------------------------

static SpsValue native_on(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_nil();
    if (args[1].type == SPS_FUNCTION) {
        g_callable_handlers[text_of(args[0])].push_back(args[1]);
    } else {
        g_engine.on(text_of(args[0]), text_of(args[1]));
    }
    return sps_nil();
}

static SpsValue native_off(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_nil();
    if (args[1].type == SPS_FUNCTION) {
        auto found = g_callable_handlers.find(text_of(args[0]));
        if (found != g_callable_handlers.end()) {
            std::vector<SpsValue>& list = found->second;
            for (size_t i = 0; i < list.size(); i++) {
                if (list[i].as.pointer == args[1].as.pointer) {
                    list.erase(list.begin() + (long)i);
                    return sps_nil();
                }
            }
        }
        return sps_nil();
    }
    g_engine.off(text_of(args[0]), text_of(args[1]));
    return sps_nil();
}

// emit(event, value) - the engine calls the functions of the script
static SpsValue native_emit(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)user;
    if (argc < 1) return sps_nil();
    const std::string event = text_of(args[0]);
    SpsValue value = argc > 1 ? args[1] : sps_nil();

    const std::vector<SpsValue> callable = g_callable_handlers[event];
    for (const SpsValue& hook : callable) {
        SpsValue result;
        sps_call(context, hook, 1, &value, &result);
    }
    for (const std::string& function : g_engine.listeners(event)) {
        SpsValue hook = sps_context_get_global(context, function.c_str());
        if (hook.type != SPS_FUNCTION) continue;
        SpsValue result;
        sps_call(context, hook, 1, &value, &result);
    }
    return sps_nil();
}

static int add_script_timer(SpsValue handler, double seconds, bool repeat) {
    const bool is_callable = handler.type == SPS_FUNCTION;
    int id = g_engine.add_timer(is_callable ? std::string("") : text_of(handler), seconds, repeat);
    if (is_callable) {
        for (engine::Timer& timer : g_engine.timers_) {
            if (timer.id == id) timer.callback = store_callable(handler);
        }
    }
    return id;
}

static SpsValue native_after(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_int(0);
    return sps_int(add_script_timer(args[1], sps_value_to_float(args[0]), false));
}

static SpsValue native_every(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_int(0);
    return sps_int(add_script_timer(args[1], sps_value_to_float(args[0]), true));
}

static SpsValue native_cancel_timer(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 1) return sps_nil();
    g_engine.cancel_timer((int)sps_value_to_int(args[0]));
    return sps_nil();
}

// The hit of the raycast is a dictionary: entity, point, normal, distance.
static SpsValue native_raycast(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_nil();

    engine::Vec3 origin;
    engine::Vec3 direction;
    if (sps_value_to_host_class(args[0]) == g_vec3_class) {
        origin = to_vec3(args[0]);
        direction = to_vec3(args[1]);
    } else {
        origin = engine::Vec3((float)sps_value_to_float(args[0]), (float)sps_value_to_float(args[1]),
                              (float)sps_value_to_float(args[2]));
        direction = engine::Vec3((float)sps_value_to_float(args[3]), (float)sps_value_to_float(args[4]),
                                 (float)sps_value_to_float(args[5]));
    }
    float distance = 1000.0f;
    int mask = -1;
    if (sps_value_to_host_class(args[0]) == g_vec3_class) {
        if (argc > 2) distance = (float)sps_value_to_float(args[2]);
        if (argc > 3) mask = (int)sps_value_to_int(args[3]);
    } else {
        if (argc > 6) distance = (float)sps_value_to_float(args[6]);
        if (argc > 7) mask = (int)sps_value_to_int(args[7]);
    }

    engine::RaycastHit hit = g_engine.raycast(origin, direction, distance, mask);
    if (!hit.entity) return sps_nil();

    SpsValue entity = sps_host_class_new_object(g_entity_class, hit.entity);
    SpsValue point = make_vec3(hit.point);
    SpsValue normal = make_vec3(hit.normal);
    SpsValue distance_value = sps_float(hit.distance);

    SpsValue item = sps_value_list(context, 0, nullptr);
    sps_value_list_append(context, item, entity);
    sps_value_list_append(context, item, point);
    sps_value_list_append(context, item, normal);
    sps_value_list_append(context, item, distance_value);
    return item;
}

static SpsValue native_apply_impulse(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_nil();
    engine::Entity* entity = to_entity(args[0]);
    if (!entity) return sps_nil();
    engine::Vec3 impulse;
    if (sps_value_to_host_class(args[1]) == g_vec3_class) {
        impulse = to_vec3(args[1]);
    } else {
        impulse = engine::Vec3((float)sps_value_to_float(args[1]), (float)sps_value_to_float(args[2]),
                               (float)sps_value_to_float(args[3]));
    }
    for (engine::Rigidbody& body : g_engine.rigidbodies_) {
        if (body.entity == entity) {
            body.velocity = body.velocity + impulse * (1.0f / (body.mass > 0.0f ? body.mass : 1.0f));
        }
    }
    return sps_nil();
}

static SpsValue native_set_gravity(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 1) return sps_nil();
    g_engine.gravity_ = (float)sps_value_to_float(args[0]);
    return sps_nil();
}

static SpsValue native_get_gravity(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)args;
    (void)user;
    return sps_float(g_engine.gravity_);
}

// ------------------------------------------------------------------
// the entities
// ------------------------------------------------------------------

static SpsValue native_create_entity(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 1) return sps_nil();
    return sps_host_class_new_object(g_entity_class, g_engine.create_entity(text_of(args[0])));
}

static SpsValue native_clone(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 1) return sps_nil();
    engine::Entity* source = to_entity(args[0]);
    if (!source) return sps_nil();
    const std::string name = argc > 1 ? text_of(args[1]) : source->name + "_copy";
    return sps_host_class_new_object(g_entity_class, g_engine.clone_entity(source, name));
}

static SpsValue native_set_parent(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_nil();
    engine::Entity* child = to_entity(args[0]);
    engine::Entity* parent = to_entity(args[1]);
    if (!child || !parent) return sps_nil();
    child->parent = parent;
    parent->children.push_back(child);
    return sps_nil();
}

static SpsValue native_find_by_tag(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 1) return sps_nil();
    std::vector<engine::Entity*> found = g_engine.find_by_tag(text_of(args[0]));
    if (found.empty()) return sps_nil();
    return sps_host_class_new_object(g_entity_class, found.front());
}

static SpsValue native_find_all_by_tag(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)user;
    if (argc < 1) return sps_nil();
    SpsValue result = sps_value_list(context, 0, nullptr);
    for (engine::Entity* entity : g_engine.find_by_tag(text_of(args[0]))) {
        sps_value_list_append(context, result, sps_host_class_new_object(g_entity_class, entity));
    }
    return result;
}

// ------------------------------------------------------------------
// the screen, the animations and the system
// ------------------------------------------------------------------

static SpsValue native_screen_to_world(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_nil();
    return make_vec3(g_engine.screen_to_world((float)sps_value_to_float(args[0]),
                                             (float)sps_value_to_float(args[1])));
}

static SpsValue native_world_to_screen(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 1) return sps_nil();
    return make_vec3(g_engine.world_to_screen(to_vec3(args[0])));
}

static SpsValue native_set_cursor_visible(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 1) return sps_nil();
    g_engine.cursor_visible_ = sps_value_to_bool(args[0]);
    return sps_nil();
}

static SpsValue native_play_animation(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_nil();
    engine::Animation animation;
    animation.entity = to_entity(args[0]);
    animation.name = text_of(args[1]);
    animation.playing = true;
    animation.loop = argc > 2 && sps_value_to_bool(args[2]);
    g_engine.animations_.push_back(animation);
    printf("[anim] play %s\n", animation.name.c_str());
    return sps_nil();
}

static SpsValue native_stop_animation(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_nil();
    for (engine::Animation& animation : g_engine.animations_) {
        if (animation.entity == to_entity(args[0]) && animation.name == text_of(args[1])) {
            animation.playing = false;
        }
    }
    return sps_nil();
}

static SpsValue native_emit_particles(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 1) return sps_nil();
    printf("[fx] the particles %s are emitted\n", sps_value_to_text(context, args[0]));
    return sps_nil();
}

static SpsValue native_get_fps(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)args;
    (void)user;
    return sps_int(g_engine.fps());
}

static SpsValue native_frame(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)args;
    (void)user;
    return sps_int(g_engine.frame());
}

static SpsValue native_set_time_scale(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 1) return sps_nil();
    g_engine.set_time_scale((float)sps_value_to_float(args[0]));
    return sps_nil();
}

static SpsValue native_pause_game(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)args;
    (void)user;
    g_engine.set_paused(true);
    return sps_nil();
}

static SpsValue native_resume_game(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)args;
    (void)user;
    g_engine.set_paused(false);
    return sps_nil();
}

static SpsValue native_platform(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)argc;
    (void)args;
    (void)user;
    return sps_string("windows");
}

static SpsValue native_log_warning(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)user;
    if (argc < 1) return sps_nil();
    printf("[warning] %s\n", sps_value_to_text(context, args[0]));
    return sps_nil();
}

static SpsValue native_log_error(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)user;
    if (argc < 1) return sps_nil();
    fprintf(stderr, "[error] %s\n", sps_value_to_text(context, args[0]));
    return sps_nil();
}

// callFunction(name, ...) - the script calls another function of the script
static SpsValue native_call_function(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)user;
    if (argc < 1) return sps_nil();
    SpsValue function = sps_context_get_global(context, text_of(args[0]).c_str());
    if (function.type != SPS_FUNCTION) return sps_nil();
    SpsValue result;
    if (!sps_call(context, function, argc - 1, args + 1, &result)) return sps_nil();
    return result;
}

// ------------------------------------------------------------------
// the utilities
// ------------------------------------------------------------------

static SpsValue native_lerp(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 3) return sps_float(0.0);
    double a = sps_value_to_float(args[0]);
    double b = sps_value_to_float(args[1]);
    double t = sps_value_to_float(args[2]);
    return sps_float(a + (b - a) * t);
}

static SpsValue native_move_towards(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 3) return sps_float(0.0);
    double value = sps_value_to_float(args[0]);
    double target = sps_value_to_float(args[1]);
    double step = sps_value_to_float(args[2]);
    if (value < target) return sps_float(value + step < target ? value + step : target);
    if (value > target) return sps_float(value - step > target ? value - step : target);
    return sps_float(target);
}

static SpsValue native_wrap(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 3) return sps_float(0.0);
    double value = sps_value_to_float(args[0]);
    double low = sps_value_to_float(args[1]);
    double high = sps_value_to_float(args[2]);
    double range = high - low;
    if (range == 0.0) return sps_float(low);
    return sps_float(value - range * std::floor((value - low) / range));
}

static SpsValue native_sign(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 1) return sps_float(0.0);
    double value = sps_value_to_float(args[0]);
    return sps_float(value > 0.0 ? 1.0 : (value < 0.0 ? -1.0 : 0.0));
}

static SpsValue native_repeat(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    if (argc < 2) return sps_float(0.0);
    double value = sps_value_to_float(args[0]);
    double length = sps_value_to_float(args[1]);
    if (length == 0.0) return sps_float(0.0);
    return sps_float(value - length * std::floor(value / length));
}

static SpsValue native_random_point(SpsContext* context, int argc, const SpsValue* args, void* user) {
    (void)context;
    (void)user;
    float radius = argc > 0 ? (float)sps_value_to_float(args[0]) : 1.0f;
    float angle = (float)rand() / (float)RAND_MAX * 6.28318f;
    float distance = (float)rand() / (float)RAND_MAX * radius;
    return make_vec3(engine::Vec3(std::cos(angle) * distance, 0.0f, std::sin(angle) * distance));
}

// ------------------------------------------------------------------
// the hooks of the script
// ------------------------------------------------------------------

// Calls the function of the script by its name, if the script has it.
static bool call_hook(const char* name, int argc, const SpsValue* args) {
    SpsValue hook = sps_context_get_global(g_context, name);
    if (hook.type != SPS_FUNCTION) return false;
    SpsValue result;
    sps_call(g_context, hook, argc, args, &result);
    return true;
}

// The engine calls these when the scene lives.
static void run_frame() {
    SpsValue delta = sps_float(g_engine.delta_time());
    call_hook("on_update", 1, &delta);
    g_engine.advance(g_engine.delta_time());

    // the timers of the script
    for (auto it = g_engine.timers_.begin(); it != g_engine.timers_.end();) {
        it->remaining -= g_engine.delta_time();
        if (it->remaining > 0.0) {
            ++it;
            continue;
        }
        const std::string function = it->function;
        void* callback = it->callback;
        const bool repeat = it->repeat;
        if (it->repeat) {
            it->remaining = it->interval;
            ++it;
        } else {
            it = g_engine.timers_.erase(it);
        }
        SpsValue hook = resolve_callback(function, callback);
        if (hook.type == SPS_FUNCTION) {
            SpsValue result;
            sps_call(g_context, hook, 0, nullptr, &result);
        }
        if (!repeat && callback) release_callable(callback);
    }
}

// The engine checks the widgets of the interface and calls the script.
static void check_widgets() {
    for (engine::Panel& panel : g_engine.panels_) {
        if (panel.onHover.empty() && !panel.onHoverCallback) continue;
        if (!engine::Engine::inside(panel.position, panel.size, g_engine.mouse_x(), g_engine.mouse_y())) {
            continue;
        }
        SpsValue hook = resolve_callback(panel.onHover, panel.onHoverCallback);
        if (hook.type == SPS_FUNCTION) {
            SpsValue result;
            sps_call(g_context, hook, 0, nullptr, &result);
        }
    }
}

// The engine checks the triggers and calls the script.
static void check_triggers() {
    for (engine::Entity* entity : g_engine.entities_) {
        if (!entity->active) continue;
        std::vector<engine::Trigger*> triggers = g_engine.overlapping(entity);
        for (engine::Trigger* trigger : triggers) {
            if (trigger->onEnter.empty() && !trigger->onEnterCallback) continue;
            SpsValue hook = resolve_callback(trigger->onEnter, trigger->onEnterCallback);
            if (hook.type != SPS_FUNCTION) continue;
            SpsValue value = sps_host_class_new_object(g_entity_class, entity);
            SpsValue result;
            sps_call(g_context, hook, 1, &value, &result);
        }
    }
}

// ------------------------------------------------------------------
// the engine
// ------------------------------------------------------------------

static void on_error(SpsContext* context, const char* message, const char* stack, void* user) {
    (void)context;
    (void)stack;
    (void)user;
    fprintf(stderr, "[engine] the script failed: %s\n", message);
}

int main(int argc, char** argv) {
    const char* script = argc > 1 ? argv[1] : "examples/host/game.sps";

    g_context = sps_context_new();
    if (!g_context) {
        fprintf(stderr, "cannot create the context\n");
        return 1;
    }
    sps_context_set_error_handler(g_context, on_error, NULL);

    // --- the classes ---
    g_vec3_class = sps_host_class_new(g_context, "Vector3");
    sps_host_class_property(g_vec3_class, "x", vec3_get_x, vec3_set_x, NULL);
    sps_host_class_property(g_vec3_class, "y", vec3_get_y, vec3_set_y, NULL);
    sps_host_class_property(g_vec3_class, "z", vec3_get_z, vec3_set_z, NULL);

    g_color_class = sps_host_class_new(g_context, "Color");
    sps_host_class_property(g_color_class, "r", color_get_r, color_set_r, NULL);
    sps_host_class_property(g_color_class, "g", color_get_g, color_set_g, NULL);
    sps_host_class_property(g_color_class, "b", color_get_b, color_set_b, NULL);
    sps_host_class_property(g_color_class, "a", color_get_a, color_set_a, NULL);

    g_entity_class = sps_host_class_new(g_context, "Entity");
    sps_host_class_constructor(g_entity_class, entity_constructor, NULL);
    sps_host_class_method(g_entity_class, "move", entity_move, NULL);
    sps_host_class_method(g_entity_class, "rotate", entity_rotate, NULL);
    sps_host_class_method(g_entity_class, "scale", entity_scale, NULL);
    sps_host_class_method(g_entity_class, "lookAt", entity_look_at, NULL);
    sps_host_class_method(g_entity_class, "destroy", entity_destroy, NULL);
    sps_host_class_property(g_entity_class, "name", entity_get_name, entity_set_name, NULL);
    sps_host_class_property(g_entity_class, "position", entity_get_position, entity_set_position, NULL);
    sps_host_class_property(g_entity_class, "rotation", entity_get_rotation, entity_set_rotation, NULL);
    sps_host_class_property(g_entity_class, "size", entity_get_size, entity_set_size, NULL);
    sps_host_class_property(g_entity_class, "color", entity_get_color, entity_set_color, NULL);
    sps_host_class_property(g_entity_class, "material", entity_get_material, entity_set_material, NULL);
    sps_host_class_property(g_entity_class, "texture", entity_get_texture, entity_set_texture, NULL);
    sps_host_class_property(g_entity_class, "tag", entity_get_tag, entity_set_tag, NULL);
    sps_host_class_property(g_entity_class, "active", entity_get_active, entity_set_active, NULL);
    sps_host_class_property(g_entity_class, "layer", entity_get_layer, entity_set_layer, NULL);

    g_scene_class = sps_host_class_new(g_context, "Scene");
    sps_host_class_constructor(g_scene_class, scene_constructor, NULL);
    sps_host_class_method(g_scene_class, "find", scene_find, NULL);
    sps_host_class_method(g_scene_class, "count", scene_count, NULL);
    sps_host_class_property(g_scene_class, "name", scene_get_name, scene_set_name, NULL);
    sps_host_class_property(g_scene_class, "gravity", scene_get_gravity, scene_set_gravity, NULL);

    g_camera_class = sps_host_class_new(g_context, "Camera");
    sps_host_class_constructor(g_camera_class, camera_constructor, NULL);
    sps_host_class_method(g_camera_class, "lookAt", camera_look_at, NULL);
    sps_host_class_property(g_camera_class, "fov", camera_get_fov, camera_set_fov, NULL);
    sps_host_class_property(g_camera_class, "far", camera_get_far, camera_set_far, NULL);

    g_light_class = sps_host_class_new(g_context, "Light");
    sps_host_class_constructor(g_light_class, light_constructor, NULL);
    sps_host_class_property(g_light_class, "type", light_get_type, light_set_type, NULL);
    sps_host_class_property(g_light_class, "intensity", light_get_intensity, light_set_intensity, NULL);
    sps_host_class_property(g_light_class, "range", light_get_range, light_set_range, NULL);

    g_rigidbody_class = sps_host_class_new(g_context, "Rigidbody");
    sps_host_class_constructor(g_rigidbody_class, rigidbody_constructor, NULL);
    sps_host_class_method(g_rigidbody_class, "applyForce", rigidbody_apply_force, NULL);
    sps_host_class_method(g_rigidbody_class, "setVelocity", rigidbody_set_velocity, NULL);
    sps_host_class_property(g_rigidbody_class, "velocity", rigidbody_get_velocity,
                             rigidbody_set_velocity, NULL);
    sps_host_class_property(g_rigidbody_class, "mass", rigidbody_get_mass, rigidbody_set_mass, NULL);
    sps_host_class_property(g_rigidbody_class, "gravity", rigidbody_get_gravity,
                             rigidbody_set_gravity, NULL);
    sps_host_class_property(g_rigidbody_class, "kinematic", rigidbody_get_kinematic,
                             rigidbody_set_kinematic, NULL);

    g_collider_class = sps_host_class_new(g_context, "Collider");
    sps_host_class_constructor(g_collider_class, collider_constructor, NULL);
    sps_host_class_property(g_collider_class, "shape", collider_get_shape, collider_set_shape, NULL);
    sps_host_class_property(g_collider_class, "size", collider_get_size, collider_set_size, NULL);
    sps_host_class_property(g_collider_class, "radius", collider_get_radius,
                             collider_set_radius, NULL);
    sps_host_class_property(g_collider_class, "isTrigger", collider_get_is_trigger,
                             collider_set_is_trigger, NULL);
    sps_host_class_property(g_collider_class, "layer", collider_get_layer, collider_set_layer, NULL);
    sps_host_class_property(g_collider_class, "mask", collider_get_mask, collider_set_mask, NULL);

    g_trigger_class = sps_host_class_new(g_context, "Trigger");
    sps_host_class_constructor(g_trigger_class, trigger_constructor, NULL);
    sps_host_class_property(g_trigger_class, "size", trigger_get_size, trigger_set_size, NULL);
    sps_host_class_property(g_trigger_class, "onEnter", trigger_get_on_enter,
                             trigger_set_on_enter, NULL);
    sps_host_class_property(g_trigger_class, "onExit", trigger_get_on_exit,
                             trigger_set_on_exit, NULL);

    g_audio_source_class = sps_host_class_new(g_context, "AudioSource");
    sps_host_class_constructor(g_audio_source_class, audio_source_constructor, NULL);
    sps_host_class_method(g_audio_source_class, "play", audio_source_play, NULL);
    sps_host_class_method(g_audio_source_class, "stop", audio_source_stop, NULL);
    sps_host_class_method(g_audio_source_class, "pause", audio_source_pause, NULL);
    sps_host_class_method(g_audio_source_class, "resume", audio_source_resume, NULL);
    sps_host_class_method(g_audio_source_class, "isPlaying", audio_source_is_playing, NULL);
    sps_host_class_property(g_audio_source_class, "sound", audio_source_get_sound,
                             audio_source_set_sound, NULL);
    sps_host_class_property(g_audio_source_class, "volume", audio_source_get_volume,
                             audio_source_set_volume, NULL);
    sps_host_class_property(g_audio_source_class, "pitch", audio_source_get_pitch,
                             audio_source_set_pitch, NULL);
    sps_host_class_property(g_audio_source_class, "loop", audio_source_get_loop,
                             audio_source_set_loop, NULL);
    sps_host_class_property(g_audio_source_class, "bus", audio_source_get_bus,
                             audio_source_set_bus, NULL);

    g_audio_bus_class = sps_host_class_new(g_context, "AudioBus");
    sps_host_class_constructor(g_audio_bus_class, audio_bus_constructor, NULL);
    sps_host_class_method(g_audio_bus_class, "setVolume", audio_bus_set_volume, NULL);
    sps_host_class_method(g_audio_bus_class, "setMuted", audio_bus_set_muted, NULL);
    sps_host_class_method(g_audio_bus_class, "setVolumeAll", audio_bus_set_volume_all, NULL);
    sps_host_class_method(g_audio_bus_class, "play", audio_bus_play, NULL);
    sps_host_class_method(g_audio_bus_class, "stop", audio_bus_stop, NULL);
    sps_host_class_method(g_audio_bus_class, "pause", audio_bus_pause, NULL);
    sps_host_class_method(g_audio_bus_class, "resume", audio_bus_resume, NULL);
    sps_host_class_property(g_audio_bus_class, "name", audio_bus_get_name, NULL, NULL);
    sps_host_class_property(g_audio_bus_class, "volume", audio_bus_get_volume,
                             audio_bus_set_volume, NULL);
    sps_host_class_property(g_audio_bus_class, "muted", audio_bus_get_muted,
                             audio_bus_set_muted, NULL);
    sps_host_class_property(g_audio_bus_class, "pitch", audio_bus_get_pitch,
                             audio_bus_set_pitch, NULL);

    g_sprite2d_class = sps_host_class_new(g_context, "Sprite2D");
    sps_host_class_constructor(g_sprite2d_class, sprite2d_constructor, NULL);
    sps_host_class_method(g_sprite2d_class, "draw", sprite2d_draw, NULL);
    sps_host_class_method(g_sprite2d_class, "setTexture", sprite2d_set_texture, NULL);
    sps_host_class_method(g_sprite2d_class, "setPosition", sprite2d_set_position, NULL);
    sps_host_class_method(g_sprite2d_class, "setSize", sprite2d_set_size, NULL);
    sps_host_class_method(g_sprite2d_class, "setColor", sprite2d_set_color, NULL);
    sps_host_class_method(g_sprite2d_class, "isVisible", sprite2d_is_visible, NULL);
    sps_host_class_property(g_sprite2d_class, "x", sprite2d_get_x, sprite2d_set_x, NULL);
    sps_host_class_property(g_sprite2d_class, "y", sprite2d_get_y, sprite2d_set_y, NULL);
    sps_host_class_property(g_sprite2d_class, "width", sprite2d_get_width,
                             sprite2d_set_width, NULL);
    sps_host_class_property(g_sprite2d_class, "height", sprite2d_get_height,
                             sprite2d_set_height, NULL);
    sps_host_class_property(g_sprite2d_class, "rotation", sprite2d_get_rotation,
                             sprite2d_set_rotation, NULL);
    sps_host_class_property(g_sprite2d_class, "visible", sprite2d_get_visible,
                             sprite2d_set_visible, NULL);
    sps_host_class_property(g_sprite2d_class, "zIndex", sprite2d_get_z_index,
                             sprite2d_set_z_index, NULL);
    sps_host_class_property(g_sprite2d_class, "texture", sprite2d_get_texture,
                             sprite2d_set_texture, NULL);
    sps_host_class_property(g_sprite2d_class, "tint", sprite2d_get_tint, sprite2d_set_tint, NULL);
    sps_host_class_property(g_sprite2d_class, "flipX", sprite2d_get_flip_x,
                             sprite2d_set_flip_x, NULL);
    sps_host_class_property(g_sprite2d_class, "flipY", sprite2d_get_flip_y,
                             sprite2d_set_flip_y, NULL);

    g_camera2d_class = sps_host_class_new(g_context, "Camera2D");
    sps_host_class_constructor(g_camera2d_class, camera2d_constructor, NULL);
    sps_host_class_method(g_camera2d_class, "follow", camera2d_follow, NULL);
    sps_host_class_method(g_camera2d_class, "lookAt", camera2d_look_at, NULL);
    sps_host_class_method(g_camera2d_class, "reset", camera2d_reset, NULL);
    sps_host_class_method(g_camera2d_class, "worldToScreen", camera2d_world_to_screen, NULL);
    sps_host_class_method(g_camera2d_class, "screenToWorld", camera2d_screen_to_world, NULL);
    sps_host_class_property(g_camera2d_class, "x", camera2d_get_x, camera2d_set_x, NULL);
    sps_host_class_property(g_camera2d_class, "y", camera2d_get_y, camera2d_set_y, NULL);
    sps_host_class_property(g_camera2d_class, "zoom", camera2d_get_zoom, camera2d_set_zoom, NULL);
    sps_host_class_property(g_camera2d_class, "rotation", camera2d_get_rotation,
                             camera2d_set_rotation, NULL);

    g_texture_class = sps_host_class_new(g_context, "Texture");
    sps_host_class_constructor(g_texture_class, texture_constructor, NULL);
    sps_host_class_property(g_texture_class, "name", texture_get_name, NULL, NULL);
    sps_host_class_property(g_texture_class, "width", texture_get_width, NULL, NULL);
    sps_host_class_property(g_texture_class, "height", texture_get_height, NULL, NULL);

    g_panel_class = sps_host_class_new(g_context, "Panel");
    sps_host_class_constructor(g_panel_class, panel_constructor, NULL);
    sps_host_class_property(g_panel_class, "position", panel_get_position, panel_set_position, NULL);
    sps_host_class_property(g_panel_class, "size", panel_get_size, panel_set_size, NULL);
    sps_host_class_property(g_panel_class, "color", panel_get_color, panel_set_color, NULL);
    sps_host_class_property(g_panel_class, "onHover", panel_get_on_hover, panel_set_on_hover, NULL);

    g_image_class = sps_host_class_new(g_context, "Image");
    sps_host_class_constructor(g_image_class, image_constructor, NULL);
    sps_host_class_property(g_image_class, "texture", image_get_texture, image_set_texture, NULL);
    sps_host_class_property(g_image_class, "position", image_get_position, image_set_position, NULL);
    sps_host_class_property(g_image_class, "color", image_get_color, image_set_color, NULL);
    sps_host_class_property(g_image_class, "size", image_get_size, image_set_size, NULL);

    g_quat_class = sps_host_class_new(g_context, "Quaternion");
    sps_host_class_constructor(g_quat_class, quat_constructor, NULL);
    sps_host_class_method(g_quat_class, "multiply", quat_multiply, NULL);
    sps_host_class_method(g_quat_class, "normalize", quat_normalize, NULL);
    sps_host_class_method(g_quat_class, "rotate", quat_rotate, NULL);
    sps_host_class_method(g_quat_class, "slerp", quat_slerp, NULL);
    sps_host_class_property(g_quat_class, "x", quat_get_x, quat_set_x, NULL);
    sps_host_class_property(g_quat_class, "y", quat_get_y, quat_set_y, NULL);
    sps_host_class_property(g_quat_class, "z", quat_get_z, quat_set_z, NULL);
    sps_host_class_property(g_quat_class, "w", quat_get_w, quat_set_w, NULL);

    g_mat4_class = sps_host_class_new(g_context, "Matrix4");
    sps_host_class_constructor(g_mat4_class, mat4_constructor, NULL);
    sps_host_class_method(g_mat4_class, "translation", mat4_translation, NULL);
    sps_host_class_method(g_mat4_class, "scaling", mat4_scaling, NULL);
    sps_host_class_method(g_mat4_class, "rotation", mat4_rotation, NULL);
    sps_host_class_method(g_mat4_class, "perspective", mat4_perspective, NULL);
    sps_host_class_method(g_mat4_class, "multiply", mat4_multiply, NULL);
    sps_host_class_method(g_mat4_class, "transform", mat4_transform, NULL);

    g_shader_class = sps_host_class_new(g_context, "Shader");
    sps_host_class_constructor(g_shader_class, shader_constructor, NULL);
    sps_host_class_method(g_shader_class, "setFloat", shader_set_float, NULL);
    sps_host_class_method(g_shader_class, "setVec3", shader_set_vec3, NULL);
    sps_host_class_method(g_shader_class, "setInt", shader_set_int, NULL);
    sps_host_class_method(g_shader_class, "setBool", shader_set_bool, NULL);
    sps_host_class_method(g_shader_class, "setTexture", shader_set_texture, NULL);
    sps_host_class_property(g_shader_class, "name", shader_get_name, NULL, NULL);

    g_material_class = sps_host_class_new(g_context, "Material");
    sps_host_class_constructor(g_material_class, material_constructor, NULL);
    sps_host_class_method(g_material_class, "setFloat", material_set_float, NULL);
    sps_host_class_method(g_material_class, "setVec3", material_set_vec3, NULL);
    sps_host_class_method(g_material_class, "setTexture", material_set_texture, NULL);
    sps_host_class_property(g_material_class, "name", material_get_name, NULL, NULL);
    sps_host_class_property(g_material_class, "color", material_get_color, material_set_color, NULL);
    sps_host_class_property(g_material_class, "shininess", material_get_shininess,
                             material_set_shininess, NULL);
    sps_host_class_property(g_material_class, "shader", material_get_shader, material_set_shader, NULL);

    g_label_class = sps_host_class_new(g_context, "Label");
    sps_host_class_constructor(g_label_class, label_constructor, NULL);
    sps_host_class_property(g_label_class, "text", label_get_text, label_set_text, NULL);
    sps_host_class_property(g_label_class, "position", label_get_position, label_set_position, NULL);

    g_button_class = sps_host_class_new(g_context, "Button");
    sps_host_class_constructor(g_button_class, button_constructor, NULL);
    sps_host_class_property(g_button_class, "text", button_get_text, button_set_text, NULL);
    sps_host_class_property(g_button_class, "onClick", button_get_on_click, button_set_on_click, NULL);

    // --- the functions ---
    sps_register_function(g_context, "log", native_log, NULL);
    sps_register_function(g_context, "downKey", native_down_key, NULL);
    sps_register_function(g_context, "justPressed", native_just_pressed, NULL);
    sps_register_function(g_context, "justReleased", native_just_released, NULL);
    sps_register_function(g_context, "mouseX", native_mouse_x, NULL);
    sps_register_function(g_context, "mouseY", native_mouse_y, NULL);
    sps_register_function(g_context, "mouseDown", native_mouse_down, NULL);
    sps_register_function(g_context, "gamepadDown", native_gamepad_down, NULL);
    sps_register_function(g_context, "gamepadAxis", native_gamepad_axis, NULL);
    sps_register_function(g_context, "deltaTime", native_delta_time, NULL);
    sps_register_function(g_context, "time", native_time, NULL);
    sps_register_function(g_context, "playSound", native_play_sound, NULL);
    sps_register_function(g_context, "stopSound", native_stop_sound, NULL);
    sps_register_function(g_context, "soundPlaying", native_sound_playing, NULL);
    sps_register_function(g_context, "setVolume", native_set_volume, NULL);
    sps_register_function(g_context, "vec3", native_vec3, NULL);
    sps_register_function(g_context, "color", native_color, NULL);
    sps_register_function(g_context, "vec3.add", native_vec3_add, NULL);
    sps_register_function(g_context, "vec3.sub", native_vec3_sub, NULL);
    sps_register_function(g_context, "vec3.mul", native_vec3_mul, NULL);
    sps_register_function(g_context, "vec3.dot", native_vec3_dot, NULL);
    sps_register_function(g_context, "vec3.cross", native_vec3_cross, NULL);
    sps_register_function(g_context, "vec3.length", native_vec3_length, NULL);
    sps_register_function(g_context, "vec3.normalize", native_vec3_normalize, NULL);
    sps_register_function(g_context, "vec3.lerp", native_vec3_lerp, NULL);
    sps_register_function(g_context, "distance", native_distance, NULL);
    sps_register_function(g_context, "clamp", native_clamp, NULL);
    sps_register_function(g_context, "loadMaterial", native_load_material, NULL);
    sps_register_function(g_context, "loadTexture", native_load_texture, NULL);
    sps_register_function(g_context, "loadModel", native_load_model, NULL);
    sps_register_function(g_context, "showMessage", native_show_message, NULL);

    // the 2D render
    sps_register_function(g_context, "renderBegin", native_render_begin, NULL);
    sps_register_function(g_context, "renderEnd", native_render_end, NULL);
    sps_register_function(g_context, "renderClear", native_render_clear, NULL);
    sps_register_function(g_context, "renderDrawSprite", native_render_draw_sprite, NULL);
    sps_register_function(g_context, "renderDrawText", native_render_draw_text, NULL);
    sps_register_function(g_context, "renderSetViewport", native_render_set_viewport, NULL);
    sps_register_function(g_context, "renderDrawLine", native_render_draw_line, NULL);
    sps_register_function(g_context, "renderDrawRect", native_render_draw_rect, NULL);
    sps_register_function(g_context, "renderDrawCircle", native_render_draw_circle, NULL);

    // the buses of the audio
    sps_register_function(g_context, "createBus", native_create_bus, NULL);
    sps_register_function(g_context, "getBus", native_get_bus, NULL);
    sps_register_function(g_context, "setMasterVolume", native_set_master_volume, NULL);
    sps_register_function(g_context, "getMasterVolume", native_get_master_volume, NULL);
    sps_register_function(g_context, "setBusVolume", native_set_bus_volume, NULL);
    sps_register_function(g_context, "muteBus", native_mute_bus, NULL);
    sps_register_function(g_context, "listBuses", native_list_buses, NULL);

    // the events, the timers and the physics
    sps_register_function(g_context, "on", native_on, NULL);
    sps_register_function(g_context, "off", native_off, NULL);
    sps_register_function(g_context, "emit", native_emit, NULL);
    sps_register_function(g_context, "after", native_after, NULL);
    sps_register_function(g_context, "every", native_every, NULL);
    sps_register_function(g_context, "cancelTimer", native_cancel_timer, NULL);
    sps_register_function(g_context, "raycast", native_raycast, NULL);
    sps_register_function(g_context, "applyImpulse", native_apply_impulse, NULL);
    sps_register_function(g_context, "setGravity", native_set_gravity, NULL);
    sps_register_function(g_context, "getGravity", native_get_gravity, NULL);

    // the entities
    sps_register_function(g_context, "createEntity", native_create_entity, NULL);
    sps_register_function(g_context, "clone", native_clone, NULL);
    sps_register_function(g_context, "setParent", native_set_parent, NULL);
    sps_register_function(g_context, "findByTag", native_find_by_tag, NULL);
    sps_register_function(g_context, "findAllByTag", native_find_all_by_tag, NULL);

    // the screen, the animations and the system
    sps_register_function(g_context, "screenToWorld", native_screen_to_world, NULL);
    sps_register_function(g_context, "worldToScreen", native_world_to_screen, NULL);
    sps_register_function(g_context, "setCursorVisible", native_set_cursor_visible, NULL);
    sps_register_function(g_context, "playAnimation", native_play_animation, NULL);
    sps_register_function(g_context, "stopAnimation", native_stop_animation, NULL);
    sps_register_function(g_context, "emitParticles", native_emit_particles, NULL);
    sps_register_function(g_context, "getFPS", native_get_fps, NULL);
    sps_register_function(g_context, "frame", native_frame, NULL);
    sps_register_function(g_context, "setTimeScale", native_set_time_scale, NULL);
    sps_register_function(g_context, "pauseGame", native_pause_game, NULL);
    sps_register_function(g_context, "resumeGame", native_resume_game, NULL);
    sps_register_function(g_context, "platform", native_platform, NULL);
    sps_register_function(g_context, "logWarning", native_log_warning, NULL);
    sps_register_function(g_context, "logError", native_log_error, NULL);
    sps_register_function(g_context, "callFunction", native_call_function, NULL);

    // the utilities
    sps_register_function(g_context, "lerp", native_lerp, NULL);
    sps_register_function(g_context, "moveTowards", native_move_towards, NULL);
    sps_register_function(g_context, "wrap", native_wrap, NULL);
    sps_register_function(g_context, "sign", native_sign, NULL);
    sps_register_function(g_context, "repeat", native_repeat, NULL);
    // "shuffle" comes from the core stdlib now (the host cannot read lists
    // through the public API, so a host-side version could only stub it)
    sps_register_function(g_context, "randomPoint", native_random_point, NULL);

    // the math of the quaternions and the matrices
    sps_register_function(g_context, "quatFromEuler", quat_from_euler, NULL);
    sps_register_function(g_context, "quatMultiply", quat_multiply, NULL);
    sps_register_function(g_context, "quatRotate", quat_rotate, NULL);
    sps_register_function(g_context, "quatSlerp", quat_slerp, NULL);
    sps_register_function(g_context, "mat4Translation", mat4_translation, NULL);
    sps_register_function(g_context, "mat4Scaling", mat4_scaling, NULL);
    sps_register_function(g_context, "mat4Rotation", mat4_rotation, NULL);
    sps_register_function(g_context, "mat4Perspective", mat4_perspective, NULL);
    sps_register_function(g_context, "mat4Multiply", mat4_multiply, NULL);
    sps_register_function(g_context, "mat4Transform", mat4_transform, NULL);

    // the actions of the input
    sps_register_function(g_context, "bindAction", native_bind_action, NULL);
    sps_register_function(g_context, "downAction", native_down_action, NULL);
    sps_register_function(g_context, "justPressedAction", native_just_pressed_action, NULL);
    sps_register_function(g_context, "actionKey", native_action_key, NULL);

    // --- the script ---
    bool ok = sps_context_exec_file(g_context, script);
    if (!ok) {
        fprintf(stderr, "[engine] the script was not finished: %s\n",
                sps_context_last_error(g_context));
    }

    // --- the life of the scene ---
    call_hook("on_start", 0, nullptr);
    g_engine.set_mouse(420.0f, 310.0f);
    g_engine.set_mouse_button(0, true);

    for (int frame = 0; frame < 40; frame++) {
        // the space is pressed only in the first frame
        if (frame == 0) g_engine.press("space");
        else g_engine.release("space");
        run_frame();
    }
    check_triggers();
    check_widgets();

    SpsValue result;
    if (sps_call(g_context, sps_context_get_global(g_context, "start"), 0, nullptr, &result)) {
        printf("[engine] the script returned: %s\n", sps_value_to_text(g_context, result));
    }

    sps_context_free(g_context);
    return ok ? 0 : 1;
}
