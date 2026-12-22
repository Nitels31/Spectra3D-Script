// Spectra3D Script - the state of the example engine
//
// A tiny engine that shows how the API of the language is used from C++.
// Everything here is the "engine side" of the API: the entities, the input,
// the sounds, the triggers, the events, the timers.

#ifndef SPS_EXAMPLE_ENGINE_H
#define SPS_EXAMPLE_ENGINE_H

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace engine {

// ------------------------------------------------------------------
// the math
// ------------------------------------------------------------------

struct Vec3 {
    float x = 0.0f, y = 0.0f, z = 0.0f;

    Vec3() = default;
    Vec3(float x, float y, float z) : x(x), y(y), z(z) {}

    Vec3 operator+(const Vec3& other) const { return Vec3(x + other.x, y + other.y, z + other.z); }
    Vec3 operator-(const Vec3& other) const { return Vec3(x - other.x, y - other.y, z - other.z); }
    Vec3 operator*(const Vec3& other) const { return Vec3(x * other.x, y * other.y, z * other.z); }
    Vec3 operator*(float scale) const { return Vec3(x * scale, y * scale, z * scale); }

    float length() const { return std::sqrt(x * x + y * y + z * z); }

    Vec3 normalized() const {
        float size = length();
        if (size < 0.0001f) return Vec3();
        return Vec3(x / size, y / size, z / size);
    }

    static float dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

    static Vec3 cross(const Vec3& a, const Vec3& b) {
        return Vec3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
    }

    static Vec3 lerp(const Vec3& a, const Vec3& b, float t) {
        return Vec3(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t);
    }
};

struct Color {
    float r = 1.0f, g = 1.0f, b = 1.0f, a = 1.0f;
    Color() = default;
    Color(float r, float g, float b, float a) : r(r), g(g), b(b), a(a) {}
};

// The colour in the text: "1.00, 0.50, 0.00, 1.00".
inline std::string color_text(const Color& color) {
    char buffer[64];
    snprintf(buffer, sizeof(buffer), "%.2f, %.2f, %.2f, %.2f", color.r, color.g, color.b, color.a);
    return std::string(buffer);
}

struct Quaternion {
    float x = 0.0f, y = 0.0f, z = 0.0f, w = 1.0f;

    Quaternion() = default;
    Quaternion(float x, float y, float z, float w) : x(x), y(y), z(z), w(w) {}

    static Quaternion from_euler(float pitch, float yaw, float roll) {
        float hx = pitch * 0.5f, hy = yaw * 0.5f, hz = roll * 0.5f;
        float cx = std::cos(hx), sx = std::sin(hx);
        float cy = std::cos(hy), sy = std::sin(hy);
        float cz = std::cos(hz), sz = std::sin(hz);
        return Quaternion(sx * cy * cz - cx * sy * sz,
                          cx * sy * cz + sx * cy * sz,
                          cx * cy * sz - sx * sy * cz,
                          cx * cy * cz + sx * sy * sz);
    }

    Quaternion normalized() const {
        float size = std::sqrt(x * x + y * y + z * z + w * w);
        if (size < 0.0001f) return Quaternion();
        return Quaternion(x / size, y / size, z / size, w / size);
    }

    Quaternion multiplied(const Quaternion& other) const {
        return Quaternion(w * other.x + x * other.w + y * other.z - z * other.y,
                          w * other.y - x * other.z + y * other.w + z * other.x,
                          w * other.z + x * other.y - y * other.x + z * other.w,
                          w * other.w - x * other.x - y * other.y - z * other.z);
    }

    Vec3 rotate(const Vec3& v) const {
        // v + 2 * cross(q.xyz, cross(q.xyz, v) + w * v)
        Vec3 axis(x, y, z);
        Vec3 t = Vec3::cross(axis, v) * 2.0f;
        return v + Vec3::cross(t, axis) * w + t * w;
    }

    static Quaternion slerp(const Quaternion& a, const Quaternion& b, float t) {
        Quaternion from = a.normalized();
        Quaternion to = b.normalized();
        float dot = from.x * to.x + from.y * to.y + from.z * to.z + from.w * to.w;
        if (dot < 0.0f) {
            to = Quaternion(-to.x, -to.y, -to.z, -to.w);
            dot = -dot;
        }
        if (dot > 0.9995f) {
            return Quaternion(from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t,
                              from.z + (to.z - from.z) * t, from.w + (to.w - from.w) * t).normalized();
        }
        float theta = std::acos(dot);
        float sin_theta = std::sin(theta);
        float a_coef = std::sin((1.0f - t) * theta) / sin_theta;
        float b_coef = std::sin(t * theta) / sin_theta;
        return Quaternion(from.x * a_coef + to.x * b_coef, from.y * a_coef + to.y * b_coef,
                          from.z * a_coef + to.z * b_coef, from.w * a_coef + to.w * b_coef);
    }
};

struct Matrix4 {
    float m[16] = { 1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 1, 0,  0, 0, 0, 1 };

    static Matrix4 translation(const Vec3& v) {
        Matrix4 result;
        result.m[12] = v.x;
        result.m[13] = v.y;
        result.m[14] = v.z;
        return result;
    }

    static Matrix4 scaling(const Vec3& v) {
        Matrix4 result;
        result.m[0] = v.x;
        result.m[5] = v.y;
        result.m[10] = v.z;
        return result;
    }

    static Matrix4 rotation(const Quaternion& q) {
        Matrix4 result;
        float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
        float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
        float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
        result.m[0] = 1 - 2 * (yy + zz);
        result.m[1] = 2 * (xy + wz);
        result.m[2] = 2 * (xz - wy);
        result.m[4] = 2 * (xy - wz);
        result.m[5] = 1 - 2 * (xx + zz);
        result.m[6] = 2 * (yz + wx);
        result.m[8] = 2 * (xz + wy);
        result.m[9] = 2 * (yz - wx);
        result.m[10] = 1 - 2 * (xx + yy);
        return result;
    }

    static Matrix4 perspective(float fov, float aspect, float near_plane, float far_plane) {
        Matrix4 result;
        float f = 1.0f / std::tan(fov * 0.5f * 3.14159265f / 180.0f);
        result.m[0] = f / aspect;
        result.m[5] = f;
        result.m[10] = (far_plane + near_plane) / (near_plane - far_plane);
        result.m[11] = -1.0f;
        result.m[14] = (2.0f * far_plane * near_plane) / (near_plane - far_plane);
        return result;
    }

    Matrix4 multiplied(const Matrix4& other) const {
        Matrix4 result;
        for (int row = 0; row < 4; row++) {
            for (int col = 0; col < 4; col++) {
                float sum = 0.0f;
                for (int k = 0; k < 4; k++) {
                    sum += m[row * 4 + k] * other.m[k * 4 + col];
                }
                result.m[row * 4 + col] = sum;
            }
        }
        return result;
    }

    Vec3 transform(const Vec3& v) const {
        return Vec3(m[0] * v.x + m[4] * v.y + m[8] * v.z + m[12],
                    m[1] * v.x + m[5] * v.y + m[9] * v.z + m[13],
                    m[2] * v.x + m[6] * v.y + m[10] * v.z + m[14]);
    }
};

// ------------------------------------------------------------------
// the objects of the engine
// ------------------------------------------------------------------

struct Entity {
    std::string name;
    Vec3        position;
    Vec3        rotation;
    Vec3        size{1.0f, 1.0f, 1.0f};
    Color       color;
    std::string material;
    std::string texture;
    std::string tag;
    int         layer = 0;
    bool        active = true;
    Entity*     parent = nullptr;
    std::vector<Entity*> children;
};

struct Rigidbody {
    Entity*     entity = nullptr;
    float       mass = 1.0f;
    float       gravity = 9.81f;
    bool        kinematic = false;
    Vec3        velocity;
    Vec3        force;
};

struct Collider {
    Entity*     entity = nullptr;
    std::string shape = "box";   // box, sphere, capsule
    Vec3        size{1.0f, 1.0f, 1.0f};
    float       radius = 0.5f;
    float       height = 1.0f;
    int         layer = 0;
    int         mask = -1;
    bool        isTrigger = false;
};

struct Trigger {
    Entity*     entity = nullptr;
    Vec3        size{1.0f, 1.0f, 1.0f};
    bool        isTrigger = true;
    std::string onEnter;   // the name of the function of the script
    std::string onExit;
    std::string onOverlap;
    void*       onEnterCallback = nullptr; // a closure value (owned by the host glue)
    void*       onExitCallback = nullptr;
};

struct AudioSource {
    std::string sound;
    float       volume = 1.0f;
    float       pitch = 1.0f;
    bool        loop = false;
    bool        playing = false;
    bool        paused = false;
    std::string bus;        // the name of the bus where it plays
    Vec3        position;
};

struct Camera {
    Entity*     entity = nullptr;
    float       fov = 60.0f;
    float       near = 0.1f;
    float       far = 1000.0f;
    bool        orthographic = false;
};

struct Light {
    Entity*     entity = nullptr;
    std::string type = "directional";  // directional, point, spot
    Color       color;
    float       intensity = 1.0f;
    float       range = 10.0f;
    float       angle = 45.0f;
};

struct Label {
    std::string text;
    Vec3        position;
    Color       color;
    float       size = 16.0f;
    std::string onHover;
    std::string onClick;
};

// A panel of the interface.
struct Panel {
    Vec3        position;
    Vec3        size{100.0f, 20.0f, 0.0f};
    Color       color;
    std::string onHover;
    std::string onClick;
    void*       onHoverCallback = nullptr;
};

// An image of the interface.
struct Image {
    Vec3        position;
    Vec3        size{32.0f, 32.0f, 0.0f};
    Color       color;
    std::string texture;
    std::string onHover;
    std::string onClick;
};

struct Button {
    std::string text;
    Vec3        position;
    Color       color;
    std::string onClick;
    void*       onClickCallback = nullptr;
    bool        enabled = true;
};

struct Sound {
    float volume = 1.0f;
    float pitch = 1.0f;
    bool  playing = false;
};

struct Animation {
    Entity*     entity = nullptr;
    std::string name;
    bool        playing = false;
    bool        loop = false;
    float       speed = 1.0f;
};

// The shader and its uniforms.
struct Shader {
    std::string name;
    std::map<std::string, float>       floats;
    std::map<std::string, Vec3>        vectors;
    std::map<std::string, int>         integers;
    std::map<std::string, std::string> textures;
};

// The material of an object.
struct Material {
    std::string name;
    Color       color;
    float       shininess = 0.0f;
    Shader*     shader = nullptr;
    std::map<std::string, float> uniforms;   // the uniforms of the material
};

// ------------------------------------------------------------------
// the objects of the 2D render
// ------------------------------------------------------------------

// The texture of the 2D render.
struct Texture {
    std::string name;
    int         width = 0;
    int         height = 0;
};

// The sprite of the 2D render.
struct Sprite2D {
    std::string texture;
    float       x = 0.0f;
    float       y = 0.0f;
    float       width = 0.0f;
    float       height = 0.0f;
    float       rotation = 0.0f;
    bool        visible = true;
    int         zIndex = 0;
    Color       tint;
    bool        flipX = false;
    bool        flipY = false;
};

// The camera of the 2D render.
struct Camera2D {
    float       x = 0.0f;
    float       y = 0.0f;
    float       zoom = 1.0f;
    float       rotation = 0.0f;
    Entity*     entity = nullptr;    // the followed entity
    Sprite2D*   sprite = nullptr;    // the followed sprite
};

// The bus of the audio: a group of the sources with its own volume.
struct AudioBus {
    std::string name;
    float       volume = 1.0f;
    bool        muted = false;
    float       pitch = 1.0f;
};

struct RaycastHit {
    Entity*     entity = nullptr;
    Vec3        point;
    Vec3        normal;
    float       distance = 0.0f;
};

// The timer of the script: "after" and "every".
struct Timer {
    int         id = 0;
    std::string function;
    void*       callback = nullptr; // a closure value when function is empty
    double      remaining = 0.0;
    double      interval = 0.0;
    bool        repeat = false;
};

// ------------------------------------------------------------------
// the engine
// ------------------------------------------------------------------

class Engine {
public:
    Engine() = default;

    // --- the scene -----------------------------------------------------

    Entity* create_entity(const std::string& name) {
        Entity* entity = new Entity();
        entity->name = name;
        entities_.push_back(entity);
        return entity;
    }

    Entity* find_entity(const std::string& name) {
        for (Entity* entity : entities_) {
            if (entity->name == name) return entity;
        }
        return nullptr;
    }

    std::vector<Entity*> find_by_tag(const std::string& tag) {
        std::vector<Entity*> result;
        for (Entity* entity : entities_) {
            if (entity->tag == tag) result.push_back(entity);
        }
        return result;
    }

    Entity* clone_entity(Entity* source, const std::string& name) {
        Entity* copy = new Entity(*source);
        copy->name = name;
        copy->parent = nullptr;
        copy->children.clear();
        entities_.push_back(copy);
        return copy;
    }

    // --- the input -----------------------------------------------------

    void press(const std::string& key) { pressed_keys_.insert(key); }
    void release(const std::string& key) { pressed_keys_.erase(key); }
    bool down_key(const std::string& key) const { return pressed_keys_.count(key) > 0; }

    void just_press(const std::string& key) { just_pressed_.insert(key); }
    void just_release(const std::string& key) { just_released_.insert(key); }
    bool was_just_pressed(const std::string& key) const { return just_pressed_.count(key) > 0; }
    bool was_just_released(const std::string& key) const { return just_released_.count(key) > 0; }

    float mouse_x() const { return mouse_x_; }
    float mouse_y() const { return mouse_y_; }
    void set_mouse(float x, float y) { mouse_x_ = x; mouse_y_ = y; }
    bool mouse_down(int button) const { return mouse_buttons_[button & 1]; }
    void set_mouse_button(int button, bool down) { mouse_buttons_[button & 1] = down; }

    // the actions: a named key that can be rebound
    void bind_action(const std::string& action, const std::string& key) {
        actions_[action] = key;
    }

    std::string action_key(const std::string& action) const {
        auto found = actions_.find(action);
        return found == actions_.end() ? std::string() : found->second;
    }

    bool down_action(const std::string& action) const {
        return down_key(action_key(action));
    }

    bool gamepad_down(int pad, int button) const {
        return gamepad_buttons_.count(std::make_pair(pad, button)) > 0;
    }
    float gamepad_axis(int pad, int axis) const {
        auto found = gamepad_axes_.find(std::make_pair(pad, axis));
        return found == gamepad_axes_.end() ? 0.0f : found->second;
    }

    // --- the sounds ----------------------------------------------------

    void play_sound(const std::string& name, float volume, float pitch) {
        Sound& sound = sounds_[name];
        sound.volume = volume;
        sound.pitch = pitch;
        sound.playing = true;
        printf("[audio] play %s (volume %.2f, pitch %.2f)\n", name.c_str(), volume, pitch);
    }

    void stop_sound(const std::string& name) {
        auto found = sounds_.find(name);
        if (found != sounds_.end()) found->second.playing = false;
        printf("[audio] stop %s\n", name.c_str());
    }

    bool sound_playing(const std::string& name) const {
        auto found = sounds_.find(name);
        return found != sounds_.end() && found->second.playing;
    }

    void set_volume(const std::string& name, float volume) {
        sounds_[name].volume = volume;
    }

    // --- the buses of the audio ----------------------------------------

    // The bus of the audio: a group of the sources.
    AudioBus* create_bus(const std::string& name) {
        AudioBus* found = find_bus(name);
        if (found) return found;
        AudioBus* bus = new AudioBus();
        bus->name = name;
        buses_.push_back(bus);
        printf("[audio] the bus %s is created\n", name.c_str());
        return bus;
    }

    AudioBus* find_bus(const std::string& name) const {
        for (AudioBus* bus : buses_) {
            if (bus->name == name) return bus;
        }
        return nullptr;
    }

    // The names of the buses.
    std::vector<std::string> bus_names() const {
        std::vector<std::string> result;
        for (const AudioBus* bus : buses_) result.push_back(bus->name);
        return result;
    }

    float master_volume() const { return master_volume_; }
    void set_master_volume(float volume) { master_volume_ = volume; }

    // The sources of a bus.
    std::vector<AudioSource*> bus_sources(const std::string& name) const {
        std::vector<AudioSource*> result;
        for (AudioSource* source : sources_) {
            if (source->bus == name) result.push_back(source);
        }
        return result;
    }

    // The volume of a source: its own volume, the volume of its bus and the
    // volume of the master.
    float effective_volume(const AudioSource& source) const {
        float volume = source.volume * master_volume_;
        const AudioBus* bus = find_bus(source.bus);
        if (bus) {
            volume *= bus->volume;
            if (bus->muted) volume = 0.0f;
        }
        return volume;
    }

    // The pitch of a source: its own pitch and the pitch of its bus.
    float effective_pitch(const AudioSource& source) const {
        float pitch = source.pitch;
        const AudioBus* bus = find_bus(source.bus);
        if (bus) pitch *= bus->pitch;
        return pitch;
    }

    // The bus plays the sources that are on it.
    void bus_play(const AudioBus& bus, const std::string& sound = "") {
        for (AudioSource* source : bus_sources(bus.name)) {
            if (!sound.empty() && source->sound != sound) continue;
            source->playing = true;
            source->paused = false;
            play_sound(source->sound, effective_volume(*source), effective_pitch(*source));
        }
    }

    void bus_stop(const AudioBus& bus) {
        for (AudioSource* source : bus_sources(bus.name)) {
            source->playing = false;
            source->paused = false;
            stop_sound(source->sound);
        }
    }

    void bus_pause(const AudioBus& bus) {
        for (AudioSource* source : bus_sources(bus.name)) {
            if (!source->playing) continue;
            source->paused = true;
            source->playing = false;
            stop_sound(source->sound);
        }
    }

    void bus_resume(const AudioBus& bus) {
        for (AudioSource* source : bus_sources(bus.name)) {
            if (!source->paused) continue;
            source->paused = false;
            source->playing = true;
            play_sound(source->sound, effective_volume(*source), effective_pitch(*source));
        }
    }

    // The volume of all the sources of the bus: they are set so that they
    // are heard with the same volume.
    void bus_set_volume_all(const AudioBus& bus, float volume) {
        float factor = bus.volume * master_volume_;
        if (factor <= 0.0f) factor = 1.0f;
        for (AudioSource* source : bus_sources(bus.name)) {
            source->volume = volume / factor;
        }
    }

    // --- the events ----------------------------------------------------

    void on(const std::string& event, const std::string& function) {
        handlers_[event].push_back(function);
    }

    void off(const std::string& event, const std::string& function) {
        auto found = handlers_.find(event);
        if (found == handlers_.end()) return;
        std::vector<std::string>& list = found->second;
        for (size_t i = 0; i < list.size(); i++) {
            if (list[i] == function) {
                list.erase(list.begin() + static_cast<long>(i));
                return;
            }
        }
    }

    std::vector<std::string> listeners(const std::string& event) {
        auto found = handlers_.find(event);
        if (found == handlers_.end()) return {};
        return found->second;
    }

    // --- the timers ----------------------------------------------------

    int add_timer(const std::string& function, double seconds, bool repeat) {
        Timer timer;
        timer.id = ++timer_id_;
        timer.function = function;
        timer.remaining = seconds;
        timer.interval = seconds;
        timer.repeat = repeat;
        timers_.push_back(timer);
        return timer.id;
    }

    void cancel_timer(int id) {
        for (size_t i = 0; i < timers_.size(); i++) {
            if (timers_[i].id == id) {
                timers_.erase(timers_.begin() + static_cast<long>(i));
                return;
            }
        }
    }

    // --- the time ------------------------------------------------------

    float delta_time() const { return delta_time_; }
    void set_delta_time(float value) { delta_time_ = value; }
    double time() const { return time_; }
    void advance(float delta) { time_ += delta; frame_++; }
    int frame() const { return frame_; }
    float time_scale() const { return time_scale_; }
    void set_time_scale(float scale) { time_scale_ = scale; }
    bool paused() const { return paused_; }
    void set_paused(bool paused) { paused_ = paused; }
    int fps() const { return fps_; }
    void set_fps(int fps) { fps_ = fps; }

    // --- the triggers --------------------------------------------------

    std::vector<Trigger*> overlapping(const Entity* entity) {
        std::vector<Trigger*> result;
        for (Trigger& trigger : triggers_) {
            if (!trigger.isTrigger) continue;
            if (inside(trigger, *entity)) result.push_back(&trigger);
        }
        return result;
    }

    static bool inside(const Trigger& trigger, const Entity& entity) {
        Vec3 delta = entity.position - trigger.entity->position;
        Vec3 half = trigger.size * 0.5f;
        return std::fabs(delta.x) <= half.x && std::fabs(delta.y) <= half.y &&
               std::fabs(delta.z) <= half.z;
    }

    // --- the physics ---------------------------------------------------

    // The ray hits the box of the entity. It is a simple test of the slab
    // method, enough for the example.
    RaycastHit raycast(const Vec3& origin, const Vec3& direction, float max_distance,
                        int mask = -1) {
        RaycastHit hit;
        Vec3 dir = direction.normalized();
        if (dir.length() < 0.5f) return hit;

        float best = max_distance;
        for (Entity* entity : entities_) {
            if (!entity->active) continue;
            if (mask >= 0 && (entity->layer & mask) == 0) continue;
            Vec3 half = entity->size * 0.5f;
            float tmin = 0.0f;
            float tmax = best;
            bool miss = false;

            const float origin_axis[3] = { origin.x, origin.y, origin.z };
            const float dir_axis[3] = { dir.x, dir.y, dir.z };
            const float center_axis[3] = { entity->position.x, entity->position.y, entity->position.z };
            const float half_axis[3] = { half.x, half.y, half.z };

            for (int axis = 0; axis < 3; axis++) {
                if (std::fabs(dir_axis[axis]) < 0.0001f) {
                    if (std::fabs(origin_axis[axis] - center_axis[axis]) > half_axis[axis]) {
                        miss = true;
                        break;
                    }
                    continue;
                }
                float inverse = 1.0f / dir_axis[axis];
                float t1 = (center_axis[axis] - half_axis[axis] - origin_axis[axis]) * inverse;
                float t2 = (center_axis[axis] + half_axis[axis] - origin_axis[axis]) * inverse;
                if (t1 > t2) {
                    float swap = t1;
                    t1 = t2;
                    t2 = swap;
                }
                if (t1 > tmin) tmin = t1;
                if (t2 < tmax) tmax = t2;
                if (tmin > tmax) {
                    miss = true;
                    break;
                }
            }
            if (miss || tmin >= best) continue;
            best = tmin;
            hit.entity = entity;
            hit.distance = tmin;
            hit.point = origin + dir * tmin;
        }
        return hit;
    }

    // --- the screen ----------------------------------------------------

    Vec3 screen_to_world(float x, float y) {
        // the example camera looks at the origin from (0, 5, 10)
        float nx = (x - 400.0f) / 400.0f;
        float ny = (300.0f - y) / 300.0f;
        return Vec3(nx * 10.0f, ny * 10.0f, 0.0f);
    }

    Vec3 world_to_screen(const Vec3& world) {
        return Vec3(world.x * 40.0f + 400.0f, 300.0f - world.y * 30.0f, 0.0f);
    }

    // --- the 2D render -------------------------------------------------

    // The start of the frame of the render.
    void render_begin() {
        draw_list_.clear();
        printf("[render] begin\n");
    }

    // The end of the frame: the sprites are drawn in the order of their
    // zIndex.
    void render_end() {
        std::stable_sort(draw_list_.begin(), draw_list_.end(),
                         [](const Sprite2D* a, const Sprite2D* b) {
                             return a->zIndex < b->zIndex;
                         });
        for (Sprite2D* sprite : draw_list_) {
            if (!sprite->visible) continue;
            printf("[render] sprite %s at (%.1f, %.1f) %.1fx%.1f z %d (%s)\n",
                   sprite->texture.c_str(), sprite->x, sprite->y, sprite->width,
                   sprite->height, sprite->zIndex, color_text(sprite->tint).c_str());
        }
        printf("[render] end\n");
    }

    // The colour of the screen is cleared.
    void render_clear(const Color& color) {
        printf("[render] clear (%s)\n", color_text(color).c_str());
    }

    // The area of the screen where the scene is drawn.
    void render_set_viewport(float x, float y, float width, float height) {
        viewport_ = Vec3(x, y, 0.0f);
        viewport_size_ = Vec3(width, height, 0.0f);
        printf("[render] viewport (%.1f, %.1f) %.1fx%.1f\n", x, y, width, height);
    }

    void render_draw_line(float x1, float y1, float x2, float y2, const Color& color) {
        printf("[render] line (%.1f, %.1f) - (%.1f, %.1f) (%s)\n", x1, y1, x2, y2,
               color_text(color).c_str());
    }

    void render_draw_rect(float x, float y, float width, float height, const Color& color,
                          bool filled) {
        printf("[render] rect (%.1f, %.1f) %.1fx%.1f %s (%s)\n", x, y, width, height,
               filled ? "filled" : "empty", color_text(color).c_str());
    }

    void render_draw_circle(float x, float y, float radius, const Color& color, bool filled) {
        printf("[render] circle (%.1f, %.1f) r %.1f %s (%s)\n", x, y, radius,
               filled ? "filled" : "empty", color_text(color).c_str());
    }

    void render_draw_text(const std::string& text, float x, float y, float size,
                          const Color& color) {
        printf("[render] text %s at (%.1f, %.1f) size %.1f (%s)\n", text.c_str(), x, y, size,
               color_text(color).c_str());
    }

    // The sprite waits in the list of the frame: the list is sorted by the
    // zIndex when the frame ends.
    void render_draw_sprite(Sprite2D* sprite) {
        if (!sprite) return;
        draw_list_.push_back(sprite);
    }

    // --- the camera of the 2D render -----------------------------------

    // The camera follows its target: the entity or the sprite.
    void update_camera(Camera2D& camera) {
        if (camera.entity) {
            camera.x = camera.entity->position.x;
            camera.y = camera.entity->position.y;
        } else if (camera.sprite) {
            camera.x = camera.sprite->x;
            camera.y = camera.sprite->y;
        }
    }

    // The point of the world on the screen of the camera. The centre of the
    // screen is (400, 300).
    Vec3 camera_world_to_screen(const Camera2D& camera, float x, float y) const {
        float zoom = camera.zoom != 0.0f ? camera.zoom : 1.0f;
        float angle = camera.rotation * 0.0174533f;
        float dx = x - camera.x;
        float dy = y - camera.y;
        float rx = dx * std::cos(angle) - dy * std::sin(angle);
        float ry = dx * std::sin(angle) + dy * std::cos(angle);
        return Vec3(rx * zoom + 400.0f, 300.0f - ry * zoom, 0.0f);
    }

    // The point of the screen in the world of the camera.
    Vec3 camera_screen_to_world(const Camera2D& camera, float x, float y) const {
        float zoom = camera.zoom != 0.0f ? camera.zoom : 1.0f;
        float angle = -camera.rotation * 0.0174533f;
        float rx = (x - 400.0f) / zoom;
        float ry = (300.0f - y) / zoom;
        return Vec3(camera.x + rx * std::cos(angle) - ry * std::sin(angle),
                    camera.y + rx * std::sin(angle) + ry * std::cos(angle), 0.0f);
    }

    // --- the interface ------------------------------------------------

    // The mouse is over the widget?
    static bool inside(const Vec3& position, const Vec3& size, float mouse_x, float mouse_y) {
        return mouse_x >= position.x && mouse_x <= position.x + size.x &&
               mouse_y >= position.y && mouse_y <= position.y + size.y;
    }

    // --- the storage ---------------------------------------------------

    std::vector<Entity*>     entities_;
    std::vector<Rigidbody>   rigidbodies_;
    std::vector<Collider>    colliders_;
    std::vector<Trigger>     triggers_;
    std::vector<AudioSource*> sources_;
    std::vector<Camera>      cameras_;
    std::vector<Light>       lights_;
    std::vector<Label>       labels_;
    std::vector<Button>      buttons_;
    std::vector<Panel>       panels_;
    std::vector<Image>       images_;
    std::vector<Animation>   animations_;
    std::vector<Shader>      shaders_;
    std::vector<Material>    materials_;
    std::vector<Timer>       timers_;
    std::vector<Sprite2D*>   sprites_;
    std::vector<Camera2D*>   cameras2d_;
    std::vector<Texture*>    textures_;
    std::vector<AudioBus*>   buses_;
    std::vector<Sprite2D*>   draw_list_;
    std::map<std::string, Sound> sounds_;
    std::map<std::string, std::vector<std::string>> handlers_;

    std::set<std::string> pressed_keys_;
    std::set<std::string> just_pressed_;
    std::set<std::string> just_released_;
    bool        mouse_buttons_[2] = { false, false };
    float       mouse_x_ = 0.0f;
    float       mouse_y_ = 0.0f;
    std::map<std::string, std::string> actions_;
    std::map<std::pair<int, int>, bool> gamepad_buttons_;
    std::map<std::pair<int, int>, float> gamepad_axes_;
    float       gravity_ = 9.81f;
    float       delta_time_ = 0.016f;
    float       time_scale_ = 1.0f;
    float       master_volume_ = 1.0f;
    Vec3        viewport_;
    Vec3        viewport_size_;
    double      time_ = 0.0;
    int         frame_ = 0;
    int         timer_id_ = 0;
    int         fps_ = 60;
    bool        paused_ = false;
    bool        cursor_visible_ = true;
};

}   // namespace engine

#endif  // SPS_EXAMPLE_ENGINE_H
