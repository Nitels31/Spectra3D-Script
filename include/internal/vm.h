// Spectra3D Script - virtual machine
#ifndef SPS_VM_H
#define SPS_VM_H

#include "internal/mem.h"
#include "internal/program.h"

#include <setjmp.h>

#define VM_STACK_MAX         (1u << 16)  // operand stack
#define VM_STACK_HEADROOM    256         // headroom for opcode growth
#define VM_FRAME_ARENA_INIT   (1u << 16)  // initial local slots capacity
#define VM_FRAME_INIT         256         // initial frame capacity
#define VM_MAX_FRAMES         65536       // call depth limit (catchable stack overflow)
#define VM_FRAME_ARENA_MAX    (1u << 20)  // frame arena limit in Value slots
#define VM_HANDLER_INIT       64          // initial handler capacity

typedef struct {
    ObjClosure* closure;
    Instr*      ip;
    Value*      slots;      // local slots inside the frame arena
    size_t      slot_base;  // offset of the slots inside the arena
    int         stack_base; // stack position where the callee was stored
    int         line;       // line of the instruction being executed
    bool        discards_result; // the frame keeps the stack as it is on return
    int         handler_base;   // the number of error handlers on entry
    ObjList*    gen_items;      // generator collector (NULL unless is_generator)
    bool        is_generator;
} CallFrame;

typedef struct {
    int    handler_offset; // the offset of the handler inside the function
    int    frame_count;    // the frame depth of the try block
    int    stack_top;
    size_t arena_top;
} ErrorHandler;

// The host can install an error handler; then the runtime reports the error
// instead of terminating the process.
typedef void (*SpsVmErrorHandler)(VM* vm, const char* message, void* user);

// A registered native function of the virtual machine.
typedef struct {
    char*        name;
    NativeFn     fn;
    void*        user;
    NativeEntry* entry;
} NativeBinding;

struct VM {
    Program*     program;
    Value*       stack;
    int          stack_top;
    MemSystem    mem;          // hybrid memory system (replaces arena allocator for heap objects)
    Value*       frame_arena;  // frame arena for local slots (allocated from mem system)
    size_t       arena_top;    // used part of frame arena
    size_t       arena_cap;    // total capacity of frame arena
    CallFrame*   frames;
    int          frame_count;
    int          frame_cap;
    ErrorHandler* handlers;    // the active try blocks
    int          handler_count;
    int          handler_cap;
    Value*       globals;
    int          global_count;
    NativeBinding* natives;  // the registered native functions
    int          native_count;
    int          native_cap;
    HostClass**  host_classes; // the classes of the host application
    int          host_class_count;
    int          host_class_cap;
    MethodCacheEntry* method_cache; // the cache of the method lookups
    int          method_cache_size;
    Obj*         objects;
    ObjUpvalue*  open_upvalues;
    size_t       bytes_allocated;
    size_t       object_count;
    const char*  script_name;
    int          exit_code;
    bool         no_e;          // --noE: print floats without scientific 'e' shortening
    jmp_buf*     error_jump;   // the buffer of the running invocation
    Instr*       error_ip;
    SpsVmErrorHandler error_handler;
    void*        error_user;
    bool         has_error;
    int          no_ex_depth;   // nesting depth of --ex (no binary exception) blocks
    int          tostring_depth; // re-entrancy guard for toString() conversion
    char**       script_args;   // borrowed pointers (not owned), for the "args" global
    int          script_argc;
};

VM*   vm_new(Program* program);
void  vm_set_script_args(VM* vm, int argc, char** argv); // borrowed, not owned
void  vm_free(VM* vm);
void  vm_init_globals(VM* vm);
Value  vm_run(VM* vm);
double arg_number(VM* vm, Value value, const char* function);

// Registers a native function. The index of the function is used by the
// bytecode, so the natives have to be registered before the compilation.
int   vm_register_native(VM* vm, const char* name, NativeFn fn, void* user);
int   vm_find_native(VM* vm, const char* name);
int   vm_register_host_class(VM* vm, const char* name);

// Calls a function of the language from the outside of the virtual machine.
bool  vm_call_value(VM* vm, Value callee, int argc, Value* args, Value* out);
// Calls a script method ("length", "next", "toString", ...) on an instance.
bool  vm_call_method(VM* vm, Value self, const char* name, int argc, Value* args, Value* out);
bool  vm_has_method(VM* vm, Value self, const char* name);

void  vm_runtime_error(VM* vm, int line, const char* fmt, ...);
void  vm_print_stats(VM* vm);
void  sps_testtime_report(void);

#endif /* SPS_VM_H */
