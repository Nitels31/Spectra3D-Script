// Spectra3D Script - virtual machine (stack based bytecode interpreter)
#include "internal/vm.h"
#include "internal/builtins.h"
#include "internal/dict.h"
#include "internal/methods.h"
#include "internal/spslib.h"
#include "internal/term.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static void close_upvalues_from(VM* vm, Value* location);

// Returns true when the value is a finite decimal (e.g. 0.1, 0.2, 0.3) that
// can be written as N / 10^k for a small k. Used to detect binary floating
// point remainders like 0.1 + 0.2 != 0.3.
static bool is_finite_decimal(double v) {
    if (v == 0.0) return true;
    double scale = 10.0;
    for (int k = 1; k <= 12; k++) {
        double s = v * scale;
        if (s == (double)(long long)s) return true;
        scale *= 10.0;
    }
    return false;
}

// When binary exceptions are disabled (no -$ex), round float results on
// finite-decimal operands back to a clean decimal: 0.1 + 0.2 -> 0.3,
// not 0.30000000000000004. With -$ex the raw imprecise value is kept.
#define CHECK_BINARY_REMAINDER(a, b, r) do { \
    if (vm->no_ex_depth == 0) { \
        if (is_finite_decimal(a) && is_finite_decimal(b)) { \
            double factor = 1.0; \
            for (int k = 1; k <= 12; k++) factor *= 10.0; \
            r = round(r * factor) / factor; \
        } \
    } \
} while (0)

// Runs the bytecode until the number of frames drops to stop_frame. The host
// uses it to call a function of the language from the outside.
static bool vm_execute(VM* vm, int stop_frame);

static Value native_value(NativeEntry* entry) {
    Value value;
    value.type = VAL_NATIVE;
    value.as.native = entry;
    return value;
}

static NativeEntry* native_entry_for(VM* vm, NativeFn fn) {
    for (int i = 0; i < vm->native_count; i++) {
        if (vm->natives[i].fn == fn) return vm->natives[i].entry;
    }
    return NULL;
}

// Builtin namespaces: a native function can also act as an object with
// members, e.g. random.range(a, b) instead of random_range(a, b).
static NativeEntry* native_namespace_member(VM* vm, Value receiver, const char* member) {
    if (receiver.type != VAL_NATIVE || !receiver.as.native) return NULL;
    if (receiver.as.native->fn == sps_random) {
        if (strcmp(member, "range") == 0) return native_entry_for(vm, sps_random_range);
        if (strcmp(member, "float") == 0) return native_entry_for(vm, sps_random);
        if (strcmp(member, "choice") == 0) return native_entry_for(vm, sps_rand_choice);
        if (strcmp(member, "shuffle") == 0) return native_entry_for(vm, sps_shuffle);
        if (strcmp(member, "seed") == 0) return native_entry_for(vm, sps_seed);
        if (strcmp(member, "point") == 0) return native_entry_for(vm, sps_random_point);
    }
    return NULL;
}

static void* xmalloc(size_t size) {
    void* ptr = malloc(size);
    if (!ptr) {
        fprintf(stderr, "sps: out of memory\n");
        abort();
    }
    return ptr;
}

// ------------------------------------------------------------------
// the native functions
// ------------------------------------------------------------------

int vm_register_native(VM* vm, const char* name, NativeFn fn, void* user) {
    int index = vm_find_native(vm, name);
    if (index >= 0) {
        vm->natives[index].fn = fn;
        vm->natives[index].user = user;
        // script values hold the NativeEntry, so it must be updated too —
        // otherwise a host override of a core builtin silently calls the core
        if (vm->natives[index].entry) {
            vm->natives[index].entry->fn = fn;
            vm->natives[index].entry->user = user;
        }
        return index;
    }
    if (vm->native_count == vm->native_cap) {
        int capacity = vm->native_cap ? vm->native_cap * 2 : 32;
        vm->natives = (NativeBinding*)mem_realloc(&vm->mem, vm->natives, sizeof(NativeBinding) * (size_t)capacity);
        vm->native_cap = capacity;
    }
    NativeBinding* binding = &vm->natives[vm->native_count];
    binding->name = mem_strdup(&vm->mem, name);
    binding->fn = fn;
    binding->user = user;
    binding->entry = (NativeEntry*)mem_alloc(&vm->mem, sizeof(NativeEntry));
    binding->entry->fn = fn;
    binding->entry->user = user;
    return vm->native_count++;
}

int vm_register_host_class(VM* vm, const char* name) {
    for (int i = 0; i < vm->host_class_count; i++) {
        if (strcmp(vm->host_classes[i]->name, name) == 0) return i;
    }
    if (vm->host_class_count == vm->host_class_cap) {
        int capacity = vm->host_class_cap ? vm->host_class_cap * 2 : 8;
        vm->host_classes = (HostClass**)mem_realloc(&vm->mem, vm->host_classes,
                                                   sizeof(HostClass*) * (size_t)capacity);
        vm->host_class_cap = capacity;
    }
    vm->host_classes[vm->host_class_count] = host_class_new(name);
    return vm->host_class_count++;
}

static Value host_class_value(HostClass* klass) {
    Value value;
    value.type = VAL_HOSTCLASS;
    value.as.pointer = klass;
    return value;
}

int vm_find_native(VM* vm, const char* name) {
    for (int i = 0; i < vm->native_count; i++) {
        if (strcmp(vm->natives[i].name, name) == 0) return i;
    }
    return -1;
}

// ------------------------------------------------------------------
// lifecycle
// ------------------------------------------------------------------

// ------------------------------------------------------------------
// the cache of the method lookups
// ------------------------------------------------------------------

#define METHOD_CACHE_SIZE 512

// The method lookup walks the methods of the class and compares the names.
// The cache remembers the result of the last lookups, so a call of a method
// of a hot class costs one hash instead of the scan.
static uint32_t method_cache_hash(void* klass, const char* name) {
    uint32_t hash = 2166136261u;
    uintptr_t key = (uintptr_t)klass;
    for (int i = 0; i < (int)sizeof(uintptr_t); i++) {
        hash ^= (unsigned char)(key >> (i * 8));
        hash *= 16777619u;
    }
    for (const char* p = name; *p; p++) {
        hash ^= (unsigned char)*p;
        hash *= 16777619u;
    }
    return hash;
}

static int vm_find_method(VM* vm, ObjClass* klass, const char* name) {
    if (vm->method_cache == NULL) {
        vm->method_cache = (MethodCacheEntry*)xmalloc(sizeof(MethodCacheEntry) * METHOD_CACHE_SIZE);
        memset(vm->method_cache, 0, sizeof(MethodCacheEntry) * METHOD_CACHE_SIZE);
        vm->method_cache_size = METHOD_CACHE_SIZE;
    }

    uint32_t slot = method_cache_hash(klass, name) & (uint32_t)(METHOD_CACHE_SIZE - 1);
    MethodCacheEntry* entry = &vm->method_cache[slot];
    if (entry->klass == (void*)klass && entry->name != NULL && strcmp(entry->name, name) == 0) {
        return entry->index;
    }

    int index = class_find_method(klass, name);
    if (index >= 0) {
        entry->klass = (void*)klass;
        entry->name = name;
        entry->index = index;
    }
    return index;
}

VM* vm_new(Program* program) {
    VM* vm = (VM*)xmalloc(sizeof(VM));
    memset(vm, 0, sizeof(VM));

    vm->program = program;
    mem_system_init(&vm->mem, NULL, 0);

    vm->stack = (Value*)mem_alloc(&vm->mem, sizeof(Value) * VM_STACK_MAX);
    vm->frames = (CallFrame*)mem_alloc(&vm->mem, sizeof(CallFrame) * VM_FRAME_INIT);
    vm->frame_cap = VM_FRAME_INIT;
    vm->frame_arena = (Value*)mem_alloc(&vm->mem, sizeof(Value) * VM_FRAME_ARENA_INIT);
    vm->arena_cap = VM_FRAME_ARENA_INIT;
    vm->arena_top = 0;
    vm->handlers = (ErrorHandler*)mem_alloc(&vm->mem, sizeof(ErrorHandler) * VM_HANDLER_INIT);
    vm->handler_cap = VM_HANDLER_INIT;
    vm->handler_count = 0;

    vm->global_count = 0;
    vm->globals = NULL;

    vm->bytes_allocated = 0;
    vm->object_count = 0;
    vm->exit_code = 0;

    for (int i = 0; i < SPS_BUILTIN_COUNT; i++) {
        vm_register_native(vm, SPS_BUILTINS[i].name, SPS_BUILTINS[i].fn, NULL);
    }
    return vm;
}

void vm_set_script_args(VM* vm, int argc, char** argv) {
    vm->script_argc = argc;
    vm->script_args = argv; // borrowed: the caller owns the strings
}

void vm_init_globals(VM* vm) {
    free(vm->globals);
    vm->global_count = vm->program->global_count;
    size_t count = vm->global_count > 0 ? (size_t)vm->global_count : 1;
    vm->globals = (Value*)xmalloc(sizeof(Value) * count);
    for (int i = 0; i < vm->global_count; i++) vm->globals[i] = value_nil();

    /* First, match host classes by name (so they are not overwritten by natives). */
    for (int i = 0; i < vm->host_class_count; i++) {
        const char* hc_name = vm->host_classes[i]->name;
        for (int j = 0; j < vm->global_count; j++) {
            if (vm->program->global_names[j] &&
                strcmp(vm->program->global_names[j], hc_name) == 0) {
                vm->globals[j] = host_class_value(vm->host_classes[i]);
                break;
            }
        }
    }

    /* Then place natives in any remaining NIL slots. */
    int natives = vm->native_count;
    if (natives > vm->global_count) natives = vm->global_count;
    for (int i = 0; i < natives; i++) {
        if (vm->globals[i].type == VAL_NIL) {
            vm->globals[i] = native_value(vm->natives[i].entry);
        }
    }

    /* The "args" global: the arguments given to the script (after "--"). */
    for (int j = 0; j < vm->global_count; j++) {
        if (vm->program->global_names[j] &&
            strcmp(vm->program->global_names[j], "args") == 0) {
            ObjList* list = list_new(vm);
            for (int i = 0; i < vm->script_argc; i++) {
                ObjString* text = string_new_cstr(vm, vm->script_args[i]);
                list_push(vm, list, value_obj(&text->obj));
            }
            vm->globals[j] = value_obj(&list->obj);
            break;
        }
    }
}

void vm_free(VM* vm) {
    if (!vm) return;
    objects_free_all(vm);
    mem_free(&vm->mem, vm->stack);
    mem_free(&vm->mem, vm->frame_arena);
    mem_free(&vm->mem, vm->frames);
    mem_free(&vm->mem, vm->handlers);
    free(vm->globals);
    for (int i = 0; i < vm->native_count; i++) {
        mem_free(&vm->mem, vm->natives[i].name);
        mem_free(&vm->mem, vm->natives[i].entry);
    }
    mem_free(&vm->mem, vm->natives);
    for (int i = 0; i < vm->host_class_count; i++) {
        HostClass* klass = vm->host_classes[i];
        for (int j = 0; j < klass->method_count; j++) free(klass->methods[j].name);
        free(klass->methods);
        free(klass->name);
        free(klass);
    }
    mem_free(&vm->mem, vm->host_classes);
    mem_system_release_all(&vm->mem);
    sps_testtime_report();
    free(vm);
}

// ------------------------------------------------------------------
// errors
// ------------------------------------------------------------------

void vm_runtime_error(VM* vm, int line, const char* fmt, ...) {
    char message[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(message, sizeof(message), fmt, args);
    va_end(args);

    if (vm->handler_count > 0) {
        // the error is caught by a try block: restore the state and continue
        ErrorHandler* handler = &vm->handlers[--vm->handler_count];

        close_upvalues_from(vm, &vm->frame_arena[handler->arena_top]);
        vm->frame_count = handler->frame_count;
        vm->stack_top = handler->stack_top;
        vm->arena_top = handler->arena_top;

        ObjString* text = string_new(vm, message, strlen(message));
        vm->stack[vm->stack_top++] = value_obj(&text->obj);

        CallFrame* target = &vm->frames[vm->frame_count - 1];
        vm->error_ip = target->closure->proto->code + handler->handler_offset;
        longjmp(*vm->error_jump, 1);
    }

    if (vm->error_handler) {
        // the host wants to handle the error itself
        vm->has_error = true;
        vm->error_handler(vm, message, vm->error_user);
        longjmp(*vm->error_jump, 2);
    }

    fflush(stdout);
    term_color(stderr, TERM_DIM);
    fprintf(stderr, "%s:%d: ", vm->script_name ? vm->script_name : "<script>",
            line);
    term_reset(stderr);
    term_color(stderr, TERM_BRED);
    fprintf(stderr, "error");
    term_reset(stderr);
    fprintf(stderr, ": %s\n", message);

    for (int i = vm->frame_count - 1; i >= 0; i--) {
        CallFrame* frame = &vm->frames[i];
        term_color(stderr, TERM_DIM);
        fprintf(stderr, "  in %s (line %d)\n",
                frame->closure && frame->closure->proto->name ? frame->closure->proto->name : "?",
                frame->line);
        term_reset(stderr);
    }
    fflush(stderr);
    vm->exit_code = 1;
    if (vm->error_jump != NULL) {
        longjmp(*vm->error_jump, 2);
    }
    abort();
}

void vm_print_stats(VM* vm) {
    fprintf(stderr, "[sps] objects: %zu, allocated: %zu bytes\n", vm->object_count,
            vm->bytes_allocated);
}

// ------------------------------------------------------------------
// upvalues
// ------------------------------------------------------------------

static ObjUpvalue* capture_upvalue(VM* vm, Value* location) {
    ObjUpvalue* previous = NULL;
    ObjUpvalue* current = vm->open_upvalues;

    while (current != NULL && current->location > location) {
        previous = current;
        current = current->next;
    }
    if (current != NULL && current->location == location) return current;

    ObjUpvalue* created = (ObjUpvalue*)xmalloc(sizeof(ObjUpvalue));
    created->obj.type = OBJ_UPVALUE;
    created->obj.next = vm->objects;
    vm->objects = &created->obj;
    created->location = location;
    created->closed = value_nil();
    created->is_closed = false;
    created->next = current;
    if (previous) previous->next = created;
    else vm->open_upvalues = created;
    mem_account(vm, sizeof(ObjUpvalue));
    return created;
}

static void close_upvalues_from(VM* vm, Value* location) {
    while (vm->open_upvalues != NULL && vm->open_upvalues->location >= location) {
        ObjUpvalue* upvalue = vm->open_upvalues;
        upvalue->closed = *upvalue->location;
        upvalue->location = NULL;
        upvalue->is_closed = true;
        vm->open_upvalues = upvalue->next;
    }
}

// ------------------------------------------------------------------
// frames
// ------------------------------------------------------------------

static void ensure_frame_arena(VM* vm, size_t needed) {
    if (vm->arena_top + needed <= vm->arena_cap) return;
    size_t new_cap = vm->arena_cap ? vm->arena_cap * 2 : VM_FRAME_ARENA_INIT;
    while (vm->arena_top + needed > new_cap) new_cap *= 2;
    uintptr_t old_addr = (uintptr_t)vm->frame_arena;
    Value* new_arena = (Value*)mem_realloc(&vm->mem, vm->frame_arena, sizeof(Value) * new_cap);
    vm->frame_arena = new_arena;
    vm->arena_cap = new_cap;
    for (int i = 0; i < vm->frame_count; i++) {
        vm->frames[i].slots = new_arena + vm->frames[i].slot_base;
    }
    if ((uintptr_t)new_arena != old_addr) {
        ptrdiff_t diff = (uintptr_t)new_arena - old_addr;
        for (ObjUpvalue* up = vm->open_upvalues; up != NULL; up = up->next) {
            if (!up->is_closed && up->location != NULL) {
                up->location = (Value*)((uintptr_t)up->location + diff);
            }
        }
    }
}

static void ensure_frames(VM* vm) {
    if (vm->frame_count < vm->frame_cap) return;
    int new_cap = vm->frame_cap ? vm->frame_cap * 2 : VM_FRAME_INIT;
    CallFrame* frames = (CallFrame*)mem_realloc(&vm->mem, vm->frames, sizeof(CallFrame) * (size_t)new_cap);
    vm->frames = frames;
    vm->frame_cap = new_cap;
}

static void ensure_handlers(VM* vm) {
    if (vm->handler_count < vm->handler_cap) return;
    int new_cap = vm->handler_cap ? vm->handler_cap * 2 : VM_HANDLER_INIT;
    ErrorHandler* handlers = (ErrorHandler*)mem_realloc(&vm->mem, vm->handlers, sizeof(ErrorHandler) * (size_t)new_cap);
    vm->handlers = handlers;
    vm->handler_cap = new_cap;
}

// The call depth and the frame arena are bounded, so unbounded recursion
// is a catchable runtime error instead of an out-of-memory abort.
static void check_frame_budget(VM* vm, FunctionProto* proto, int line) {
    if (vm->frame_count >= VM_MAX_FRAMES ||
        vm->arena_top + (size_t)proto->stack_size > VM_FRAME_ARENA_MAX) {
        vm_runtime_error(vm, line, "stack overflow: maximum call depth exceeded");
    }
}

// True when the number of given parameters fits the prototype (defaults
// fill the tail, "...rest" takes any surplus).
static bool arity_ok(FunctionProto* proto, int given) {
    if (given < proto->required_arity) return false;
    if (!proto->variadic && given > proto->arity) return false;
    return true;
}

static void vm_enter_kw(VM* vm, ObjClosure* closure, Value* args, int argc, int line,
                        int stack_base, int param_base, int kw_count, Value* kw_pairs) {
    FunctionProto* proto = closure->proto;
    check_frame_budget(vm, proto, line);

    // argc counts self (param_base == 1 for methods) plus the positional
    // parameters; kw_pairs holds kw_count (name, value) pairs after them
    int given = argc - param_base;
    if (given < 0) given = 0;
    int named_given = given < proto->arity ? given : proto->arity;

    // match the keyword arguments against the parameter names
    bool filled[256] = {0};
    if (proto->arity > 256) {
        vm_runtime_error(vm, line, "function '%s' has too many parameters", proto->name);
    }
    for (int i = 0; i < named_given; i++) filled[i] = true;
    Value unknown_names[256];
    Value unknown_values[256];
    int unknown_count = 0;
    int filled_count = named_given;
    for (int k = 0; k < kw_count; k++) {
        Value name_value = kw_pairs[k * 2];
        Value kw_value = kw_pairs[k * 2 + 1];
        const char* kw_name = "";
        int kw_len = 0;
        if (name_value.type == VAL_STRING) {
            kw_name = ((ObjString*)name_value.as.obj)->chars;
            kw_len = (int)((ObjString*)name_value.as.obj)->len;
        }
        int at = -1;
        if (proto->param_names) {
            for (int i = 0; i < proto->arity; i++) {
                if (proto->param_names[i] &&
                    (int)strlen(proto->param_names[i]) == kw_len &&
                    memcmp(proto->param_names[i], kw_name, (size_t)kw_len) == 0) {
                    at = i;
                    break;
                }
            }
        }
        if (at >= 0) {
            if (filled[at]) {
                vm_runtime_error(vm, line, "function '%s' got multiple values for argument '%s'",
                                 proto->name, kw_name);
            }
            filled[at] = true;
            filled_count++;
        } else {
            if (unknown_count < 256) {
                unknown_names[unknown_count] = name_value;
                unknown_values[unknown_count] = kw_value;
            }
            unknown_count++;
        }
    }
    if (unknown_count > 0 && !proto->has_kwargs) {
        ObjString* bad = unknown_names[0].type == VAL_STRING
                             ? (ObjString*)unknown_names[0].as.obj : NULL;
        vm_runtime_error(vm, line, "function '%s' got an unexpected keyword argument '%s'",
                         proto->name, bad ? bad->chars : "?");
    }
    if (!proto->variadic && given > proto->arity) {
        vm_runtime_error(vm, line, "function '%s' expects %d argument(s), got %d",
                         proto->name, proto->arity, given);
    }
    if (filled_count < proto->required_arity) {
        if (proto->required_arity < proto->arity) {
            vm_runtime_error(vm, line, "function '%s' expects %d-%d argument(s), got %d",
                             proto->name, proto->required_arity, proto->arity, filled_count);
        } else {
            vm_runtime_error(vm, line, "function '%s' expects at least %d argument(s), got %d",
                             proto->name, proto->required_arity, filled_count);
        }
    }
    if (param_base + proto->arity + (proto->variadic ? 1 : 0) + (proto->has_kwargs ? 1 : 0) > proto->stack_size) {
        vm_runtime_error(vm, line,
            "function '%s' arity %d exceeds stack_size %d",
            proto->name, proto->arity, proto->stack_size);
    }

    ensure_frames(vm);
    ensure_frame_arena(vm, (size_t)proto->stack_size);

    // the local slots are taken from the frame arena. They are not cleared:
    // the compiler always writes a slot before it reads it, so the old values
    // of the frame are never visible (missing parameters are written below).
    Value* slots = &vm->frame_arena[vm->arena_top];
    vm->arena_top += (size_t)proto->stack_size;
    for (int i = 0; i < param_base + named_given; i++) slots[i] = args[i];
    // parameters the caller omitted take their default values; a required
    // parameter can also be left as a hole by keyword filling (f(b=1))
    for (int i = 0; i < proto->arity; i++) {
        if (filled[i]) continue;
        if (i < proto->required_arity) {
            vm_runtime_error(vm, line, "function '%s' is missing the required argument '%s'",
                             proto->name,
                             proto->param_names && proto->param_names[i] ? proto->param_names[i] : "?");
        }
        slots[param_base + i] = proto->defaults[i - proto->required_arity];
    }
    // keyword arguments fill their named slots (after the defaults above so a
    // filled-after-default slot keeps the given value)
    {
        int filled_pos = named_given;
        (void)filled_pos;
        for (int k = 0; k < kw_count; k++) {
            Value name_value = kw_pairs[k * 2];
            if (name_value.type != VAL_STRING) continue;
            ObjString* name_str = (ObjString*)name_value.as.obj;
            if (!proto->param_names) continue;
            for (int i = 0; i < proto->arity; i++) {
                if (proto->param_names[i] &&
                    (int)strlen(proto->param_names[i]) == (int)name_str->len &&
                    memcmp(proto->param_names[i], name_str->chars, name_str->len) == 0) {
                    slots[param_base + i] = kw_pairs[k * 2 + 1];
                    break;
                }
            }
        }
    }
    if (proto->variadic) {
        ObjList* rest = list_new(vm);
        for (int i = proto->arity; i < given; i++) {
            list_push(vm, rest, args[param_base + i]);
        }
        slots[param_base + proto->arity] = value_obj(&rest->obj);
    }
    if (proto->has_kwargs) {
        ObjDict* kwargs = dict_new(vm);
        int stored = unknown_count < 256 ? unknown_count : 256;
        for (int i = 0; i < stored; i++) {
            dict_set(vm, kwargs, unknown_names[i], unknown_values[i]);
        }
        slots[param_base + proto->arity + (proto->variadic ? 1 : 0)] = value_obj(&kwargs->obj);
    }

    CallFrame* frame = &vm->frames[vm->frame_count++];
    frame->closure = closure;
    frame->ip = proto->code;
    frame->slots = slots;
    frame->slot_base = (size_t)(slots - vm->frame_arena);
    frame->stack_base = stack_base;
    frame->line = 0;
    frame->discards_result = false;
    frame->handler_base = vm->handler_count;
    frame->is_generator = proto->is_generator;
    frame->gen_items = proto->is_generator ? list_new(vm) : NULL;
}

static void vm_enter(VM* vm, ObjClosure* closure, Value* args, int argc, int line,
                     int stack_base, int param_base) {
    vm_enter_kw(vm, closure, args, argc, line, stack_base, param_base, 0, NULL);
}

// ------------------------------------------------------------------
// script operator overloads and method protocols
// ------------------------------------------------------------------

// The script method called "name" on a script instance, or NULL.
static ObjClosure* find_script_method(VM* vm, Value self, const char* name) {
    if (self.type != VAL_OBJECT) return NULL;
    ObjInstance* instance = (ObjInstance*)self.as.obj;
    int index = vm_find_method(vm, instance->klass, name);
    return index >= 0 ? instance->klass->methods[index] : NULL;
}

// Enters an operator/protocol method frame in the main loop (no nested
// execution): the method's result lands at *spp, exactly where the operator
// result belongs, and the caller resumes at the next instruction. The
// operands must already be popped, so *spp is the result slot. Returns false
// when the value has no such method.
static bool enter_operator_method(VM* vm, CallFrame** framep, Instr** ipp, int* spp,
                                  Value* stack, const char* name, Value self,
                                  bool has_other, Value other, int line) {
    ObjClosure* method = find_script_method(vm, self, name);
    if (!method) return false;
    int base = *spp;
    stack[base] = self;
    int argc = 1;
    if (has_other) {
        stack[base + 1] = other;
        argc = 2;
    }
    (*framep)->ip = *ipp;
    vm_enter(vm, method, &stack[base], argc, line, base, 1);
    *framep = &vm->frames[vm->frame_count - 1];
    *ipp = (*framep)->ip;
    return true;
}

// Like enter_operator_method but with two extra arguments (index setters).
static bool enter_operator_method2(VM* vm, CallFrame** framep, Instr** ipp, int* spp,
                                   Value* stack, const char* name, Value self,
                                   Value other1, Value other2, int line) {
    ObjClosure* method = find_script_method(vm, self, name);
    if (!method) return false;
    int base = *spp;
    stack[base] = self;
    stack[base + 1] = other1;
    stack[base + 2] = other2;
    (*framep)->ip = *ipp;
    vm_enter(vm, method, &stack[base], 3, line, base, 1);
    *framep = &vm->frames[vm->frame_count - 1];
    *ipp = (*framep)->ip;
    return true;
}

// Calls a script closure synchronously with an explicit self value.
static bool call_closure_with_self(VM* vm, ObjClosure* method, Value self,
                                   int argc, Value* args, Value* out) {
    FunctionProto* proto = method->proto;
    if (vm->frame_count >= VM_MAX_FRAMES ||
        vm->arena_top + (size_t)proto->stack_size > VM_FRAME_ARENA_MAX) return false;
    int base = vm->stack_top;
    if (base + argc + 2 > (int)VM_STACK_MAX) return false;
    vm->stack[vm->stack_top++] = value_obj(&method->obj);
    vm->stack[vm->stack_top++] = self;
    for (int i = 0; i < argc; i++) vm->stack[vm->stack_top++] = args[i];
    vm_enter(vm, method, &vm->stack[base + 1], argc + 1, 0, base, 1);
    int stop = vm->frame_count - 1;
    vm_execute(vm, stop);
    if (out) *out = vm->stack[base];
    vm->stack_top = base;
    return !vm->has_error;
}

bool vm_call_method(VM* vm, Value self, const char* name, int argc, Value* args, Value* out) {
    ObjClosure* method = find_script_method(vm, self, name);
    if (!method) return false;
    return call_closure_with_self(vm, method, self, argc, args, out);
}

bool vm_has_method(VM* vm, Value self, const char* name) {
    return find_script_method(vm, self, name) != NULL;
}

// ------------------------------------------------------------------
// index helpers
// ------------------------------------------------------------------

static int64_t require_index(VM* vm, Value index, int line) {
    if (index.type != VAL_INT) {
        vm_runtime_error(vm, line, "index must be an integer");
    }
    return index.as.integer;
}

static Value get_index(VM* vm, Value container, Value index, int line) {
    if (container.type == VAL_DICT) {
        ObjDict* dict = (ObjDict*)container.as.obj;
        Value value;
        if (!dict_get(dict, index, &value)) {
            vm_runtime_error(vm, line, "key not found in the dictionary");
        }
        return value;
    }

    int64_t position = require_index(vm, index, line);

    if (container.type == VAL_STRING) {
        ObjString* str = (ObjString*)container.as.obj;
        if (position < 0) position += (int64_t)str->len;
        if (position < 0 || position >= (int64_t)str->len) {
            vm_runtime_error(vm, line, "string index out of range");
        }
        ObjString* part = string_new(vm, str->chars + position, 1);
        return value_obj(&part->obj);
    }

    if (container.type == VAL_LIST) {
        ObjList* list = (ObjList*)container.as.obj;
        if (position < 0) position += (int64_t)list->count;
        if (position < 0 || position >= (int64_t)list->count) {
            vm_runtime_error(vm, line, "list index out of range");
        }
        return list->items[position];
    }

    if (container.type == VAL_BYTES) {
        ObjBytes* bytes = (ObjBytes*)container.as.obj;
        if (position < 0) position += (int64_t)bytes->len;
        if (position < 0 || position >= (int64_t)bytes->len) {
            vm_runtime_error(vm, line, "bytes index out of range");
        }
        return value_int(bytes->data[position]);
    }

    vm_runtime_error(vm, line, "value is not indexable");
    return value_nil();
}

// value[start:end:step] with nil parts omitted; negative indexes count
// from the end and out-of-range parts are clamped, like in Python
static Value get_slice(VM* vm, Value target, Value startv, Value endv, Value stepv, int line) {
    int64_t length;
    if (target.type == VAL_LIST) {
        length = (int64_t)((ObjList*)target.as.obj)->count;
    } else if (target.type == VAL_STRING) {
        length = (int64_t)((ObjString*)target.as.obj)->len;
    } else if (target.type == VAL_BYTES) {
        length = (int64_t)((ObjBytes*)target.as.obj)->len;
    } else {
        vm_runtime_error(vm, line, "type '%s' is not sliceable", value_type_name(target.type));
        return value_nil();
    }

    int64_t step = 1;
    if (stepv.type == VAL_INT) step = stepv.as.integer;
    else if (stepv.type != VAL_NIL) vm_runtime_error(vm, line, "slice step must be an integer");
    if (step == 0) vm_runtime_error(vm, line, "slice step cannot be zero");

    int64_t lower = step > 0 ? 0 : -1;
    int64_t upper = step > 0 ? length : length - 1;

    int64_t start = step > 0 ? lower : upper;
    int64_t end = step > 0 ? upper : lower;

    if (startv.type == VAL_INT) {
        start = startv.as.integer;
        if (start < 0) start += length;
        if (start < lower) start = lower;
        if (start > upper) start = upper;
    } else if (startv.type != VAL_NIL) {
        vm_runtime_error(vm, line, "slice start must be an integer");
    }

    if (endv.type == VAL_INT) {
        end = endv.as.integer;
        if (end < 0) end += length;
        if (end < lower) end = lower;
        if (end > upper) end = upper;
    } else if (endv.type != VAL_NIL) {
        vm_runtime_error(vm, line, "slice end must be an integer");
    }

    if (target.type == VAL_LIST) {
        ObjList* source = (ObjList*)target.as.obj;
        ObjList* result = list_new(vm);
        if (step > 0) {
            for (int64_t i = start; i < end; i += step) list_push(vm, result, source->items[i]);
        } else {
            for (int64_t i = start; i > end; i += step) list_push(vm, result, source->items[i]);
        }
        return value_obj(&result->obj);
    }

    if (target.type == VAL_BYTES) {
        ObjBytes* source = (ObjBytes*)target.as.obj;
        uint32_t count = 0;
        if (step > 0) { for (int64_t i = start; i < end; i += step) count++; }
        else { for (int64_t i = start; i > end; i += step) count++; }
        ObjBytes* result = bytes_new(vm, NULL, count);
        uint32_t at = 0;
        if (step > 0) { for (int64_t i = start; i < end; i += step) result->data[at++] = source->data[i]; }
        else { for (int64_t i = start; i > end; i += step) result->data[at++] = source->data[i]; }
        return value_obj(&result->obj);
    }

    ObjString* source = (ObjString*)target.as.obj;
    size_t capacity = (size_t)length + 1;
    char* buffer = (char*)mem_alloc(&vm->mem, capacity);
    size_t used = 0;
    if (step > 0) {
        for (int64_t i = start; i < end; i += step) buffer[used++] = source->chars[i];
    } else {
        for (int64_t i = start; i > end; i += step) buffer[used++] = source->chars[i];
    }
    ObjString* result = string_new(vm, buffer, used);
    mem_free(&vm->mem, buffer);
    return value_obj(&result->obj);
}

static void set_index(VM* vm, Value container, Value index, Value value, int line) {
    if (container.type == VAL_DICT) {
        ObjDict* dict = (ObjDict*)container.as.obj;
        dict_set(vm, dict, index, value);
        return;
    }

    int64_t position = require_index(vm, index, line);

    if (container.type == VAL_LIST) {
        ObjList* list = (ObjList*)container.as.obj;
        if (position < 0) position += (int64_t)list->count;
        if (position < 0 || position >= (int64_t)list->count) {
            vm_runtime_error(vm, line, "list index out of range");
        }
        list->items[position] = value;
        return;
    }

    if (container.type == VAL_BYTES) {
        ObjBytes* bytes = (ObjBytes*)container.as.obj;
        if (position < 0) position += (int64_t)bytes->len;
        if (position < 0 || position >= (int64_t)bytes->len) {
            vm_runtime_error(vm, line, "bytes index out of range");
        }
        if (value.type != VAL_INT) {
            vm_runtime_error(vm, line, "bytes items must be integers");
        }
        bytes->data[position] = (unsigned char)value.as.integer;
        return;
    }

    if (container.type == VAL_STRING) {
        vm_runtime_error(vm, line, "strings are immutable");
    }

    vm_runtime_error(vm, line, "value does not support item assignment");
}

// ------------------------------------------------------------------
// arithmetic helpers
// ------------------------------------------------------------------

static double to_double(Value value) {
    return value.type == VAL_INT ? (double)value.as.integer : value.as.number;
}

// C++ like promotion: float + double -> double, int + float -> float
static ValueType promote(ValueType a, ValueType b) {
    if (a == VAL_FLOAT || b == VAL_FLOAT) return VAL_FLOAT;
    if (a == VAL_FLOAT32 || b == VAL_FLOAT32) return VAL_FLOAT32;
    return VAL_INT;
}

static Value make_number(ValueType type, double value) {
    return type == VAL_FLOAT32 ? value_float32(value) : value_float(value);
}

// a struct is copied on assignment, a class keeps the reference
static Value copy_if_struct(VM* vm, Value value) {
    if (value.type == VAL_OBJECT) {
        ObjInstance* instance = (ObjInstance*)value.as.obj;
        if (instance->klass->is_struct) {
            return value_obj(&instance_copy(vm, instance)->obj);
        }
    }
    return value;
}

static void cast_error(VM* vm, int line, ValueType target, Value value) {
    vm_runtime_error(vm, line, "expected '%s', got '%s'", value_type_name(target),
                     value_type_name(value.type));
}

static Value string_repeat(VM* vm, ObjString* str, int64_t times, int line) {
    if (times < 0) vm_runtime_error(vm, line, "negative repeat count");
    size_t length = (size_t)str->len * (size_t)times;
    char* buffer = (char*)xmalloc(length + 1);
    for (int64_t i = 0; i < times; i++) {
        memcpy(buffer + (size_t)i * str->len, str->chars, str->len);
    }
    ObjString* result = string_new(vm, buffer, length);
    free(buffer);
    return value_obj(&result->obj);
}

// Calls a function of the language from the outside of the virtual machine.
bool vm_call_value(VM* vm, Value callee, int argc, Value* args, Value* out) {
    if (callee.type == VAL_NATIVE) {
        Value result = callee.as.native->fn(vm, argc, args, callee.as.native->user);
        if (out) *out = result;
        return true;
    }
    if (callee.type != VAL_CLOSURE) return false;

    ObjClosure* closure = (ObjClosure*)callee.as.obj;
    FunctionProto* proto = closure->proto;
    if (!arity_ok(proto, argc)) return false;
    // from the host there may be no error jump buffer to recover into:
    // report a refused call instead of raising
    if (vm->frame_count >= VM_MAX_FRAMES ||
        vm->arena_top + (size_t)proto->stack_size > VM_FRAME_ARENA_MAX) return false;

    int base = vm->stack_top;
    if (base + argc + 1 > (int)VM_STACK_MAX) return false;
    // Protection: remember the VM state before the call. An uncaught runtime
    // error longjmps out of the frames without unwinding them, so restore
    // the state here; the next host call then starts clean.
    int saved_frames = vm->frame_count;
    int saved_handlers = vm->handler_count;
    size_t saved_arena = vm->arena_top;
    vm->stack[vm->stack_top++] = callee;
    for (int i = 0; i < argc; i++) vm->stack[vm->stack_top++] = args[i];

    vm_enter(vm, closure, &vm->stack[base + 1], argc, 0, base, 0);

    int stop = vm->frame_count - 1;
    bool ok = vm_execute(vm, stop);

    if (!ok) {
        close_upvalues_from(vm, &vm->stack[base]);
        vm->frame_count = saved_frames;
        vm->handler_count = saved_handlers;
        vm->arena_top = saved_arena;
        vm->has_error = false;
    } else if (out) {
        // the result of the call is in the slot of the callee
        *out = vm->stack[base];
    }
    vm->stack_top = base;
    return ok;
}

// ------------------------------------------------------------------
// the interpreter
// ------------------------------------------------------------------

Value vm_run(VM* vm) {
    FunctionProto* entry = vm->program->protos[vm->program->entry_proto];
    ObjClosure* closure = closure_new(vm, entry);
    vm_enter(vm, closure, NULL, 0, 0, 0, 0);
    vm_execute(vm, 0);
    return value_nil();
}

static bool vm_execute(VM* vm, int stop_frame) {

CallFrame* frame = &vm->frames[vm->frame_count - 1];
    Instr* ip = frame->ip;
    Value* stack = vm->stack; // hot values are kept in local variables
    int sp = vm->stack_top;

    Instr instr;

    static const void* dispatch_table[] = {
        &&op_FORMAT,
        &&op_IMPORT,
        &&op_TRY,
        &&op_TRY_END,
        &&op_CLASS,
        &&op_GET_FIELD,
        &&op_SET_FIELD,
        &&op_CAST,
        &&op_CONST,
        &&op_NIL,
        &&op_TRUE,
        &&op_FALSE,
        &&op_POP,
        &&op_DUP,
        &&op_GET_LOCAL,
        &&op_GET_LOCAL_CONST,
        &&op_GET_GLOBAL_CONST,
        &&op_GET_LOCAL_ADD,
        &&op_ADD_CONST,
        &&op_SET_LOCAL,
        &&op_GET_GLOBAL,
        &&op_SET_GLOBAL,
        &&op_GET_UPVAL,
        &&op_SET_UPVAL,
        &&op_NATIVE,
        &&op_ADD,
        &&op_SUB,
        &&op_MUL,
        &&op_DIV,
        &&op_MOD,
        &&op_POW,
        &&op_NEG,
        &&op_NOT,
        &&op_IN,
        &&op_EQ,
        &&op_NE,
        &&op_LT,
        &&op_LE,
        &&op_GT,
        &&op_GE,
        &&op_BITAND,
        &&op_BITOR,
        &&op_BITXOR,
        &&op_SHL,
        &&op_SHR,
        &&op_JMP,
        &&op_JMP_IF_FALSE,
        &&op_JMP_IF_TRUE,
        &&op_CALL,
        &&op_METHOD,
        &&op_METHOD_NAME,
        &&op_ITER_INIT,
        &&op_ITER_NEXT,
        &&op_RETURN,
        &&op_CLOSURE,
        &&op_CLOSE_UPVAL,
        &&op_LIST,
        &&op_DICT,
        &&op_GET_INDEX,
        &&op_GET_INDEX_KEEP,
        &&op_SET_INDEX,
        &&op_LEN,
        &&op_NO_EX_BEGIN,
        &&op_NO_EX_END,
        &&op_NO_E,
        &&op_THROW,
        &&op_SLICE,
        &&op_JMP_IF_NOT_NIL,
        &&op_SUPER_METHOD,
        &&op_JMP_IF_NIL,
        &&op_YIELD,
        &&op_CALL_KW,
        &&op_default,
    };

#define DISPATCH() do { \
        instr = *ip++; \
        if (instr.line != frame->line) frame->line = instr.line; \
        if (instr.op >= OP_COUNT) goto op_default; \
        goto *dispatch_table[instr.op]; \
    } while (0)

    jmp_buf jump;
    jmp_buf* saved_jump = vm->error_jump;
    vm->error_jump = &jump;

    int error_state = setjmp(jump);
    if (error_state != 0) {
        if (error_state == 2) {
            // an uncaught error, the host handler was called
            vm->error_jump = saved_jump;
            return false;
        }
        // the error was caught by a try block, continue at the handler
        frame = &vm->frames[vm->frame_count - 1];
        ip = vm->error_ip;
        sp = vm->stack_top;
    }

    DISPATCH();
            op_FORMAT: {
                Value value = stack[sp - 1];
                const char* spec = "";
                int spec_length = 0;
                if (instr.c >= 0) {
                    ObjString* text = (ObjString*)frame->closure->proto->constants[instr.c].as.obj;
                    spec = text->chars;
                    spec_length = text->len;
                }
                ObjString* result = sps_format_value(vm, value, spec, spec_length);
                stack[sp - 1] = value_obj(&result->obj);
                DISPATCH();
            }

            op_IMPORT: {
                // run the top level code of a module (only once per module)
                FunctionProto* proto = vm->program->protos[instr.c];
                if (proto->initialized) {
                    DISPATCH();
                }
                proto->initialized = true;
                ObjClosure* module = closure_new(vm, proto);
                frame->ip = ip; // remember the return address
                vm_enter(vm, module, NULL, 0, instr.line, sp, 0);
                vm->frames[vm->frame_count - 1].discards_result = true;
                frame = &vm->frames[vm->frame_count - 1];
                ip = frame->ip;
                DISPATCH();
            }

            op_TRY: {
                ensure_handlers(vm);
                ErrorHandler* handler = &vm->handlers[vm->handler_count++];
                handler->handler_offset = instr.c;
                handler->frame_count = vm->frame_count;
                handler->stack_top = sp;
                handler->arena_top = vm->arena_top;
                DISPATCH();
            }

            op_TRY_END:
                if (vm->handler_count > 0) vm->handler_count--;
                DISPATCH();

            op_THROW: {
                // the catch value is a string, like for runtime errors
                Value thrown = stack[--sp];
                ObjString* message = string_from_value(vm, thrown);
                vm_runtime_error(vm, instr.line, "%s", message->chars);
                DISPATCH();
            }

            op_CLASS: {
                ClassProto* proto = vm->program->classes[instr.c];
                ObjClass* klass = class_new(vm, proto->name, proto->is_struct);

                klass->field_count = proto->field_count;
                klass->field_names = (char**)xmalloc(sizeof(char*) * (proto->field_count + 1));
                for (uint32_t i = 0; i < proto->field_count; i++) {
                    klass->field_names[i] = strdup(proto->field_names[i]);
                }

                klass->method_count = proto->method_count;
                klass->method_names = (char**)xmalloc(sizeof(char*) * (proto->method_count + 1));
                klass->methods = (ObjClosure**)xmalloc(sizeof(ObjClosure*) * (proto->method_count + 1));
                klass->method_static = (bool*)xmalloc(sizeof(bool) * (proto->method_count + 1));
                for (uint32_t i = 0; i < proto->method_count; i++) {
                    klass->method_static[i] = proto->method_static && proto->method_static[i];
                }
                for (uint32_t i = 0; i < proto->method_count; i++) {
                    klass->method_names[i] = strdup(proto->method_names[i]);
                    FunctionProto* method_proto = vm->program->protos[proto->method_protos[i]];
                    ObjClosure* method = closure_new(vm, method_proto);
                    for (int j = 0; j < method_proto->upvalue_count; j++) {
                        UpvalueDesc* desc = &method_proto->upvalues[j];
                        if (desc->is_local) {
                            method->upvalues[j] = capture_upvalue(vm, frame->slots + desc->index);
                        } else {
                            method->upvalues[j] = frame->closure->upvalues[desc->index];
                        }
                    }
                    klass->methods[i] = method;
                }

                klass->prop_count = proto->prop_count;
                if (proto->prop_count > 0) {
                    klass->prop_names = (char**)xmalloc(sizeof(char*) * (proto->prop_count + 1));
                    klass->prop_getters = (ObjClosure**)xmalloc(sizeof(ObjClosure*) * (proto->prop_count + 1));
                    klass->prop_setters = (ObjClosure**)xmalloc(sizeof(ObjClosure*) * (proto->prop_count + 1));
                    for (uint32_t i = 0; i < proto->prop_count; i++) {
                        klass->prop_names[i] = strdup(proto->prop_names[i]);
                        klass->prop_getters[i] = NULL;
                        klass->prop_setters[i] = NULL;
                        int* slots[2] = { &proto->prop_getters[i], &proto->prop_setters[i] };
                        ObjClosure** targets[2] = { &klass->prop_getters[i], &klass->prop_setters[i] };
                        for (int side = 0; side < 2; side++) {
                            if (*slots[side] < 0) continue;
                            FunctionProto* accessor_proto = vm->program->protos[*slots[side]];
                            ObjClosure* accessor = closure_new(vm, accessor_proto);
                            for (int j = 0; j < accessor_proto->upvalue_count; j++) {
                                UpvalueDesc* desc = &accessor_proto->upvalues[j];
                                if (desc->is_local) {
                                    accessor->upvalues[j] = capture_upvalue(vm, frame->slots + desc->index);
                                } else {
                                    accessor->upvalues[j] = frame->closure->upvalues[desc->index];
                                }
                            }
                            *targets[side] = accessor;
                        }
                    }
                }

                if (proto->init_proto >= 0) {
                    FunctionProto* init_proto = vm->program->protos[proto->init_proto];
                    ObjClosure* init = closure_new(vm, init_proto);
                    for (int j = 0; j < init_proto->upvalue_count; j++) {
                        UpvalueDesc* desc = &init_proto->upvalues[j];
                        if (desc->is_local) {
                            init->upvalues[j] = capture_upvalue(vm, frame->slots + desc->index);
                        } else {
                            init->upvalues[j] = frame->closure->upvalues[desc->index];
                        }
                    }
                    klass->init = init;
                }

                stack[sp++] = value_obj(&klass->obj);
                DISPATCH();
            }

            op_GET_FIELD: {
                Value object = stack[sp - 1];
                ObjString* name = (ObjString*)frame->closure->proto->constants[instr.c].as.obj;
                if (object.type == VAL_USERDATA) {
                    // a property of a class of the host
                    ObjUserdata* host = (ObjUserdata*)object.as.obj;
                    int index = host_class_find_property(host->klass, name->chars);
                    if (index < 0) {
                        vm_runtime_error(vm, instr.line, "class '%s' has no property '%s'",
                                         host->klass->name, name->chars);
                    }
                    HostProperty* property = &host->klass->properties[index];
                    if (!property->getter) {
                        vm_runtime_error(vm, instr.line, "property '%s' is read only", name->chars);
                    }
                    stack[sp - 1] = property->getter(vm, 1, &object, property->user);
                    DISPATCH();
                }
                if (object.type == VAL_DICT) {
                    // d.name reads the entry with the string key "name"
                    Value key = value_obj(&name->obj);
                    Value found;
                    if (!dict_get((ObjDict*)object.as.obj, key, &found)) {
                        vm_runtime_error(vm, instr.line, "dict has no key '%s'", name->chars);
                    }
                    stack[sp - 1] = found;
                    DISPATCH();
                }
                if (object.type == VAL_NATIVE) {
                    // a member of a builtin namespace, e.g. random.range
                    NativeEntry* member = native_namespace_member(vm, object, name->chars);
                    if (!member) {
                        vm_runtime_error(vm, instr.line, "value has no field '%s'", name->chars);
                    }
                    stack[sp - 1] = native_value(member);
                    DISPATCH();
                }
                if (object.type != VAL_OBJECT) {
                    vm_runtime_error(vm, instr.line, "value has no field '%s'", name->chars);
                }
                ObjInstance* instance = (ObjInstance*)object.as.obj;
                {
                    int pindex = instance->klass->prop_getters || instance->klass->prop_setters ||
                                 instance->klass->prop_count > 0
                                     ? class_find_property(instance->klass, name->chars) : -1;
                    if (pindex >= 0) {
                        ObjClosure* getter = instance->klass->prop_getters[pindex];
                        if (!getter) {
                            vm_runtime_error(vm, instr.line, "property '%s' is write-only", name->chars);
                        }
                        frame->ip = ip;
                        vm_enter(vm, getter, &stack[sp - 1], 1, instr.line, sp - 1, 1);
                        frame = &vm->frames[vm->frame_count - 1];
                        ip = frame->ip;
                        DISPATCH();
                    }
                }
                int index = class_find_field(instance->klass, name->chars);
                if (index < 0) {
                    vm_runtime_error(vm, instr.line, "class '%s' has no field '%s'",
                                     instance->klass->name, name->chars);
                }
                stack[sp - 1] = instance->fields[index];
                DISPATCH();
            }

            op_SET_FIELD: {
                Value value = stack[sp - 1];
                Value object = stack[sp - 2];
                ObjString* name = (ObjString*)frame->closure->proto->constants[instr.c].as.obj;
                if (object.type == VAL_USERDATA) {
                    // a property of a class of the host
                    ObjUserdata* host = (ObjUserdata*)object.as.obj;
                    int index = host_class_find_property(host->klass, name->chars);
                    if (index < 0) {
                        vm_runtime_error(vm, instr.line, "class '%s' has no property '%s'",
                                         host->klass->name, name->chars);
                    }
                    HostProperty* property = &host->klass->properties[index];
                    if (!property->setter) {
                        vm_runtime_error(vm, instr.line, "property '%s' is read only", name->chars);
                    }
                    Value arguments[2];
                    arguments[0] = object;
                    arguments[1] = value;
                    property->setter(vm, 2, arguments, property->user);
                    sp--; // the value stays on the stack
                    DISPATCH();
                }
                if (object.type == VAL_DICT) {
                    // d.name = value writes the entry with the key "name"
                    Value key = value_obj(&name->obj);
                    dict_set(vm, (ObjDict*)object.as.obj, key, value);
                    sp--; // drop the object, keep the value
                    DISPATCH();
                }
                if (object.type != VAL_OBJECT) {
                    vm_runtime_error(vm, instr.line, "value has no field '%s'", name->chars);
                }
                ObjInstance* instance = (ObjInstance*)object.as.obj;
                {
                    int pindex = class_find_property(instance->klass, name->chars);
                    if (pindex >= 0) {
                        ObjClosure* setter = instance->klass->prop_setters[pindex];
                        if (!setter) {
                            vm_runtime_error(vm, instr.line, "property '%s' is read-only", name->chars);
                        }
                        vm->stack_top = sp;
                        frame->ip = ip;
                        Value out;
                        bool ok = call_closure_with_self(vm, setter, object, 1, &value, &out);
                        frame = &vm->frames[vm->frame_count - 1];
                        ip = frame->ip;
                        sp = vm->stack_top;
                        if (!ok) vm_runtime_error(vm, instr.line, "the setter of property '%s' failed", name->chars);
                        sp--; // drop the object, keep the value
                        DISPATCH();
                    }
                }
                int index = class_find_field(instance->klass, name->chars);
                if (index < 0) {
                    vm_runtime_error(vm, instr.line, "class '%s' has no field '%s'",
                                     instance->klass->name, name->chars);
                }
                instance->fields[index] = value;
                sp--; // drop the object, keep the value
                DISPATCH();
            }

            op_CAST: {
                Value value = stack[sp - 1];
                ValueType target = (ValueType)instr.c;
                switch (target) {
                    case VAL_INT:
                        if (value.type != VAL_INT) cast_error(vm, instr.line, target, value);
                        break;
                    case VAL_FLOAT:
                        if (value.type == VAL_INT) value = value_float((double)value.as.integer);
                        else if (value.type == VAL_FLOAT32) value = value_float(value.as.number);
                        else if (value.type != VAL_FLOAT) cast_error(vm, instr.line, target, value);
                        break;
                    case VAL_FLOAT32:
                        if (value.type == VAL_INT) value = value_float32((double)value.as.integer);
                        else if (value.type == VAL_FLOAT) value = value_float32(value.as.number);
                        else if (value.type != VAL_FLOAT32) cast_error(vm, instr.line, target, value);
                        break;
                    case VAL_STRING:
                        if (value.type != VAL_STRING) cast_error(vm, instr.line, target, value);
                        break;
                    case VAL_BOOL:
                        if (value.type != VAL_BOOL) cast_error(vm, instr.line, target, value);
                        break;
                    case VAL_LIST:
                        if (value.type != VAL_LIST) cast_error(vm, instr.line, target, value);
                        break;
                    case VAL_DICT:
                        if (value.type != VAL_DICT) cast_error(vm, instr.line, target, value);
                        break;
                    case VAL_SET:
                        if (value.type != VAL_SET) cast_error(vm, instr.line, target, value);
                        break;
                    case VAL_BYTES:
                        if (value.type != VAL_BYTES) cast_error(vm, instr.line, target, value);
                        break;
                    default:
                        break;
                }
                stack[sp - 1] = value;
                DISPATCH();
            }

            op_CONST:
                if (sp >= (int)VM_STACK_MAX - 1)
                    vm_runtime_error(vm, instr.line, "stack overflow");
                stack[sp++] = frame->closure->proto->constants[instr.c];
                DISPATCH();

            op_NIL:
                stack[sp++] = value_nil();
                DISPATCH();

            op_TRUE:
                stack[sp++] = value_bool(true);
                DISPATCH();

            op_FALSE:
                stack[sp++] = value_bool(false);
                DISPATCH();

            op_POP:
                sp--;
                DISPATCH();

            op_DUP:
                if (sp >= (int)VM_STACK_MAX - 1)
                    vm_runtime_error(vm, instr.line, "stack overflow");
                stack[sp] = stack[sp - 1];
                sp++;
                DISPATCH();

            op_GET_LOCAL:
                if (sp >= (int)VM_STACK_MAX - 1)
                    vm_runtime_error(vm, instr.line, "stack overflow");
                stack[sp++] = frame->slots[instr.c];
                DISPATCH();

            op_GET_LOCAL_CONST: {
                stack[sp++] = frame->slots[instr.a];
                stack[sp++] = frame->closure->proto->constants[instr.c];
                DISPATCH();
            }

            op_GET_GLOBAL_CONST: {
                stack[sp++] = vm->globals[instr.a];
                stack[sp++] = frame->closure->proto->constants[instr.c];
                DISPATCH();
            }

            op_GET_LOCAL_ADD: {
                Value local = frame->slots[instr.a];
                Value constant = frame->closure->proto->constants[instr.c];
                if (enter_operator_method(vm, &frame, &ip, &sp, stack, "@op+", local, true, constant, instr.line)) {
                    DISPATCH();
                }
                if (local.type == VAL_INT && constant.type == VAL_INT) {
                    stack[sp++] = value_int(local.as.integer + constant.as.integer);
                } else if (value_is_number(local) && value_is_number(constant)) {
                    stack[sp++] = make_number(promote(local.type, constant.type),
                                              to_double(local) + to_double(constant));
                } else if (local.type == VAL_STRING && constant.type == VAL_STRING) {
                    ObjString* result = string_concat(vm, (ObjString*)local.as.obj, (ObjString*)constant.as.obj);
                    stack[sp++] = value_obj(&result->obj);
                } else {
                    vm_runtime_error(vm, instr.line, "unsupported operand types for '+'");
                }
                DISPATCH();
            }

            op_ADD_CONST: {
                Value constant = frame->closure->proto->constants[instr.c];
                Value left = stack[--sp];
                if (enter_operator_method(vm, &frame, &ip, &sp, stack, "@op+", left, true, constant, instr.line)) {
                    DISPATCH();
                }
                if (left.type == VAL_INT && constant.type == VAL_INT) {
                    stack[sp++] = value_int(left.as.integer + constant.as.integer);
                } else if (value_is_number(left) && value_is_number(constant)) {
                    stack[sp++] = make_number(promote(left.type, constant.type),
                                              to_double(left) + to_double(constant));
                } else if (left.type == VAL_STRING && constant.type == VAL_STRING) {
                    ObjString* result = string_concat(vm, (ObjString*)left.as.obj, (ObjString*)constant.as.obj);
                    stack[sp++] = value_obj(&result->obj);
                } else {
                    vm_runtime_error(vm, instr.line, "unsupported operand types for '+'");
                }
                DISPATCH();
            }

            op_SET_LOCAL:
                frame->slots[instr.c] = copy_if_struct(vm, stack[sp - 1]);
                DISPATCH();

            op_GET_GLOBAL:
                if (sp >= (int)VM_STACK_MAX - 1)
                    vm_runtime_error(vm, instr.line, "stack overflow");
                stack[sp++] = vm->globals[instr.c];
                DISPATCH();

            op_SET_GLOBAL:
                vm->globals[instr.c] = copy_if_struct(vm, stack[sp - 1]);
                DISPATCH();

            op_GET_UPVAL: {
                if (sp >= (int)VM_STACK_MAX - 1)
                    vm_runtime_error(vm, instr.line, "stack overflow");
                ObjUpvalue* upvalue = frame->closure->upvalues[instr.c];
                stack[sp++] = upvalue->is_closed ? upvalue->closed : *upvalue->location;
                DISPATCH();
            }

            op_SET_UPVAL: {
                ObjUpvalue* upvalue = frame->closure->upvalues[instr.c];
                Value value = copy_if_struct(vm, stack[sp - 1]);
                if (upvalue->is_closed) upvalue->closed = value;
                else *upvalue->location = value;
                DISPATCH();
            }

            op_NATIVE:
                stack[sp++] = native_value(vm->natives[instr.c].entry);
                DISPATCH();

            op_ADD: {
                Value b = stack[--sp];
                Value a = stack[--sp];
                if (enter_operator_method(vm, &frame, &ip, &sp, stack, "@op+", a, true, b, instr.line)) {
                    DISPATCH();
                }
                if (a.type == VAL_INT && b.type == VAL_INT) {
                    stack[sp++] = value_int(a.as.integer + b.as.integer);
                } else if (value_is_number(a) && value_is_number(b)) {
                    double da = to_double(a);
                    double db = to_double(b);
                    ValueType type = promote(a.type, b.type);
                    double r = da + db;
                    CHECK_BINARY_REMAINDER(da, db, r);
                    stack[sp++] = make_number(type, r);
                } else if (a.type == VAL_STRING && b.type == VAL_STRING) {
                    ObjString* result = string_concat(vm, (ObjString*)a.as.obj, (ObjString*)b.as.obj);
                    stack[sp++] = value_obj(&result->obj);
                } else if (a.type == VAL_LIST && b.type == VAL_LIST) {
                    ObjList* left = (ObjList*)a.as.obj;
                    ObjList* right = (ObjList*)b.as.obj;
                    ObjList* result = list_new(vm);
                    for (uint32_t i = 0; i < left->count; i++) list_push(vm, result, left->items[i]);
                    for (uint32_t i = 0; i < right->count; i++) list_push(vm, result, right->items[i]);
                    stack[sp++] = value_obj(&result->obj);
                } else if ((a.type == VAL_BYTES || a.type == VAL_STRING) &&
                           (b.type == VAL_BYTES || b.type == VAL_STRING)) {
                    const unsigned char* ad = a.type == VAL_BYTES
                        ? ((ObjBytes*)a.as.obj)->data : (const unsigned char*)((ObjString*)a.as.obj)->chars;
                    uint32_t alen = a.type == VAL_BYTES ? ((ObjBytes*)a.as.obj)->len : ((ObjString*)a.as.obj)->len;
                    const unsigned char* bd = b.type == VAL_BYTES
                        ? ((ObjBytes*)b.as.obj)->data : (const unsigned char*)((ObjString*)b.as.obj)->chars;
                    uint32_t blen = b.type == VAL_BYTES ? ((ObjBytes*)b.as.obj)->len : ((ObjString*)b.as.obj)->len;
                    if (a.type == VAL_STRING && b.type == VAL_STRING) {
                        ObjString* result = string_concat(vm, (ObjString*)a.as.obj, (ObjString*)b.as.obj);
                        stack[sp++] = value_obj(&result->obj);
                    } else {
                        ObjBytes* result = bytes_new(vm, NULL, alen + blen);
                        if (alen) memcpy(result->data, ad, alen);
                        if (blen) memcpy(result->data + alen, bd, blen);
                        stack[sp++] = value_obj(&result->obj);
                    }
                } else {
                    vm_runtime_error(vm, instr.line, "unsupported operand types for '+'");
                }
                DISPATCH();
            }

            op_SUB: {
                Value b = stack[--sp];
                Value a = stack[--sp];
                if (enter_operator_method(vm, &frame, &ip, &sp, stack, "@op-", a, true, b, instr.line)) {
                    DISPATCH();
                }
                if (a.type == VAL_INT && b.type == VAL_INT) {
                    stack[sp++] = value_int(a.as.integer - b.as.integer);
                } else if (value_is_number(a) && value_is_number(b)) {
                    double da = to_double(a);
                    double db = to_double(b);
                    ValueType type = promote(a.type, b.type);
                    double r = da - db;
                    CHECK_BINARY_REMAINDER(da, db, r);
                    stack[sp++] = make_number(type, r);
                } else if (a.type == VAL_SET && b.type == VAL_SET) {
                    ObjSet* left = (ObjSet*)a.as.obj;
                    ObjSet* right = (ObjSet*)b.as.obj;
                    ObjSet* result = set_new(vm);
                    for (uint32_t i = 0; i < left->dict->capacity; i++) {
                        if (left->dict->entries[i].state != 1) continue;
                        if (!dict_get(right->dict, left->dict->entries[i].key, NULL)) {
                            dict_set(vm, result->dict, left->dict->entries[i].key, value_nil());
                        }
                    }
                    stack[sp++] = value_obj(&result->obj);
                } else {
                    vm_runtime_error(vm, instr.line, "unsupported operand types for '-'");
                }
                DISPATCH();
            }

            op_MUL: {
                Value b = stack[--sp];
                Value a = stack[--sp];
                if (enter_operator_method(vm, &frame, &ip, &sp, stack, "@op*", a, true, b, instr.line)) {
                    DISPATCH();
                }
                if (a.type == VAL_INT && b.type == VAL_INT) {
                    stack[sp++] = value_int(a.as.integer * b.as.integer);
                } else if (value_is_number(a) && value_is_number(b)) {
                    double da = to_double(a);
                    double db = to_double(b);
                    ValueType type = promote(a.type, b.type);
                    double r = da * db;
                    CHECK_BINARY_REMAINDER(da, db, r);
                    stack[sp++] = make_number(type, r);
                } else if (a.type == VAL_STRING && b.type == VAL_INT) {
                    stack[sp++] = string_repeat(vm, (ObjString*)a.as.obj, b.as.integer, instr.line);
                } else if (a.type == VAL_INT && b.type == VAL_STRING) {
                    stack[sp++] = string_repeat(vm, (ObjString*)b.as.obj, a.as.integer, instr.line);
                } else if (a.type == VAL_LIST && b.type == VAL_INT) {
                    ObjList* source = (ObjList*)a.as.obj;
                    ObjList* result = list_new(vm);
                    for (int64_t i = 0; i < b.as.integer; i++) {
                        for (uint32_t j = 0; j < source->count; j++) list_push(vm, result, source->items[j]);
                    }
                    stack[sp++] = value_obj(&result->obj);
                } else {
                    vm_runtime_error(vm, instr.line, "unsupported operand types for '*'");
                }
                DISPATCH();
            }

            op_DIV: {
                Value b = stack[--sp];
                Value a = stack[--sp];
                if (enter_operator_method(vm, &frame, &ip, &sp, stack, "@op/", a, true, b, instr.line)) {
                    DISPATCH();
                }
                if (!value_is_number(a) || !value_is_number(b)) {
                    vm_runtime_error(vm, instr.line, "unsupported operand types for '/'");
                }
                double divisor = to_double(b);
                if (divisor == 0.0) vm_runtime_error(vm, instr.line, "division by zero");
                ValueType type = promote(a.type, b.type);
                if (type == VAL_INT) type = VAL_FLOAT;
                double da = to_double(a);
                double db = divisor;
                double r = da / db;
                CHECK_BINARY_REMAINDER(da, db, r);
                stack[sp++] = make_number(type, r);
                DISPATCH();
            }

            op_POW: {
                Value b = stack[--sp];
                Value a = stack[--sp];
                if (enter_operator_method(vm, &frame, &ip, &sp, stack, "@op**", a, true, b, instr.line)) {
                    DISPATCH();
                }
                if (!value_is_number(a) || !value_is_number(b)) {
                    vm_runtime_error(vm, instr.line, "unsupported operand types for '**'");
                }
                double da = to_double(a);
                double db = to_double(b);
                double r = pow(da, db);
                CHECK_BINARY_REMAINDER(da, db, r);
                stack[sp++] = make_number(VAL_FLOAT, r);
                DISPATCH();
            }

op_MOD: {
                Value b = stack[--sp];
                Value a = stack[--sp];
                if (enter_operator_method(vm, &frame, &ip, &sp, stack, "@op%", a, true, b, instr.line)) {
                    DISPATCH();
                }
                if (a.type != VAL_INT || b.type != VAL_INT) {
                    vm_runtime_error(vm, instr.line, "unsupported operand types for '%'");
                }
                if (b.as.integer == 0) vm_runtime_error(vm, instr.line, "division by zero");
                if (a.as.integer == INT64_MIN && b.as.integer == -1)
                    vm_runtime_error(vm, instr.line, "integer overflow in modulo");
                int64_t remainder = a.as.integer % b.as.integer;
                if (remainder != 0 && ((remainder < 0) != (b.as.integer < 0))) remainder += b.as.integer;
                stack[sp++] = value_int(remainder);
                DISPATCH();
            }

            op_NEG: {
                Value a = stack[sp - 1];
                sp--;
                if (enter_operator_method(vm, &frame, &ip, &sp, stack, "@op-", a, false, value_nil(), instr.line)) {
                    DISPATCH();
                }
                sp++;
                if (a.type == VAL_INT) {
                    if (a.as.integer == INT64_MIN)
                        vm_runtime_error(vm, instr.line, "integer overflow in negation");
                    stack[sp - 1] = value_int(-a.as.integer);
                }
                else if (a.type == VAL_FLOAT) stack[sp - 1] = value_float(-a.as.number);
                else if (a.type == VAL_FLOAT32) stack[sp - 1] = value_float32(-a.as.number);
                else vm_runtime_error(vm, instr.line, "unsupported operand type for unary '-'");
                DISPATCH();
            }

            op_NOT:
                stack[sp - 1] = value_bool(!value_is_truthy(stack[sp - 1]));
                DISPATCH();

            op_IN: {
                Value container = stack[sp - 1];
                Value needle = stack[sp - 2];
                if (container.type == VAL_OBJECT && find_script_method(vm, container, "contains")) {
                    sp -= 2;
                    if (enter_operator_method(vm, &frame, &ip, &sp, stack, "contains", container, true, needle, instr.line)) {
                        DISPATCH();
                    }
                }
                bool found = false;

                if (container.type == VAL_LIST) {
                    ObjList* list = (ObjList*)container.as.obj;
                    for (uint32_t i = 0; i < list->count; i++) {
                        if (values_equal(list->items[i], needle)) { found = true; break; }
                    }
                } else if (container.type == VAL_DICT) {
                    ObjDict* dict = (ObjDict*)container.as.obj;
                    found = dict_get(dict, needle, NULL);
                } else if (container.type == VAL_SET) {
                    found = set_contains((ObjSet*)container.as.obj, needle);
                } else if (container.type == VAL_BYTES) {
                    ObjBytes* bytes = (ObjBytes*)container.as.obj;
                    if (needle.type == VAL_INT) {
                        unsigned char want = (unsigned char)needle.as.integer;
                        for (uint32_t i = 0; i < bytes->len; i++) {
                            if (bytes->data[i] == want) { found = true; break; }
                        }
                    } else if (needle.type == VAL_BYTES) {
                        ObjBytes* part = (ObjBytes*)needle.as.obj;
                        if (part->len == 0) found = true;
                        else if (part->len <= bytes->len) {
                            for (uint32_t i = 0; i + part->len <= bytes->len; i++) {
                                if (memcmp(bytes->data + i, part->data, part->len) == 0) { found = true; break; }
                            }
                        }
                    } else {
                        vm_runtime_error(vm, instr.line, "a bytes search expects an int or bytes");
                    }
                } else if (container.type == VAL_STRING) {
                    ObjString* text = (ObjString*)container.as.obj;
                    ObjString* part = (ObjString*)needle.as.obj;
                    if (part->len == 0) found = true;
                    else if (part->len <= text->len) {
                        for (uint32_t i = 0; i + part->len <= text->len; i++) {
                            if (memcmp(text->chars + i, part->chars, part->len) == 0) {
                                found = true;
                                break;
                            }
                        }
                    }
                } else {
                    vm_runtime_error(vm, instr.line, "the value cannot be searched");
                }

                sp--;
                stack[sp - 1] = value_bool(found);
                DISPATCH();
            }

            op_EQ: {
                Value b = stack[--sp];
                Value a = stack[--sp];
                if (enter_operator_method(vm, &frame, &ip, &sp, stack, "@op==", a, true, b, instr.line)) {
                    DISPATCH();
                }
                stack[sp++] = value_bool(values_equal(a, b));
                DISPATCH();
            }

            op_NE: {
                Value b = stack[--sp];
                Value a = stack[--sp];
                if (enter_operator_method(vm, &frame, &ip, &sp, stack, "@op!=", a, true, b, instr.line)) {
                    DISPATCH();
                }
                if (find_script_method(vm, a, "@op==")) {
                    // "!=" derived from "==" by negation
                    vm->stack_top = sp;
                    frame->ip = ip;
                    Value out;
                    bool ok = vm_call_method(vm, a, "@op==", 1, &b, &out);
                    frame = &vm->frames[vm->frame_count - 1];
                    ip = frame->ip;
                    sp = vm->stack_top;
                    if (!ok) vm_runtime_error(vm, instr.line, "the '==' operator failed");
                    stack[sp++] = value_bool(!value_is_truthy(out));
                    DISPATCH();
                }
                stack[sp++] = value_bool(!values_equal(a, b));
                DISPATCH();
            }

            op_LT:
            op_LE:
            op_GT:
            op_GE: {
                Value b = stack[--sp];
                Value a = stack[--sp];
                {
                    const char* op_name = instr.op == OP_LT ? "@op<" : instr.op == OP_LE ? "@op<=" :
                                          instr.op == OP_GT ? "@op>" : "@op>=";
                    if (enter_operator_method(vm, &frame, &ip, &sp, stack, op_name, a, true, b, instr.line)) {
                        DISPATCH();
                    }
                }
                int result = 0;
                if (!values_compare(a, b, &result)) {
                    vm_runtime_error(vm, instr.line, "values are not comparable");
                }
                bool value = false;
                switch (instr.op) {
                    case OP_LT: value = result < 0; break;
                    case OP_LE: value = result <= 0; break;
                    case OP_GT: value = result > 0; break;
                    default:   value = result >= 0; break;
                }
                stack[sp++] = value_bool(value);
                DISPATCH();
            }

            op_BITAND:
            op_BITOR:
            op_BITXOR:
            op_SHL:
            op_SHR: {
                Value b = stack[--sp];
                Value a = stack[--sp];
                {
                    const char* op_name = instr.op == OP_BITAND ? "@op&" : instr.op == OP_BITOR ? "@op|" :
                                          instr.op == OP_BITXOR ? "@op^" : instr.op == OP_SHL ? "@op<<" : "@op>>";
                    if (enter_operator_method(vm, &frame, &ip, &sp, stack, op_name, a, true, b, instr.line)) {
                        DISPATCH();
                    }
                }
                if (a.type == VAL_SET && b.type == VAL_SET &&
                    (instr.op == OP_BITAND || instr.op == OP_BITOR || instr.op == OP_BITXOR)) {
                    ObjSet* left = (ObjSet*)a.as.obj;
                    ObjSet* right = (ObjSet*)b.as.obj;
                    ObjSet* result = set_new(vm);
                    if (instr.op == OP_BITAND) {
                        for (uint32_t i = 0; i < left->dict->capacity; i++) {
                            if (left->dict->entries[i].state != 1) continue;
                            if (dict_get(right->dict, left->dict->entries[i].key, NULL)) {
                                dict_set(vm, result->dict, left->dict->entries[i].key, value_nil());
                            }
                        }
                    } else if (instr.op == OP_BITOR) {
                        for (uint32_t i = 0; i < left->dict->capacity; i++) {
                            if (left->dict->entries[i].state == 1) dict_set(vm, result->dict, left->dict->entries[i].key, value_nil());
                        }
                        for (uint32_t i = 0; i < right->dict->capacity; i++) {
                            if (right->dict->entries[i].state == 1) dict_set(vm, result->dict, right->dict->entries[i].key, value_nil());
                        }
                    } else {
                        for (uint32_t i = 0; i < left->dict->capacity; i++) {
                            if (left->dict->entries[i].state != 1) continue;
                            if (!dict_get(right->dict, left->dict->entries[i].key, NULL)) {
                                dict_set(vm, result->dict, left->dict->entries[i].key, value_nil());
                            }
                        }
                        for (uint32_t i = 0; i < right->dict->capacity; i++) {
                            if (right->dict->entries[i].state != 1) continue;
                            if (!dict_get(left->dict, right->dict->entries[i].key, NULL)) {
                                dict_set(vm, result->dict, right->dict->entries[i].key, value_nil());
                            }
                        }
                    }
                    stack[sp++] = value_obj(&result->obj);
                    DISPATCH();
                }
                if (a.type != VAL_INT || b.type != VAL_INT) {
                    vm_runtime_error(vm, instr.line, "bitwise operators require integers");
                }
                int64_t result = 0;
                switch (instr.op) {
                    case OP_BITAND: result = a.as.integer & b.as.integer; break;
                    case OP_BITOR:  result = a.as.integer | b.as.integer; break;
                    case OP_BITXOR: result = a.as.integer ^ b.as.integer; break;
                    case OP_SHL:
                        if (b.as.integer < 0 || b.as.integer >= 64)
                            vm_runtime_error(vm, instr.line, "shift amount out of range: %lld",
                                             (long long)b.as.integer);
                        result = (int64_t)((uint64_t)a.as.integer << (uint64_t)b.as.integer);
                        break;
                    case OP_SHR:
                        if (b.as.integer < 0 || b.as.integer >= 64)
                            vm_runtime_error(vm, instr.line, "shift amount out of range: %lld",
                                             (long long)b.as.integer);
                        result = a.as.integer >> b.as.integer;
                        break;
                }
                stack[sp++] = value_int(result);
                DISPATCH();
            }

            op_JMP:
                ip = frame->closure->proto->code + instr.c;
                DISPATCH();

            op_JMP_IF_FALSE: {
                Value value = stack[--sp];
                if (!value_is_truthy(value)) {
                    ip = frame->closure->proto->code + instr.c;
                }
                DISPATCH();
            }

            op_JMP_IF_TRUE: {
                Value value = stack[--sp];
                if (value_is_truthy(value)) {
                    ip = frame->closure->proto->code + instr.c;
                }
                DISPATCH();
            }

            op_JMP_IF_NOT_NIL: {
                Value value = stack[--sp];
                if (value.type != VAL_NIL) {
                    ip = frame->closure->proto->code + instr.c;
                }
                DISPATCH();
            }

            op_JMP_IF_NIL: {
                Value value = stack[--sp];
                if (value.type == VAL_NIL) {
                    ip = frame->closure->proto->code + instr.c;
                }
                DISPATCH();
            }

            op_CALL: {
                if (sp >= (int)VM_STACK_MAX - VM_STACK_HEADROOM)
                    vm_runtime_error(vm, instr.line, "stack overflow");
                int argc = instr.c;
                int base = sp - argc - 1;
Value callee = stack[base];

                if (callee.type == VAL_CLOSURE) {
                    ObjClosure* target = (ObjClosure*)callee.as.obj;
Value* args = &stack[base + 1];
                    sp = base;
                    frame->ip = ip; // remember the return address
                    vm_enter(vm, target, args, argc, instr.line, base, 0);
                    frame = &vm->frames[vm->frame_count - 1];
                    ip = frame->ip;
                } else if (callee.type == VAL_NATIVE) {
                    Value* args = &stack[base + 1];
                    vm->stack_top = sp;
                    Value result = callee.as.native->fn(vm, argc, args, callee.as.native->user);
                    sp = vm->stack_top;
                    sp = base;
                    stack[sp++] = result;
                    frame->ip = ip; // keep the trace pointing at the call site
                } else if (callee.type == VAL_HOSTCLASS) {
                    // a constructor of a class of the host
                    HostClass* klass = (HostClass*)callee.as.pointer;
                    if (!klass->constructor) {
                        vm_runtime_error(vm, instr.line, "class '%s' has no constructor",
                                         klass->name);
                    }
                    Value* args = &stack[base + 1];
                    Value result = klass->constructor(vm, argc, args, klass->constructor_user);
                    vm->stack_top = base;
                    sp = base;
                    stack[sp++] = result;
                } else if (callee.type == VAL_CLASS) {
                    // a constructor call
                    ObjClass* klass = (ObjClass*)callee.as.obj;
                    ObjInstance* instance = instance_new(vm, klass);
                    stack[base] = value_obj(&instance->obj);

                    ObjClosure* init = klass->init;
                    int index = vm_find_method(vm, klass, "init");
                    if (index >= 0) init = klass->methods[index];

                    if (init) {
                        Value* args = &stack[base]; // args[0] is the new instance
                        // the instance stays on the stack, the temporaries of
                        // "init" are placed above it
                        sp = base + 1;
                        frame->ip = ip;
                        // the instance stays on the stack, the result of "init" is dropped
                        vm_enter(vm, init, args, argc + 1, instr.line, base + 1, 1);
                        vm->frames[vm->frame_count - 1].discards_result = true;
                        frame = &vm->frames[vm->frame_count - 1];
                        ip = frame->ip;
                    } else {
                        sp = base + 1; // keep the instance on the stack
                    }
                } else if (callee.type == VAL_OBJECT && find_script_method(vm, callee, "call")) {
                    // a callable instance: call(...) with the instance as self
                    ObjClosure* method = find_script_method(vm, callee, "call");
                    Value* args = &stack[base]; // args[0] is the instance
                    sp = base;
                    frame->ip = ip;
                    vm_enter(vm, method, args, argc + 1, instr.line, base, 1);
                    frame = &vm->frames[vm->frame_count - 1];
                    ip = frame->ip;
                } else {
                    vm_runtime_error(vm, instr.line, "attempt to call a non-function value");
                }
                DISPATCH();
            }

            op_METHOD: {
                if (sp >= (int)VM_STACK_MAX - VM_STACK_HEADROOM)
                    vm_runtime_error(vm, instr.line, "stack overflow");
                int argc = instr.c;
                int base = sp - argc - 1;
                Value receiver = stack[base];

                if (receiver.type == VAL_HOSTCLASS) {
                    // a static method of a host class (namespace)
                    HostClass* klass = (HostClass*)receiver.as.pointer;
                    const char* name = method_group_name(instr.a);
                    int index = host_class_find_method(klass, name);
                    if (index < 0) {
                        vm_runtime_error(vm, instr.line, "class '%s' has no method '%s'",
                                         klass->name, name);
                    }
                    HostMethod* method = &klass->methods[index];
                    Value* args = &stack[base]; // args[0] is the receiver (the class)
                    Value result = method->fn(vm, argc + 1, args, method->user);
                    sp = base;
                    stack[sp++] = result;
                    DISPATCH();
                }

                if (receiver.type == VAL_USERDATA) {
                    // a method of a class of the host
                    ObjUserdata* object = (ObjUserdata*)receiver.as.obj;
                    const char* name = method_group_name(instr.a);
                    int index = host_class_find_method(object->klass, name);
                    if (index < 0) {
                        vm_runtime_error(vm, instr.line, "class '%s' has no method '%s'",
                                         object->klass->name, name);
                    }
                    HostMethod* method = &object->klass->methods[index];
                    Value* args = &stack[base]; // args[0] is the receiver
                    Value result = method->fn(vm, argc + 1, args, method->user);
                    sp = base;
                    stack[sp++] = result;
                    DISPATCH();
                }

                if (receiver.type == VAL_CLASS) {
                    // a static method of a script class, called on the class
                    ObjClass* klass = (ObjClass*)receiver.as.obj;
                    const char* name = method_group_name(instr.a);
                    int index = vm_find_method(vm, klass, name);
                    if (index < 0) {
                        vm_runtime_error(vm, instr.line, "class '%s' has no method '%s'",
                                         klass->name, name);
                    }
                    if (!klass->method_static || !klass->method_static[index]) {
                        vm_runtime_error(vm, instr.line,
                                         "method '%s' is not static (call it on an instance)", name);
                    }
                    ObjClosure* method = klass->methods[index];
                                        Value* args = &stack[base + 1]; // no self for a static method
                    sp = base;
                    frame->ip = ip;
                    vm_enter(vm, method, args, argc, instr.line, base, 0);
                    frame = &vm->frames[vm->frame_count - 1];
                    ip = frame->ip;
                    DISPATCH();
                }

                if (receiver.type == VAL_OBJECT) {
                    // a method of a user defined class
                    ObjInstance* instance = (ObjInstance*)receiver.as.obj;
                    const char* name = method_group_name(instr.a); // the group, not argc
                    int index = vm_find_method(vm, instance->klass, name);
                    if (index < 0) {
                        vm_runtime_error(vm, instr.line, "class '%s' has no method '%s'",
                                         instance->klass->name, name);
                    }
                    ObjClosure* method = instance->klass->methods[index];
                                        bool is_static = instance->klass->method_static &&
                                     instance->klass->method_static[index];
                    Value* args = is_static ? &stack[base + 1] : &stack[base];
                    sp = base;
                    frame->ip = ip;
                    vm_enter(vm, method, args, is_static ? argc : argc + 1, instr.line, base,
                             is_static ? 0 : 1);
                    frame = &vm->frames[vm->frame_count - 1];
                    ip = frame->ip;
                    DISPATCH();
                }

                NativeFn method = method_lookup(instr.a, receiver.type);
                if (!method) {
                    vm_runtime_error(vm, instr.line, "type has no method '%s'",
                                     method_group_name(instr.a));
                }
                Value* args = &stack[base]; // args[0] is the receiver
                vm->stack_top = sp;
                Value result = method(vm, argc + 1, args, NULL);
                sp = vm->stack_top;
                sp = base;
                stack[sp++] = result;
                DISPATCH();
            }

            op_METHOD_NAME: {
                if (sp >= (int)VM_STACK_MAX - VM_STACK_HEADROOM)
                    vm_runtime_error(vm, instr.line, "stack overflow");
                int argc = instr.c;
                int base = sp - argc - 1;
                Value receiver = stack[base];
                ObjString* name = (ObjString*)frame->closure->proto->constants[instr.a].as.obj;

                if (receiver.type == VAL_HOSTCLASS) {
                    // a static method of a host class (namespace)
                    HostClass* klass = (HostClass*)receiver.as.pointer;
                    int index = host_class_find_method(klass, name->chars);
                    if (index < 0) {
                        vm_runtime_error(vm, instr.line, "class '%s' has no method '%s'",
                                         klass->name, name->chars);
                    }
                    HostMethod* method = &klass->methods[index];
                    Value* args = &stack[base]; // args[0] is the receiver (the class)
                    Value result = method->fn(vm, argc + 1, args, method->user);
                    sp = base;
                    stack[sp++] = result;
                    DISPATCH();
                }

                if (receiver.type == VAL_USERDATA) {
                    // a method of a class of the host
                    ObjUserdata* object = (ObjUserdata*)receiver.as.obj;
                    int index = host_class_find_method(object->klass, name->chars);
                    if (index < 0) {
                        vm_runtime_error(vm, instr.line, "class '%s' has no method '%s'",
                                         object->klass->name, name->chars);
                    }
                    HostMethod* method = &object->klass->methods[index];
                    Value* args = &stack[base];
                    Value result = method->fn(vm, argc + 1, args, method->user);
                    sp = base;
                    stack[sp++] = result;
                    DISPATCH();
                }

                if (receiver.type == VAL_CLASS) {
                    // a static method of a script class, called on the class
                    ObjClass* klass = (ObjClass*)receiver.as.obj;
                    int index = vm_find_method(vm, klass, name->chars);
                    if (index < 0) {
                        vm_runtime_error(vm, instr.line, "class '%s' has no method '%s'",
                                         klass->name, name->chars);
                    }
                    if (!klass->method_static || !klass->method_static[index]) {
                        vm_runtime_error(vm, instr.line,
                                         "method '%s' is not static (call it on an instance)",
                                         name->chars);
                    }
                    ObjClosure* method = klass->methods[index];
                    Value* args = &stack[base + 1]; // no self for a static method
                    sp = base;
                    frame->ip = ip;
                    vm_enter(vm, method, args, argc, instr.line, base, 0);
                    frame = &vm->frames[vm->frame_count - 1];
                    ip = frame->ip;
                    DISPATCH();
                }

                if (receiver.type == VAL_NATIVE) {
                    // a method of a builtin namespace, e.g. random.range(1, 6)
                    NativeEntry* member = native_namespace_member(vm, receiver, name->chars);
                    if (!member) {
                        vm_runtime_error(vm, instr.line, "type has no method '%s'", name->chars);
                    }
                    Value* member_args = &stack[base + 1];
                    vm->stack_top = sp;
                    Value result = member->fn(vm, argc, member_args, member->user);
                    sp = vm->stack_top;
                    sp = base;
                    stack[sp++] = result;
                    DISPATCH();
                }
                if (receiver.type != VAL_OBJECT) {
                    vm_runtime_error(vm, instr.line, "type has no method '%s'", name->chars);
                }
                ObjInstance* instance = (ObjInstance*)receiver.as.obj;
                int index = vm_find_method(vm, instance->klass, name->chars);
                if (index < 0) {
                    vm_runtime_error(vm, instr.line, "class '%s' has no method '%s'",
                                     instance->klass->name, name->chars);
                }
                ObjClosure* method = instance->klass->methods[index];
                bool is_static = instance->klass->method_static &&
                                 instance->klass->method_static[index];
                Value* args = is_static ? &stack[base + 1] : &stack[base];
                sp = base;
                frame->ip = ip;
                vm_enter(vm, method, args, is_static ? argc : argc + 1, instr.line, base,
                         is_static ? 0 : 1);
                frame = &vm->frames[vm->frame_count - 1];
                ip = frame->ip;
                DISPATCH();
            }

            op_SUPER_METHOD: {
                // [parent class, self, args...] -> [result]
                if (sp >= (int)VM_STACK_MAX - VM_STACK_HEADROOM)
                    vm_runtime_error(vm, instr.line, "stack overflow");
                int argc = instr.c;
                int parent_slot = sp - argc - 2;
                int base = parent_slot + 1; // the self slot follows the parent
                Value parent = stack[parent_slot];
                ObjString* name = (ObjString*)frame->closure->proto->constants[instr.a].as.obj;
                if (parent.type != VAL_CLASS) {
                    vm_runtime_error(vm, instr.line, "'super' parent is not a class");
                }
                ObjClass* pklass = (ObjClass*)parent.as.obj;
                ObjClosure* method = NULL;
                bool is_static = false;
                if (name->len == 4 && memcmp(name->chars, "init", 4) == 0) {
                    method = pklass->init;
                    if (!method) {
                        vm_runtime_error(vm, instr.line, "parent class '%s' has no 'init'",
                                         pklass->name);
                    }
                } else {
                    int index = vm_find_method(vm, pklass, name->chars);
                    if (index < 0) {
                        vm_runtime_error(vm, instr.line, "parent class '%s' has no method '%s'",
                                         pklass->name, name->chars);
                    }
                    method = pklass->methods[index];
                    is_static = pklass->method_static && pklass->method_static[index];
                }
                Value* args = is_static ? &stack[base + 1] : &stack[base];
                sp = parent_slot;
                frame->ip = ip;
                vm_enter(vm, method, args, is_static ? argc : argc + 1, instr.line, parent_slot,
                         is_static ? 0 : 1);
                frame = &vm->frames[vm->frame_count - 1];
                ip = frame->ip;
                DISPATCH();
            }

            op_ITER_INIT: {
                if (sp >= (int)VM_STACK_MAX - VM_STACK_HEADROOM)
                    vm_runtime_error(vm, instr.line, "stack overflow");
                Value target = stack[--sp];
                if (target.type == VAL_ITERATOR) {
                    // iterating a generator/iterator restarts it from the top
                    ObjIterator* existing = (ObjIterator*)target.as.obj;
                    existing->index = 0;
                    existing->pair_mode = instr.a != 0;
                    stack[sp++] = target;
                    DISPATCH();
                }
                if (target.type == VAL_OBJECT) {
                    if (find_script_method(vm, target, "next")) {
                        ObjIterator* instance_iter = iterator_new_instance(vm, target);
                        instance_iter->pair_mode = instr.a != 0;
                        stack[sp++] = value_obj(&instance_iter->obj);
                        DISPATCH();
                    }
                    if (find_script_method(vm, target, "iter")) {
                        vm->stack_top = sp;
                        frame->ip = ip;
                        Value produced;
                        bool ok = vm_call_method(vm, target, "iter", 0, NULL, &produced);
                        frame = &vm->frames[vm->frame_count - 1];
                        ip = frame->ip;
                        sp = vm->stack_top;
                        if (!ok) vm_runtime_error(vm, instr.line, "the 'iter' method failed");
                        target = produced;
                        if (target.type == VAL_ITERATOR) {
                            ObjIterator* existing = (ObjIterator*)target.as.obj;
                            existing->index = 0;
                            existing->pair_mode = instr.a != 0;
                            stack[sp++] = target;
                            DISPATCH();
                        }
                        if (target.type == VAL_OBJECT && find_script_method(vm, target, "next")) {
                            ObjIterator* instance_iter = iterator_new_instance(vm, target);
                            instance_iter->pair_mode = instr.a != 0;
                            stack[sp++] = value_obj(&instance_iter->obj);
                            DISPATCH();
                        }
                    } else {
                        vm_runtime_error(vm, instr.line, "type '%s' is not iterable",
                                         value_type_name(target.type));
                    }
                }
                ObjIterator* iter = iterator_new(vm, target);
                iter->pair_mode = instr.a != 0;
                // runtime_error longjmps on failure; this is only a guard
                if (!iter) { stack[sp++] = value_nil(); DISPATCH(); }
                stack[sp++] = value_obj(&iter->obj);
                DISPATCH();
            }

            op_ITER_NEXT: {
                ObjIterator* iter = (ObjIterator*)stack[sp - 1].as.obj;
                if (iter->kind == ITER_INSTANCE) {
                    // a script iterator: next() returns the value, nil ends
                    vm->stack_top = sp;
                    frame->ip = ip;
                    Value out;
                    bool ok = vm_call_method(vm, iter->target, "next", 0, NULL, &out);
                    frame = &vm->frames[vm->frame_count - 1];
                    ip = frame->ip;
                    sp = vm->stack_top;
                    if (!ok) vm_runtime_error(vm, instr.line, "the 'next' method failed");
                    if (out.type == VAL_NIL) {
                        ip = frame->closure->proto->code + instr.c;
                        DISPATCH();
                    }
                    stack[sp++] = out;
                    DISPATCH();
                }
                uint32_t limit = iter->count;
                if (iter->kind == ITER_LIST) {
                    uint32_t current = ((ObjList*)iter->target.as.obj)->count;
                    if (current < limit) limit = current;
                }
                if (iter->index >= limit) {
                    ip = frame->closure->proto->code + instr.c;
                    DISPATCH();
                }
                Value next;
                switch (iter->kind) {
                    case ITER_LIST:
                        next = ((ObjList*)iter->target.as.obj)->items[iter->index];
                        break;
                    case ITER_STRING: {
                        ObjString* str = (ObjString*)iter->target.as.obj;
                        ObjString* ch = string_new(vm, str->chars + iter->index, 1);
                        next = value_obj(&ch->obj);
                        break;
                    }
                    default:
                        if (iter->kind == ITER_DICT && iter->pair_mode && iter->target.type == VAL_DICT) {
                            Value key = iter->keys->items[iter->index];
                            Value val;
                            if (!dict_get((ObjDict*)iter->target.as.obj, key, &val)) val = value_nil();
                            ObjList* pair = list_new(vm);
                            list_push(vm, pair, key);
                            list_push(vm, pair, val);
                            next = value_obj(&pair->obj);
                        } else {
                            next = iter->keys->items[iter->index];
                        }
                        break;
                }
                iter->index++;
                stack[sp++] = next;
                DISPATCH();
            }

            op_RETURN: {
                Value result = stack[--sp];
                CallFrame* current = &vm->frames[vm->frame_count - 1];
                ObjList* gen_items = current->gen_items;
                bool is_generator = current->is_generator;
                close_upvalues_from(vm, current->slots);
                vm->arena_top = current->slot_base; // release the frame arena
                vm->frame_count--;
                if (is_generator && gen_items) {
                    // a generator call returns an iterator over the collected
                    // values instead of the function's own return value
                    ObjIterator* iter = iterator_new(vm, value_obj(&gen_items->obj));
                    result = value_obj(&iter->obj);
                }
                vm->handler_count = current->handler_base;
                // restore the caller stack: the result takes the callee slot
                sp = current->stack_base;
                if (!current->discards_result) {
                    stack[sp++] = result;
                }
                if (vm->frame_count <= stop_frame) {
                    vm->error_jump = saved_jump;
                    return true;
                }
                frame = &vm->frames[vm->frame_count - 1];
                ip = frame->ip;
                DISPATCH();
            }

            op_CLOSURE: {
                if (sp >= (int)VM_STACK_MAX - VM_STACK_HEADROOM)
                    vm_runtime_error(vm, instr.line, "stack overflow");
                FunctionProto* proto = vm->program->protos[instr.c];
                ObjClosure* created = closure_new(vm, proto);
                for (int i = 0; i < proto->upvalue_count; i++) {
                    UpvalueDesc* desc = &proto->upvalues[i];
                    if (desc->is_local) {
                        created->upvalues[i] = capture_upvalue(vm, frame->slots + desc->index);
                    } else {
                        created->upvalues[i] = frame->closure->upvalues[desc->index];
                    }
                }
                stack[sp++] = value_obj(&created->obj);
                DISPATCH();
            }

            op_CLOSE_UPVAL:
                close_upvalues_from(vm, frame->slots + instr.c);
                DISPATCH();

            op_LIST: {
                if (sp >= (int)VM_STACK_MAX - VM_STACK_HEADROOM)
                    vm_runtime_error(vm, instr.line, "stack overflow");
                int count = instr.a;
                ObjList* list = list_new(vm);
                for (int i = 0; i < count; i++) {
                    list_push(vm, list, stack[sp - count + i]);
                }
                sp -= count;
                stack[sp++] = value_obj(&list->obj);
                DISPATCH();
            }

            op_DICT: {
                if (sp >= (int)VM_STACK_MAX - VM_STACK_HEADROOM)
                    vm_runtime_error(vm, instr.line, "stack overflow");
                int pairs = instr.a;
                ObjDict* dict = dict_new(vm);
                for (int i = 0; i < pairs; i++) {
                    Value value = stack[sp - 1];
                    Value key = stack[sp - 2];
                    dict_set(vm, dict, key, value);
                    sp -= 2;
                }
                stack[sp++] = value_obj(&dict->obj);
                DISPATCH();
            }

            op_GET_INDEX: {
                Value index = stack[--sp];
                Value container = stack[--sp];
                if (enter_operator_method(vm, &frame, &ip, &sp, stack, "get", container, true, index, instr.line)) {
                    DISPATCH();
                }
                stack[sp++] = get_index(vm, container, index, instr.line);
                DISPATCH();
            }

            op_GET_INDEX_KEEP: {
                if (sp >= (int)VM_STACK_MAX - VM_STACK_HEADROOM)
                    vm_runtime_error(vm, instr.line, "stack overflow");
                Value index = stack[sp - 1];
                Value container = stack[sp - 2];
                stack[sp++] = get_index(vm, container, index, instr.line);
                DISPATCH();
            }

            op_SET_INDEX: {
                // [container, index, value] -> [value]
                Value value = stack[sp - 1];
                Value index = stack[sp - 2];
                Value container = stack[sp - 3];
                if (container.type == VAL_OBJECT && find_script_method(vm, container, "set")) {
                    sp -= 3;
                    if (enter_operator_method2(vm, &frame, &ip, &sp, stack, "set", container, index, value, instr.line)) {
                        DISPATCH();
                    }
                    sp += 3;
                }
                set_index(vm, container, index, value, instr.line);
                sp -= 2;
                DISPATCH();
            }

            op_SLICE: {
                // [target, start, end, step] -> [slice]
                Value step = stack[--sp];
                Value end = stack[--sp];
                Value start = stack[--sp];
                Value target = stack[--sp];
                stack[sp++] = get_slice(vm, target, start, end, step, instr.line);
                DISPATCH();
            }

op_LEN: {
                Value container = stack[--sp];
                if (container.type == VAL_STRING) {
                    stack[sp++] = value_int(((ObjString*)container.as.obj)->len);
                } else if (container.type == VAL_LIST) {
                    stack[sp++] = value_int(((ObjList*)container.as.obj)->count);
                } else if (container.type == VAL_DICT) {
                    stack[sp++] = value_int(((ObjDict*)container.as.obj)->count);
                } else if (container.type == VAL_SET) {
                    stack[sp++] = value_int(((ObjSet*)container.as.obj)->dict->count);
                } else if (container.type == VAL_BYTES) {
                    stack[sp++] = value_int(((ObjBytes*)container.as.obj)->len);
                } else if (container.type == VAL_ITERATOR) {
                    ObjIterator* iter = (ObjIterator*)container.as.obj;
                    int64_t total = iter->count;
                    if (iter->kind == ITER_LIST) total = (int64_t)((ObjList*)iter->target.as.obj)->count;
                    int64_t left = total - (int64_t)iter->index;
                    stack[sp++] = value_int(left > 0 ? left : 0);
                } else if (container.type == VAL_OBJECT &&
                           enter_operator_method(vm, &frame, &ip, &sp, stack, "length", container, false, value_nil(), instr.line)) {
                    // the length() method frame is entered; its result is the length
                } else {
                    vm_runtime_error(vm, instr.line, "value has no length");
                }
                DISPATCH();
            }

            op_NO_EX_BEGIN: {
                vm->no_ex_depth++;
                DISPATCH();
            }

            op_NO_EX_END: {
                if (vm->no_ex_depth > 0) vm->no_ex_depth--;
                DISPATCH();
            }

            op_NO_E: {
                vm->no_e = true;
                DISPATCH();
            }

            op_YIELD: {
                Value yielded = stack[--sp];
                if (!frame->is_generator || !frame->gen_items) {
                    vm_runtime_error(vm, instr.line, "'yield' outside a generator function");
                }
                list_push(vm, frame->gen_items, yielded);
                stack[sp++] = value_nil(); // the yielded expression evaluates to nil
                DISPATCH();
            }

            op_CALL_KW: {
                if (sp >= (int)VM_STACK_MAX - VM_STACK_HEADROOM)
                    vm_runtime_error(vm, instr.line, "stack overflow");
                int kw_count = instr.a;
                int argc = instr.c;
                int base = sp - argc - kw_count * 2 - 1;
                Value callee = stack[base];

                if (callee.type == VAL_CLOSURE) {
                    ObjClosure* target = (ObjClosure*)callee.as.obj;
                    Value* args = &stack[base + 1];
                    Value* kw_pairs = &stack[base + 1 + argc];
                    sp = base;
                    frame->ip = ip;
                    vm_enter_kw(vm, target, args, argc, instr.line, base, 0, kw_count, kw_pairs);
                    frame = &vm->frames[vm->frame_count - 1];
                    ip = frame->ip;
                } else if (callee.type == VAL_NATIVE || callee.type == VAL_HOSTCLASS) {
                    // natives receive the keyword values appended in order
                    int total = argc + kw_count;
                    Value* flat = (Value*)mem_alloc(&vm->mem, sizeof(Value) * (size_t)(total > 0 ? total : 1));
                    for (int i = 0; i < argc; i++) flat[i] = stack[base + 1 + i];
                    for (int i = 0; i < kw_count; i++) flat[argc + i] = stack[base + 1 + argc + i * 2 + 1];
                    vm->stack_top = sp;
                    Value result;
                    if (callee.type == VAL_NATIVE) {
                        result = callee.as.native->fn(vm, total, flat, callee.as.native->user);
                    } else {
                        HostClass* klass = (HostClass*)callee.as.pointer;
                        if (!klass->constructor) {
                            mem_free(&vm->mem, flat);
                            vm_runtime_error(vm, instr.line, "class '%s' has no constructor", klass->name);
                        }
                        result = klass->constructor(vm, total, flat, klass->constructor_user);
                    }
                    mem_free(&vm->mem, flat);
                    sp = vm->stack_top;
                    if (sp < base) sp = base;
                    sp = base;
                    stack[sp++] = result;
                    frame->ip = ip;
                } else if (callee.type == VAL_CLASS) {
                    ObjClass* klass = (ObjClass*)callee.as.obj;
                    ObjInstance* instance = instance_new(vm, klass);
                    stack[base] = value_obj(&instance->obj);
                    ObjClosure* init = klass->init;
                    int index = vm_find_method(vm, klass, "init");
                    if (index >= 0) init = klass->methods[index];
                    if (init) {
                        Value* args = &stack[base]; // args[0] is the new instance
                        Value* kw_pairs = &stack[base + 1 + argc];
                        sp = base + 1;
                        frame->ip = ip;
                        vm_enter_kw(vm, init, args, argc + 1, instr.line, base + 1, 1, kw_count, kw_pairs);
                        vm->frames[vm->frame_count - 1].discards_result = true;
                        frame = &vm->frames[vm->frame_count - 1];
                        ip = frame->ip;
                    } else {
                        if (kw_count > 0) {
                            vm_runtime_error(vm, instr.line, "class '%s' takes no keyword arguments", klass->name);
                        }
                        sp = base + 1;
                    }
                } else {
                    vm_runtime_error(vm, instr.line, "attempt to call a non-function value");
                }
                DISPATCH();
            }

            op_default:
                vm_runtime_error(vm, instr.line, "unknown instruction");
                DISPATCH();
}
