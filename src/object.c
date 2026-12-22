// Spectra3D Script - objects, strings and lists.
//
// Every heap object lives on the vm->objects list. There is no garbage
// collector, so the runtime never pauses; all objects are released at once
// when the virtual machine is destroyed => no memory leaks.
#include "internal/vm.h"
#include "internal/dict.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ------------------------------------------------------------------
// strings
// ------------------------------------------------------------------

uint32_t string_hash(const char* chars, size_t len) {
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < len; i++) {
        hash ^= (unsigned char)chars[i];
        hash *= 16777619u;
    }
    return hash;
}

ObjString* string_new(VM* vm, const char* chars, size_t len) {
    ObjString* str = (ObjString*)mem_alloc(&vm->mem, sizeof(ObjString) + len + 1);
    str->obj.type = OBJ_STRING;
    str->obj.next = vm->objects;
    vm->objects = &str->obj;
    str->len = (uint32_t)len;
    str->hash = string_hash(chars, len);
    if (len) memcpy(str->chars, chars, len);
    str->chars[len] = '\0';
    mem_account(vm, sizeof(ObjString) + len + 1);
    return str;
}

ObjString* string_new_cstr(VM* vm, const char* cstr) {
    return string_new(vm, cstr, strlen(cstr));
}

ObjString* string_concat(VM* vm, ObjString* a, ObjString* b) {
    size_t len = (size_t)a->len + (size_t)b->len;
    ObjString* str = (ObjString*)mem_alloc(&vm->mem, sizeof(ObjString) + len + 1);
    str->obj.type = OBJ_STRING;
    str->obj.next = vm->objects;
    vm->objects = &str->obj;
    str->len = (uint32_t)len;
    memcpy(str->chars, a->chars, a->len);
    memcpy(str->chars + a->len, b->chars, b->len);
    str->chars[len] = '\0';
    str->hash = string_hash(str->chars, len);
    mem_account(vm, sizeof(ObjString) + len + 1);
    return str;
}

// ------------------------------------------------------------------
// lists
// ------------------------------------------------------------------

ObjList* list_new(VM* vm) {
    ObjList* list = (ObjList*)mem_alloc(&vm->mem, sizeof(ObjList));
    list->obj.type = OBJ_LIST;
    list->obj.next = vm->objects;
    vm->objects = &list->obj;
    list->count = 0;
    list->capacity = 0;
    list->items = NULL;
    mem_account(vm, sizeof(ObjList));
    return list;
}

void list_push(VM* vm, ObjList* list, Value value) {
    if (list->count == list->capacity) {
        uint32_t old_capacity = list->capacity;
        uint32_t new_capacity = list->capacity ? list->capacity * 2 : 8;
        Value* items = (Value*)mem_realloc(&vm->mem, list->items, (size_t)new_capacity * sizeof(Value));
        list->items = items;
        list->capacity = new_capacity;
        mem_bytes(vm, (size_t)(new_capacity - old_capacity) * sizeof(Value));
    }
    list->items[list->count++] = value;
}

ObjSet* set_new(VM* vm) {
    ObjSet* set = (ObjSet*)mem_alloc(&vm->mem, sizeof(ObjSet));
    set->obj.type = OBJ_SET;
    set->obj.next = vm->objects;
    vm->objects = &set->obj;
    set->dict = dict_new(vm);
    mem_account(vm, sizeof(ObjSet));
    return set;
}

bool set_contains(ObjSet* set, Value value) {
    return dict_get(set->dict, value, NULL);
}

bool set_add(VM* vm, ObjSet* set, Value value) {
    if (dict_get(set->dict, value, NULL)) return false;
    dict_set(vm, set->dict, value, value_nil());
    return true;
}

ObjBytes* bytes_new(VM* vm, const void* data, uint32_t len) {
    ObjBytes* bytes = (ObjBytes*)mem_alloc(&vm->mem, sizeof(ObjBytes) + len);
    bytes->obj.type = OBJ_BYTES;
    bytes->obj.next = vm->objects;
    vm->objects = &bytes->obj;
    bytes->len = len;
    if (len && data) memcpy(bytes->data, data, len);
    else if (len) memset(bytes->data, 0, len);
    mem_account(vm, sizeof(ObjBytes) + len);
    return bytes;
}

// ------------------------------------------------------------------
// closures
// ------------------------------------------------------------------

ObjClosure* closure_new(VM* vm, FunctionProto* proto) {
    size_t size = sizeof(ObjClosure) + sizeof(ObjUpvalue*) * (size_t)proto->upvalue_count;
    ObjClosure* closure = (ObjClosure*)mem_alloc(&vm->mem, size);
    closure->obj.type = OBJ_CLOSURE;
    closure->obj.next = vm->objects;
    vm->objects = &closure->obj;
    closure->proto = proto;
    closure->upvalue_count = (uint8_t)proto->upvalue_count;
    for (int i = 0; i < proto->upvalue_count; i++) closure->upvalues[i] = NULL;
    mem_account(vm, size);
    return closure;
}

// ------------------------------------------------------------------
// memory
// ------------------------------------------------------------------

static void free_object(VM* vm, Obj* obj) {
    if (obj->type == OBJ_LIST) {
        ObjList* list = (ObjList*)obj;
        mem_free(&vm->mem, list->items);
        list->items = NULL;
    } else if (obj->type == OBJ_DICT) {
        ObjDict* dict = (ObjDict*)obj;
        mem_free(&vm->mem, dict->entries);
        dict->entries = NULL;
    } else if (obj->type == OBJ_CLASS) {
        ObjClass* klass = (ObjClass*)obj;
        for (uint32_t i = 0; i < klass->field_count; i++) free(klass->field_names[i]);
        for (uint32_t i = 0; i < klass->method_count; i++) free(klass->method_names[i]);
        free(klass->field_names);
        free(klass->method_names);
        free(klass->methods);
        free(klass->method_static);
        for (uint32_t i = 0; i < klass->prop_count; i++) free(klass->prop_names[i]);
        free(klass->prop_names);
        free(klass->prop_getters);
        free(klass->prop_setters);
        mem_free(&vm->mem, klass->name);
    } else if (obj->type == OBJ_INSTANCE) {
        ObjInstance* instance = (ObjInstance*)obj;
        mem_free(&vm->mem, instance->fields);
        instance->fields = NULL;
    } else if (obj->type == OBJ_USERDATA) {
        ObjUserdata* object = (ObjUserdata*)obj;
        if (object->klass && object->klass->free_fn) {
            object->klass->free_fn(object->data);
        }
    }
}

void mem_account(VM* vm, size_t bytes) {
    vm->bytes_allocated += bytes;
    vm->object_count++;
}

void mem_bytes(VM* vm, size_t bytes) {
    vm->bytes_allocated += bytes;
}

void objects_free_all(VM* vm) {
    Obj* obj = vm->objects;
    while (obj) {
        Obj* next = obj->next;
        free_object(vm, obj);
        obj = next;
    }
    vm->objects = NULL;
    vm->object_count = 0;
}

// ------------------------------------------------------------------
// the host objects
// ------------------------------------------------------------------

HostClass* host_class_new(const char* name) {
    HostClass* klass = (HostClass*)calloc(1, sizeof(HostClass));
    if (!klass) {
        fprintf(stderr, "sps: out of memory\n");
        abort();
    }
    klass->name = strdup(name ? name : "?");
    return klass;
}

int host_class_add_method(HostClass* klass, const char* name, NativeFn fn, void* user) {
    for (int i = 0; i < klass->method_count; i++) {
        if (strcmp(klass->methods[i].name, name) == 0) {
            klass->methods[i].fn = fn;
            klass->methods[i].user = user;
            return i;
        }
    }
    if (klass->method_count == klass->method_cap) {
        int capacity = klass->method_cap ? klass->method_cap * 2 : 8;
        klass->methods = (HostMethod*)realloc(klass->methods, sizeof(HostMethod) * (size_t)capacity);
        if (!klass->methods) {
            fprintf(stderr, "sps: out of memory\n");
            abort();
        }
        klass->method_cap = capacity;
    }
    HostMethod* method = &klass->methods[klass->method_count];
    method->name = strdup(name);
    method->fn = fn;
    method->user = user;
    return klass->method_count++;
}

int host_class_find_method(HostClass* klass, const char* name) {
    for (int i = 0; i < klass->method_count; i++) {
        if (strcmp(klass->methods[i].name, name) == 0) return i;
    }
    return -1;
}

int host_class_add_property(HostClass* klass, const char* name, NativeFn getter,
                            NativeFn setter, void* user) {
    for (int i = 0; i < klass->property_count; i++) {
        if (strcmp(klass->properties[i].name, name) == 0) {
            klass->properties[i].getter = getter;
            klass->properties[i].setter = setter;
            klass->properties[i].user = user;
            return i;
        }
    }
    if (klass->property_count == klass->property_cap) {
        int capacity = klass->property_cap ? klass->property_cap * 2 : 8;
        klass->properties = (HostProperty*)realloc(klass->properties,
                                                   sizeof(HostProperty) * (size_t)capacity);
        if (!klass->properties) {
            fprintf(stderr, "sps: out of memory\n");
            abort();
        }
        klass->property_cap = capacity;
    }
    HostProperty* property = &klass->properties[klass->property_count];
    property->name = strdup(name);
    property->getter = getter;
    property->setter = setter;
    property->user = user;
    return klass->property_count++;
}

int host_class_find_property(HostClass* klass, const char* name) {
    for (int i = 0; i < klass->property_count; i++) {
        if (strcmp(klass->properties[i].name, name) == 0) return i;
    }
    return -1;
}

ObjUserdata* userdata_new(VM* vm, HostClass* klass, void* data) {
    ObjUserdata* object = (ObjUserdata*)mem_alloc(&vm->mem, sizeof(ObjUserdata));
    object->obj.type = OBJ_USERDATA;
    object->obj.next = vm->objects;
    vm->objects = &object->obj;
    object->klass = klass;
    object->data = data;
    mem_account(vm, sizeof(ObjUserdata));
    return object;
}

// ------------------------------------------------------------------
// classes and instances
// ------------------------------------------------------------------

ObjClass* class_new(VM* vm, const char* name, bool is_struct) {
    ObjClass* klass = (ObjClass*)mem_alloc(&vm->mem, sizeof(ObjClass));
    klass->obj.type = OBJ_CLASS;
    klass->obj.next = vm->objects;
    vm->objects = &klass->obj;
    klass->name = mem_strdup(&vm->mem, name ? name : "?");
    klass->is_struct = is_struct;
    klass->field_count = 0;
    klass->field_names = NULL;
    klass->method_count = 0;
    klass->method_names = NULL;
    klass->methods = NULL;
    klass->method_static = NULL;
    klass->init = NULL;
    klass->prop_count = 0;
    klass->prop_names = NULL;
    klass->prop_getters = NULL;
    klass->prop_setters = NULL;
    mem_account(vm, sizeof(ObjClass));
    return klass;
}

ObjInstance* instance_new(VM* vm, ObjClass* klass) {
    ObjInstance* instance = (ObjInstance*)mem_alloc(&vm->mem, sizeof(ObjInstance));
    instance->obj.type = OBJ_INSTANCE;
    instance->obj.next = vm->objects;
    vm->objects = &instance->obj;
    instance->klass = klass;
    instance->field_count = klass->field_count;
    instance->fields = (Value*)mem_alloc(&vm->mem, sizeof(Value) * (instance->field_count + 1));
    for (uint32_t i = 0; i < instance->field_count; i++) {
        instance->fields[i] = value_nil();
    }
    mem_account(vm, sizeof(ObjInstance) + sizeof(Value) * instance->field_count);
    return instance;
}

int class_find_field(ObjClass* klass, const char* name) {
    for (uint32_t i = 0; i < klass->field_count; i++) {
        if (strcmp(klass->field_names[i], name) == 0) return (int)i;
    }
    return -1;
}

int class_find_method(ObjClass* klass, const char* name) {
    for (uint32_t i = 0; i < klass->method_count; i++) {
        if (strcmp(klass->method_names[i], name) == 0) return (int)i;
    }
    return -1;
}

int class_find_property(ObjClass* klass, const char* name) {
    for (uint32_t i = 0; i < klass->prop_count; i++) {
        if (strcmp(klass->prop_names[i], name) == 0) return (int)i;
    }
    return -1;
}

ObjInstance* instance_copy(VM* vm, ObjInstance* source) {
    ObjInstance* copy = instance_new(vm, source->klass);
    for (uint32_t i = 0; i < source->field_count; i++) {
        copy->fields[i] = source->fields[i];
    }
    return copy;
}

// ------------------------------------------------------------------
// iterators
// ------------------------------------------------------------------

ObjIterator* iterator_new(VM* vm, Value target) {
    // validate before allocating/linking anything: this error may longjmp
    // straight to a try handler, so nothing may be half-registered
    if (target.type != VAL_LIST && target.type != VAL_STRING && target.type != VAL_DICT &&
        target.type != VAL_SET && target.type != VAL_BYTES) {
        vm_runtime_error(vm, 0, "type '%s' is not iterable", value_type_name(target.type));
        return NULL; // unreachable unless the error handler returns
    }

    ObjIterator* iter = (ObjIterator*)mem_alloc(&vm->mem, sizeof(ObjIterator));
    iter->obj.type = OBJ_ITERATOR;
    iter->obj.next = vm->objects;
    vm->objects = &iter->obj;
    iter->index = 0;
    iter->keys = NULL;
    iter->pair_mode = false;
    iter->target = target;

    switch (target.type) {
        case VAL_LIST:
            iter->kind = ITER_LIST;
            iter->count = ((ObjList*)target.as.obj)->count;
            break;
        case VAL_STRING:
            iter->kind = ITER_STRING;
            iter->count = ((ObjString*)target.as.obj)->len;
            break;
        case VAL_DICT: {
            iter->kind = ITER_DICT;
            ObjDict* dict = (ObjDict*)target.as.obj;
            ObjList* keys = list_new(vm);
            for (uint32_t i = 0; i < dict->capacity; i++) {
                if (dict->entries[i].state == 1) {
                    list_push(vm, keys, dict->entries[i].key);
                }
            }
            iter->keys = keys;
            iter->count = keys->count;
            break;
        }
        case VAL_SET: {
            iter->kind = ITER_DICT;
            ObjSet* set = (ObjSet*)target.as.obj;
            ObjList* keys = list_new(vm);
            for (uint32_t i = 0; i < set->dict->capacity; i++) {
                if (set->dict->entries[i].state == 1) {
                    list_push(vm, keys, set->dict->entries[i].key);
                }
            }
            iter->keys = keys;
            iter->count = keys->count;
            break;
        }
        case VAL_BYTES: {
            ObjBytes* bytes = (ObjBytes*)target.as.obj;
            ObjList* ints = list_new(vm);
            for (uint32_t i = 0; i < bytes->len; i++) list_push(vm, ints, value_int(bytes->data[i]));
            iter->kind = ITER_LIST;
            iter->target = value_obj(&ints->obj);
            iter->count = bytes->len;
            break;
        }
        default:
            // unreachable: the type was validated above
            return NULL;
    }
    mem_account(vm, sizeof(ObjIterator));
    return iter;
}

ObjIterator* iterator_new_instance(VM* vm, Value target) {
    ObjIterator* iter = (ObjIterator*)mem_alloc(&vm->mem, sizeof(ObjIterator));
    iter->obj.type = OBJ_ITERATOR;
    iter->obj.next = vm->objects;
    vm->objects = &iter->obj;
    iter->kind = ITER_INSTANCE;
    iter->index = 0;
    iter->keys = NULL;
    iter->pair_mode = false;
    iter->target = target;
    iter->count = 0;
    mem_account(vm, sizeof(ObjIterator));
    return iter;
}

const char* value_type_name(ValueType type) {
    switch (type) {
        case VAL_NIL:     return "nil";
        case VAL_BOOL:    return "bool";
        case VAL_INT:     return "int";
        case VAL_FLOAT:   return "double";
        case VAL_FLOAT32: return "float";
        case VAL_STRING:  return "str";
        case VAL_LIST:    return "list";
        case VAL_DICT:    return "dict";
        case VAL_USERDATA: return "object";
        case VAL_HOSTCLASS: return "class";
        case VAL_OBJECT:  return "object";
        case VAL_CLASS:   return "class";
        case VAL_CLOSURE: return "fn";
        case VAL_SET:     return "set";
        case VAL_BYTES:   return "bytes";
        case VAL_ITERATOR: return "iterator";
        case VAL_NATIVE:  return "fn";
    }
    return "?";
}

bool type_from_name(const char* name, int length, ValueType* out) {
    static const struct {
        const char* name;
        ValueType   type;
    } TYPES[] = {
        { "int", VAL_INT },
        { "float", VAL_FLOAT32 },
        { "double", VAL_FLOAT },
        { "str", VAL_STRING },
        { "string", VAL_STRING },
        { "bool", VAL_BOOL },
        { "list", VAL_LIST },
        { "dict", VAL_DICT },
        { "set", VAL_SET },
        { "bytes", VAL_BYTES }
    };
    for (size_t i = 0; i < sizeof(TYPES) / sizeof(TYPES[0]); i++) {
        if ((int)strlen(TYPES[i].name) == length &&
            memcmp(TYPES[i].name, name, (size_t)length) == 0) {
            *out = TYPES[i].type;
            return true;
        }
    }
    return false;
}

// ------------------------------------------------------------------
// comparison
// ------------------------------------------------------------------
bool values_equal(Value a, Value b) {
    if (value_is_number(a) && value_is_number(b)) {
        if (a.type == VAL_INT && b.type == VAL_INT) return a.as.integer == b.as.integer;
        double x = a.type == VAL_INT ? (double)a.as.integer : a.as.number;
        double y = b.type == VAL_INT ? (double)b.as.integer : b.as.number;
        // when one operand is float32, round the other to float32 so that
        // float d = 0.1 + 0.2;  if d == 0.3: works as expected
        if (a.type == VAL_FLOAT32 || b.type == VAL_FLOAT32) {
            x = (double)(float)x;
            y = (double)(float)y;
        }
        return x == y;
    }
    if (a.type == VAL_STRING && b.type == VAL_STRING) {
        ObjString* x = (ObjString*)a.as.obj;
        ObjString* y = (ObjString*)b.as.obj;
        return x->len == y->len && memcmp(x->chars, y->chars, x->len) == 0;
    }
    if (a.type == VAL_LIST && b.type == VAL_LIST) {
        ObjList* x = (ObjList*)a.as.obj;
        ObjList* y = (ObjList*)b.as.obj;
        if (x->count != y->count) return false;
        for (uint32_t i = 0; i < x->count; i++) {
            if (!values_equal(x->items[i], y->items[i])) return false;
        }
        return true;
    }
    if (a.type == VAL_BOOL && b.type == VAL_BOOL) return a.as.boolean == b.as.boolean;
    if (a.type == VAL_NIL && b.type == VAL_NIL) return true;
    if (a.type == VAL_NATIVE && b.type == VAL_NATIVE) return a.as.native == b.as.native;
    if (a.type == VAL_CLOSURE && b.type == VAL_CLOSURE) return a.as.obj == b.as.obj;
    if (a.type == VAL_ITERATOR && b.type == VAL_ITERATOR) return a.as.obj == b.as.obj;
    if (a.type == VAL_OBJECT && b.type == VAL_OBJECT) {
        ObjInstance* x = (ObjInstance*)a.as.obj;
        ObjInstance* y = (ObjInstance*)b.as.obj;
        if (x == y) return true; // identity: the same instance is equal to itself
        // a struct compares by value; a class by identity (handled above)
        if (x->klass == y->klass && x->klass->is_struct) {
            for (uint32_t i = 0; i < x->field_count; i++) {
                if (!values_equal(x->fields[i], y->fields[i])) return false;
            }
            return true;
        }
        return false;
    }
    if (a.type == VAL_USERDATA && b.type == VAL_USERDATA) return a.as.obj == b.as.obj;
    if (a.type == VAL_HOSTCLASS && b.type == VAL_HOSTCLASS) return a.as.pointer == b.as.pointer;
    if (a.type == VAL_CLASS && b.type == VAL_CLASS) return a.as.obj == b.as.obj;
    if (a.type == VAL_BYTES && b.type == VAL_BYTES) {
        ObjBytes* x = (ObjBytes*)a.as.obj;
        ObjBytes* y = (ObjBytes*)b.as.obj;
        return x->len == y->len && (x->len == 0 || memcmp(x->data, y->data, x->len) == 0);
    }
    if (a.type == VAL_SET && b.type == VAL_SET) {
        ObjSet* x = (ObjSet*)a.as.obj;
        ObjSet* y = (ObjSet*)b.as.obj;
        if (x->dict->count != y->dict->count) return false;
        for (uint32_t i = 0; i < x->dict->capacity; i++) {
            if (x->dict->entries[i].state != 1) continue;
            if (!dict_get(y->dict, x->dict->entries[i].key, NULL)) return false;
        }
        return true;
    }
    return false;
}

bool values_compare(Value a, Value b, int* result) {
    if (value_is_number(a) && value_is_number(b)) {
        if (a.type == VAL_INT && b.type == VAL_INT) {
            *result = a.as.integer < b.as.integer ? -1 : (a.as.integer > b.as.integer ? 1 : 0);
        } else {
            double x = a.type == VAL_INT ? (double)a.as.integer : a.as.number;
            double y = b.type == VAL_INT ? (double)b.as.integer : b.as.number;
            if (a.type == VAL_FLOAT32 || b.type == VAL_FLOAT32) {
                x = (double)(float)x;
                y = (double)(float)y;
            }
            *result = x < y ? -1 : (x > y ? 1 : 0);
        }
        return true;
    }
    if (a.type == VAL_STRING && b.type == VAL_STRING) {
        ObjString* x = (ObjString*)a.as.obj;
        ObjString* y = (ObjString*)b.as.obj;
        size_t min_len = x->len < y->len ? x->len : y->len;
        int cmp = min_len ? memcmp(x->chars, y->chars, min_len) : 0;
        if (cmp == 0) cmp = x->len < y->len ? -1 : (x->len > y->len ? 1 : 0);
        *result = cmp < 0 ? -1 : (cmp > 0 ? 1 : 0);
        return true;
    }
    return false;
}

// ------------------------------------------------------------------
// output
// ------------------------------------------------------------------

// the shortest representation that reads back to the same value
// when no_e is set the number is written in plain fixed-point notation
// without scientific 'e' shortening
static void format_double(char* buffer, size_t size, double value, bool no_e) {
    if (no_e) {
        // pick the smallest fixed-point precision that round-trips, then trim zeros
        for (int precision = 6; precision <= 17; precision++) {
            snprintf(buffer, size, "%.*f", precision, value);
            if (strtod(buffer, NULL) == value) break;
        }
        char* dot = strchr(buffer, '.');
        if (dot) {
            char* p = buffer + strlen(buffer);
            while (p > dot + 1 && *(p - 1) == '0') *--p = '\0';
            if (p == dot + 1) {
                *p = '0';
                *(p + 1) = '\0';
            }
        }
    } else {
        for (int precision = 15; precision <= 17; precision++) {
            snprintf(buffer, size, "%.*g", precision, value);
            if (strtod(buffer, NULL) == value) break;
        }
    }
}

static void write_double(VM* vm, FILE* out, double value) {
    char buffer[512];
    format_double(buffer, sizeof(buffer), value, vm->no_e);
    // if the result looks like an integer - add ".0" like Python does
    bool has_dot = false;
    for (const char* p = buffer; *p; p++) {
        if (*p == '.' || *p == 'e' || *p == 'E' || *p == 'n' || *p == 'i') {
            has_dot = true;
            break;
        }
    }
    fputs(buffer, out);
    if (!has_dot) fputs(".0", out);
}

static void write_float32(VM* vm, FILE* out, double value) {
    char buffer[512];
    float single = (float)value;
    if (vm->no_e) {
        format_double(buffer, sizeof(buffer), (double)single, true);
    } else {
        for (int precision = 6; precision <= 9; precision++) {
            snprintf(buffer, sizeof(buffer), "%.*g", precision, (double)single);
            if ((float)strtod(buffer, NULL) == single) break;
        }
    }
    bool has_dot = false;
    for (const char* p = buffer; *p; p++) {
        if (*p == '.' || *p == 'e' || *p == 'E' || *p == 'n' || *p == 'i') {
            has_dot = true;
            break;
        }
    }
    fputs(buffer, out);
    if (!has_dot) fputs(".0", out);
}

void value_write(VM* vm, FILE* out, Value value) {
    switch (value.type) {
        case VAL_NIL:
            fputs("nil", out);
            break;
        case VAL_BOOL:
            fputs(value.as.boolean ? "true" : "false", out);
            break;
        case VAL_INT:
            fprintf(out, "%lld", (long long)value.as.integer);
            break;
        case VAL_FLOAT:
            write_double(vm, out, value.as.number);
            break;
        case VAL_FLOAT32:
            write_float32(vm, out, value.as.number);
            break;
        case VAL_STRING: {
            ObjString* str = (ObjString*)value.as.obj;
            fwrite(str->chars, 1, str->len, out);
            break;
        }
        case VAL_LIST: {
            ObjList* list = (ObjList*)value.as.obj;
            fputc('[', out);
            for (uint32_t i = 0; i < list->count; i++) {
                if (i) fputs(", ", out);
                value_write(vm, out, list->items[i]);
            }
            fputc(']', out);
            break;
        }
        case VAL_DICT: {
            ObjDict* dict = (ObjDict*)value.as.obj;
            fputc('{', out);
            bool first = true;
            for (uint32_t i = 0; i < dict->capacity; i++) {
                if (dict->entries[i].state != 1) continue;
                if (!first) fputs(", ", out);
                first = false;
                value_write(vm, out, dict->entries[i].key);
                fputs(": ", out);
                value_write(vm, out, dict->entries[i].value);
            }
            fputc('}', out);
            break;
        }
        case VAL_HOSTCLASS: {
            HostClass* klass = (HostClass*)value.as.pointer;
            fprintf(out, "<class %s>", klass->name);
            break;
        }
        case VAL_USERDATA: {
            ObjUserdata* object = (ObjUserdata*)value.as.obj;
            fprintf(out, "<%s object>", object->klass ? object->klass->name : "host");
            break;
        }
        case VAL_OBJECT: {
            ObjInstance* instance = (ObjInstance*)value.as.obj;
            fprintf(out, "%s{", instance->klass->name);
            for (uint32_t i = 0; i < instance->field_count; i++) {
                if (i) fputs(", ", out);
                fprintf(out, "%s: ", instance->klass->field_names[i]);
                value_write(vm, out, instance->fields[i]);
            }
            fputc('}', out);
            break;
        }
        case VAL_CLASS: {
            ObjClass* klass = (ObjClass*)value.as.obj;
            fprintf(out, "<class %s>", klass->name);
            break;
        }
        case VAL_CLOSURE: {
            ObjClosure* closure = (ObjClosure*)value.as.obj;
            fprintf(out, "<fn %s>", closure->proto->name ? closure->proto->name : "?");
            break;
        }
        case VAL_NATIVE:
            fputs("<native fn>", out);
            break;
        case VAL_ITERATOR:
            fputs("<iterator>", out);
            break;
        case VAL_SET: {
            ObjSet* set = (ObjSet*)value.as.obj;
            fputc('{', out);
            bool first = true;
            for (uint32_t i = 0; i < set->dict->capacity; i++) {
                if (set->dict->entries[i].state != 1) continue;
                if (!first) fputs(", ", out);
                first = false;
                value_write(vm, out, set->dict->entries[i].key);
            }
            fputc('}', out);
            break;
        }
        case VAL_BYTES: {
            ObjBytes* bytes = (ObjBytes*)value.as.obj;
            fputs("b\"", out);
            for (uint32_t i = 0; i < bytes->len; i++) {
                unsigned char c = bytes->data[i];
                if (c == '"' || c == '\\') fprintf(out, "\\%c", c);
                else if (c == '\n') fputs("\\n", out);
                else if (c == '\r') fputs("\\r", out);
                else if (c == '\t') fputs("\\t", out);
                else if (c >= 32 && c < 127) fputc(c, out);
                else fprintf(out, "\\x%02x", c);
            }
            fputc('"', out);
            break;
        }
    }
}

ObjString* string_from_value(VM* vm, Value value) {
    if (value.type == VAL_OBJECT && vm->tostring_depth == 0 &&
        vm_has_method(vm, value, "toString")) {
        // a custom textual representation wins over the default field dump;
        // the depth guard keeps a toString() that returns/converts instances
        // (including itself) from recursing forever
        vm->tostring_depth++;
        Value out;
        bool ok = vm_call_method(vm, value, "toString", 0, NULL, &out);
        if (ok && out.type == VAL_STRING) {
            vm->tostring_depth--;
            return (ObjString*)out.as.obj;
        }
        if (ok) {
            ObjString* result = string_from_value(vm, out);
            vm->tostring_depth--;
            return result;
        }
        vm->tostring_depth--;
    }
    if (value.type == VAL_STRING) {
        ObjString* str = (ObjString*)value.as.obj;
        return string_new(vm, str->chars, str->len);
    }

    char buffer[128];
    size_t length = 0;
    switch (value.type) {
        case VAL_NIL:
            length = (size_t)snprintf(buffer, sizeof(buffer), "nil");
            break;
        case VAL_BOOL:
            length = (size_t)snprintf(buffer, sizeof(buffer), "%s", value.as.boolean ? "true" : "false");
            break;
        case VAL_INT:
            length = (size_t)snprintf(buffer, sizeof(buffer), "%lld", (long long)value.as.integer);
            break;
        case VAL_FLOAT: {
            char tmp[512];
            format_double(tmp, sizeof(tmp), value.as.number, vm->no_e);
            bool has_dot = false;
            for (size_t i = 0; i < strlen(tmp); i++) {
                if (tmp[i] == '.' || tmp[i] == 'e' || tmp[i] == 'E' || tmp[i] == 'n' || tmp[i] == 'i') { has_dot = true; break; }
            }
            length = (size_t)snprintf(buffer, sizeof(buffer), "%s%s", tmp, has_dot ? "" : ".0");
            break;
        }
        case VAL_FLOAT32: {
            char tmp[512];
            float f32 = (float)value.as.number;
            format_double(tmp, sizeof(tmp), (double)f32, vm->no_e);
            bool has_dot = false;
            for (size_t i = 0; i < strlen(tmp); i++) {
                if (tmp[i] == '.' || tmp[i] == 'e' || tmp[i] == 'E' || tmp[i] == 'n' || tmp[i] == 'i') { has_dot = true; break; }
            }
            length = (size_t)snprintf(buffer, sizeof(buffer), "%s%s", tmp, has_dot ? "" : ".0");
            break;
        }
        case VAL_LIST: {
            ObjList* list = (ObjList*)value.as.obj;
            size_t total = 2;
            for (uint32_t i = 0; i < list->count; i++) {
                ObjString* item = string_from_value(vm, list->items[i]);
                total += item->len + 2;
            }
            char* buffer2 = (char*)malloc(total + 1);
            size_t pos = 0;
            buffer2[pos++] = '[';
            for (uint32_t i = 0; i < list->count; i++) {
                if (i) { buffer2[pos++] = ','; buffer2[pos++] = ' '; }
                ObjString* item = string_from_value(vm, list->items[i]);
                memcpy(buffer2 + pos, item->chars, item->len);
                pos += item->len;
            }
            buffer2[pos++] = ']';
            ObjString* result = string_new(vm, buffer2, pos);
            free(buffer2);
            return result;
        }
        case VAL_CLASS: {
            ObjClass* klass = (ObjClass*)value.as.obj;
            length = (size_t)snprintf(buffer, sizeof(buffer), "<class %s>", klass->name);
            break;
        }
        case VAL_HOSTCLASS: {
            HostClass* klass = (HostClass*)value.as.pointer;
            length = (size_t)snprintf(buffer, sizeof(buffer), "<class %s>", klass->name);
            break;
        }
        case VAL_USERDATA: {
            ObjUserdata* object = (ObjUserdata*)value.as.obj;
            length = (size_t)snprintf(buffer, sizeof(buffer), "<%s object>",
                                      object->klass ? object->klass->name : "host");
            break;
        }
        case VAL_OBJECT: {
            ObjInstance* instance = (ObjInstance*)value.as.obj;
            length = (size_t)snprintf(buffer, sizeof(buffer), "%s{", instance->klass->name);
            for (uint32_t i = 0; i < instance->field_count && length < sizeof(buffer) - 32; i++) {
                ObjString* item = string_from_value(vm, instance->fields[i]);
                length += (size_t)snprintf(buffer + length, sizeof(buffer) - length, "%s%s: ",
                                          i ? ", " : "", instance->klass->field_names[i]);
                length += (size_t)snprintf(buffer + length, sizeof(buffer) - length, "%s",
                                          item->chars);
            }
            length += (size_t)snprintf(buffer + length, sizeof(buffer) - length, "}");
            break;
        }
        case VAL_CLOSURE: {
            ObjClosure* closure = (ObjClosure*)value.as.obj;
            length = (size_t)snprintf(buffer, sizeof(buffer), "<fn %s>",
                                      closure->proto->name ? closure->proto->name : "?");
            break;
        }
        case VAL_NATIVE:
            length = (size_t)snprintf(buffer, sizeof(buffer), "<native fn>");
            break;
        case VAL_ITERATOR:
            length = (size_t)snprintf(buffer, sizeof(buffer), "<iterator>");
            break;
        case VAL_SET: {
            ObjSet* set = (ObjSet*)value.as.obj;
            size_t cap = 64;
            char* text = (char*)malloc(cap);
            if (!text) break;
            size_t pos = 0;
            text[pos++] = '{';
            bool first = true;
            for (uint32_t i = 0; i < set->dict->capacity; i++) {
                if (set->dict->entries[i].state != 1) continue;
                ObjString* item = string_from_value(vm, set->dict->entries[i].key);
                size_t need = pos + item->len + 3;
                if (need > cap) {
                    while (cap < need) cap *= 2;
                    text = (char*)realloc(text, cap);
                    if (!text) return string_new(vm, "{...}", 5);
                }
                if (!first) { text[pos++] = ','; text[pos++] = ' '; }
                first = false;
                memcpy(text + pos, item->chars, item->len);
                pos += item->len;
            }
            text[pos++] = '}';
            ObjString* result = string_new(vm, text, pos);
            free(text);
            return result;
        }
        case VAL_BYTES: {
            ObjBytes* bytes = (ObjBytes*)value.as.obj;
            size_t cap = (size_t)bytes->len * 4 + 4;
            char* text = (char*)malloc(cap);
            if (!text) break;
            size_t pos = 0;
            text[pos++] = 'b';
            text[pos++] = '"';
            for (uint32_t i = 0; i < bytes->len; i++) {
                unsigned char c = bytes->data[i];
                if (c == '"' || c == '\\') {
                    text[pos++] = '\\';
                    text[pos++] = (char)c;
                } else if (c == '\n') { text[pos++] = '\\'; text[pos++] = 'n'; }
                else if (c == '\r') { text[pos++] = '\\'; text[pos++] = 'r'; }
                else if (c == '\t') { text[pos++] = '\\'; text[pos++] = 't'; }
                else if (c >= 32 && c < 127) text[pos++] = (char)c;
                else pos += (size_t)snprintf(text + pos, cap - pos, "\\x%02x", c);
            }
            text[pos++] = '"';
            ObjString* result = string_new(vm, text, pos);
            free(text);
            return result;
        }
        default:
            length = 0;
            break;
    }
    return string_new(vm, buffer, length);
}
