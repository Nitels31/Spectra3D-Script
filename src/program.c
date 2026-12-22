// Spectra3D Script - compiled program container and .spc serialization
#include "internal/program.h"
#include "internal/builtins.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ------------------------------------------------------------------
// OP_NAMES (moved from opcode.c)
// ------------------------------------------------------------------

const char* const OP_NAMES[] = {
    "FORMAT",
    "IMPORT",
    "TRY", "TRY_END",
    "CLASS", "GET_FIELD", "SET_FIELD", "CAST",
    "CONST", "NIL", "TRUE", "FALSE", "POP", "DUP",
    "GET_LOCAL", "GET_LOCAL_CONST", "GET_GLOBAL_CONST", "GET_LOCAL_ADD", "ADD_CONST", "SET_LOCAL", "GET_GLOBAL", "SET_GLOBAL",
    "GET_UPVAL", "SET_UPVAL", "NATIVE",
    "ADD", "SUB", "MUL", "DIV", "MOD", "POW", "NEG", "NOT",
    "IN", "EQ", "NE", "LT", "LE", "GT", "GE",
    "BITAND", "BITOR", "BITXOR", "SHL", "SHR",
    "JMP", "JMP_IF_FALSE", "JMP_IF_TRUE",
    "CALL", "METHOD", "METHOD_NAME", "ITER_INIT", "ITER_NEXT", "RETURN", "CLOSURE", "CLOSE_UPVAL", "LIST",
    "DICT", "GET_INDEX", "GET_INDEX_KEEP", "SET_INDEX", "LEN", "NO_EX_BEGIN", "NO_EX_END", "NO_E",
    "THROW", "SLICE", "JMP_IF_NOT_NIL", "SUPER_METHOD", "JMP_IF_NIL",
    "YIELD", "CALL_KW"
};

// the names must be in the same order as the opcode enum
_Static_assert(sizeof(OP_NAMES) / sizeof(OP_NAMES[0]) == OP_COUNT,
               "OP_NAMES must match the opcode enum");

void program_init(Program* program) {
    memset(program, 0, sizeof(*program));
    mem_system_init(&program->mem, NULL, 0);
    program->builtin_count = SPS_BUILTIN_COUNT;
}

void program_release(Program* program) {
    for (int i = 0; i < program->proto_count; i++) {
        FunctionProto* proto = program->protos[i];
        mem_free(&program->mem, proto->code);
        mem_free(&program->mem, proto->constants);
        mem_free(&program->mem, proto->upvalues);
        mem_free(&program->mem, proto->name);
    }
    mem_free(&program->mem, program->protos);
    mem_free(&program->mem, program->classes);
    mem_free(&program->mem, program->global_names);
    mem_system_release_all(&program->mem);
    memset(program, 0, sizeof(*program));
}

int program_add_proto(Program* program, FunctionProto* proto) {
    if (program->proto_count == program->proto_cap) {
        int capacity = program->proto_cap ? program->proto_cap * 2 : 16;
        program->protos = (FunctionProto**)mem_realloc(&program->mem, program->protos,
                                                       sizeof(FunctionProto*) * (size_t)capacity);
        program->proto_cap = capacity;
    }
    program->protos[program->proto_count] = proto;
    return program->proto_count++;
}

int program_add_class(Program* program, ClassProto* klass) {
    if (program->class_count == program->class_cap) {
        int capacity = program->class_cap ? program->class_cap * 2 : 8;
        program->classes = (ClassProto**)mem_realloc(&program->mem, program->classes,
                                                     sizeof(ClassProto*) * (size_t)capacity);
        program->class_cap = capacity;
    }
    program->classes[program->class_count] = klass;
    return program->class_count++;
}

void program_add_global_name(Program* program, const char* name, int len) {    if (program->global_count == program->global_cap) {
        int capacity = program->global_cap ? program->global_cap * 2 : 32;
        program->global_names = (char**)mem_realloc(&program->mem, program->global_names,
                                                     sizeof(char*) * (size_t)capacity);
        program->global_cap = capacity;
    }
    program->global_names[program->global_count] = mem_strndup(&program->mem, name, (size_t)len);
    program->global_count++;
}

// ------------------------------------------------------------------
// binary helpers
// ------------------------------------------------------------------

static void write_u8(FILE* file, uint8_t value) {
    fwrite(&value, 1, 1, file);
}

static void write_u32(FILE* file, uint32_t value) {
    uint8_t bytes[4];
    bytes[0] = (uint8_t)(value & 0xff);
    bytes[1] = (uint8_t)((value >> 8) & 0xff);
    bytes[2] = (uint8_t)((value >> 16) & 0xff);
    bytes[3] = (uint8_t)((value >> 24) & 0xff);
    fwrite(bytes, 1, 4, file);
}

static void write_i32(FILE* file, int32_t value) {
    write_u32(file, (uint32_t)value);
}

static void write_i64(FILE* file, int64_t value) {
    uint8_t bytes[8];
    for (int i = 0; i < 8; i++) bytes[i] = (uint8_t)((uint64_t)value >> (i * 8));
    fwrite(bytes, 1, 8, file);
}

static void write_double(FILE* file, double value) {
    uint64_t bits;
    memcpy(&bits, &value, sizeof(bits));
    write_i64(file, (int64_t)bits);
}

static bool read_u8(FILE* file, uint8_t* out) {
    return fread(out, 1, 1, file) == 1;
}

static bool read_u32(FILE* file, uint32_t* out) {
    uint8_t bytes[4];
    if (fread(bytes, 1, 4, file) != 4) return false;
    *out = (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) | ((uint32_t)bytes[2] << 16) |
           ((uint32_t)bytes[3] << 24);
    return true;
}

static bool read_i32(FILE* file, int32_t* out) {
    uint32_t value;
    if (!read_u32(file, &value)) return false;
    *out = (int32_t)value;
    return true;
}

static bool read_i64(FILE* file, int64_t* out) {
    uint8_t bytes[8];
    if (fread(bytes, 1, 8, file) != 8) return false;
    uint64_t bits = 0;
    for (int i = 7; i >= 0; i--) bits = (bits << 8) | bytes[i];
    *out = (int64_t)bits;
    return true;
}

static bool read_double(FILE* file, double* out) {
    int64_t bits;
    if (!read_i64(file, &bits)) return false;
    uint64_t raw = (uint64_t)bits;
    memcpy(out, &raw, sizeof(*out));
    return true;
}

// ------------------------------------------------------------------
// serialization
// ------------------------------------------------------------------

#define CONST_TAG_NIL   0
#define CONST_TAG_BOOL  1
#define CONST_TAG_INT   2
#define CONST_TAG_FLOAT 3
#define CONST_TAG_STRING 4

// One tagged constant value (nil/bool/int/float/string scalars only)
static void write_value_tagged(FILE* file, Value value) {
    switch (value.type) {
        case VAL_NIL:
            write_u8(file, CONST_TAG_NIL);
            break;
        case VAL_BOOL:
            write_u8(file, CONST_TAG_BOOL);
            write_u8(file, value.as.boolean ? 1 : 0);
            break;
        case VAL_INT:
            write_u8(file, CONST_TAG_INT);
            write_i64(file, value.as.integer);
            break;
        case VAL_FLOAT:
        case VAL_FLOAT32:
            write_u8(file, CONST_TAG_FLOAT);
            write_double(file, value.as.number);
            break;
        case VAL_STRING: {
            ObjString* str = (ObjString*)value.as.obj;
            write_u8(file, CONST_TAG_STRING);
            write_u32(file, str->len);
            if (str->len) fwrite(str->chars, 1, str->len, file);
            break;
        }
        default:
            write_u8(file, CONST_TAG_NIL);
            break;
    }
}

static void write_named(FILE* file, const char* text) {
    size_t length = text ? strlen(text) : 0;
    write_u32(file, (uint32_t)length);
    if (length) fwrite(text, 1, length, file);
}

// Returns an owned copy, or NULL on a truncated/corrupt file.
static char* read_named(FILE* file, Program* program) {
    uint32_t length = 0;
    if (!read_u32(file, &length)) return NULL;
    char* raw = (char*)malloc((size_t)length + 1);
    if (!raw) return NULL;
    if (length && fread(raw, 1, length, file) != length) { free(raw); return NULL; }
    raw[length] = '\0';
    char* copy = mem_strndup(&program->mem, raw, length);
    free(raw);
    return copy;
}

bool program_serialize(Program* program, const char* path) {
    FILE* file = fopen(path, "wb");
    if (!file) {
        fprintf(stderr, "sps: cannot open '%s' for writing\n", path);
        return false;
    }

    fwrite(SPS_FILE_MAGIC, 1, 4, file);
    write_u32(file, SPS_FILE_VERSION);
    write_u32(file, (uint32_t)program->proto_count);

    for (int i = 0; i < program->proto_count; i++) {
        FunctionProto* proto = program->protos[i];
        size_t name_len = proto->name ? strlen(proto->name) : 0;
        write_u32(file, (uint32_t)name_len);
        if (name_len) fwrite(proto->name, 1, name_len, file);

        write_i32(file, proto->arity);
        write_i32(file, proto->upvalue_count);
        write_i32(file, proto->stack_size);
        write_i32(file, proto->required_arity);
        write_u8(file, proto->variadic ? 1 : 0);
        write_i32(file, proto->default_count);
        for (int j = 0; j < proto->default_count; j++) {
            write_value_tagged(file, proto->defaults[j]);
        }
        // v4: keyword parameters, generator flag, parameter names
        write_u8(file, proto->has_kwargs ? 1 : 0);
        write_u8(file, proto->is_generator ? 1 : 0);
        for (int j = 0; j < proto->arity; j++) {
            write_named(file, proto->param_names ? proto->param_names[j] : NULL);
        }
        write_named(file, proto->kwargs_name);

        write_u32(file, (uint32_t)proto->code_len);
        for (int j = 0; j < proto->code_len; j++) {
            Instr* instr = &proto->code[j];
            write_u8(file, instr->op);
            write_u8(file, instr->a);
            write_u8(file, instr->b);
            write_u8(file, 0);
            write_i32(file, instr->c);
            write_i32(file, instr->line);
        }

        write_u32(file, (uint32_t)proto->const_count);
        for (int j = 0; j < proto->const_count; j++) {
            write_value_tagged(file, proto->constants[j]);
        }

        write_u32(file, (uint32_t)proto->upvalue_count);
        for (int j = 0; j < proto->upvalue_count; j++) {
            write_i32(file, proto->upvalues[j].index);
            write_u8(file, proto->upvalues[j].is_local ? 1 : 0);
        }
    }

    write_u32(file, (uint32_t)program->class_count);
    for (int i = 0; i < program->class_count; i++) {
        ClassProto* klass = program->classes[i];
        size_t name_len = strlen(klass->name);
        write_u32(file, (uint32_t)name_len);
        fwrite(klass->name, 1, name_len, file);
        write_u8(file, klass->is_struct ? 1 : 0);

        write_u32(file, klass->field_count);
        for (uint32_t j = 0; j < klass->field_count; j++) {
            size_t len = strlen(klass->field_names[j]);
            write_u32(file, (uint32_t)len);
            fwrite(klass->field_names[j], 1, len, file);
        }

        write_u32(file, klass->method_count);
        for (uint32_t j = 0; j < klass->method_count; j++) {
            size_t len = strlen(klass->method_names[j]);
            write_u32(file, (uint32_t)len);
            fwrite(klass->method_names[j], 1, len, file);
            write_i32(file, klass->method_protos[j]);
            write_u8(file, (klass->method_static && klass->method_static[j]) ? 1 : 0);
        }

        // v4: script properties (get/set pairs)
        write_u32(file, klass->prop_count);
        for (uint32_t j = 0; j < klass->prop_count; j++) {
            write_named(file, klass->prop_names[j]);
            write_i32(file, klass->prop_getters[j]);
            write_i32(file, klass->prop_setters[j]);
        }

        write_i32(file, klass->init_proto);
    }

    write_u32(file, (uint32_t)program->global_count);
    for (int i = 0; i < program->global_count; i++) {
        size_t name_len = strlen(program->global_names[i]);
        write_u32(file, (uint32_t)name_len);
        if (name_len) fwrite(program->global_names[i], 1, name_len, file);
    }

    write_u32(file, (uint32_t)program->entry_proto);
    fclose(file);
    return true;
}

// Reads one tagged scalar value; false on a truncated/corrupt file.
static bool read_value_tagged(FILE* file, Program* program, VM* vm, Value* out) {
    uint8_t tag = 0;
    if (!read_u8(file, &tag)) return false;
    switch (tag) {
        case CONST_TAG_NIL:
            *out = value_nil();
            return true;
        case CONST_TAG_BOOL: {
            uint8_t flag = 0;
            if (!read_u8(file, &flag)) return false;
            *out = value_bool(flag != 0);
            return true;
        }
        case CONST_TAG_INT: {
            int64_t number = 0;
            if (!read_i64(file, &number)) return false;
            *out = value_int(number);
            return true;
        }
        case CONST_TAG_FLOAT: {
            double number = 0.0;
            if (!read_double(file, &number)) return false;
            *out = value_float(number);
            return true;
        }
        case CONST_TAG_STRING: {
            uint32_t length = 0;
            if (!read_u32(file, &length)) return false;
            char* raw = (char*)mem_alloc(&program->mem, length + 1);
            if (length && fread(raw, 1, length, file) != length) {
                free(raw);
                return false;
            }
            raw[length] = '\0';
            ObjString* str = string_new(vm, raw, length);
            *out = value_obj(&str->obj);
            return true;
        }
        default:
            return false;
    }
}

bool program_deserialize(Program* program, VM* vm, const char* path) {
    FILE* file = fopen(path, "rb");
    if (!file) {
        fprintf(stderr, "sps: cannot open '%s' for reading\n", path);
        return false;
    }

    char magic[4];
    if (fread(magic, 1, 4, file) != 4 || memcmp(magic, SPS_FILE_MAGIC, 4) != 0) {
        fprintf(stderr, "sps: '%s' is not a valid SPScript bytecode file\n", path);
        fclose(file);
        return false;
    }

    uint32_t version = 0;
    if (!read_u32(file, &version) || version < 1u || version > SPS_FILE_VERSION) {
        fprintf(stderr, "sps: unsupported bytecode version in '%s'\n", path);
        fclose(file);
        return false;
    }

    uint32_t proto_count = 0;
    if (!read_u32(file, &proto_count)) {
        fclose(file);
        return false;
    }

    for (uint32_t i = 0; i < proto_count; i++) {
        uint32_t name_len = 0;
        if (!read_u32(file, &name_len)) goto corrupted;
        char* name = mem_strndup(&program->mem, "", 0);
        if (name_len) {
            char* raw = (char*)malloc(name_len);
            if (!raw || fread(raw, 1, name_len, file) != name_len) { free(raw); goto corrupted; }
            name = mem_strndup(&program->mem, raw, name_len);
            free(raw);
        }

        FunctionProto* proto = (FunctionProto*)mem_calloc(&program->mem, 1, sizeof(FunctionProto));
        proto->name = name;

        int32_t arity = 0, upvalue_count = 0, stack_size = 0;
        if (!read_i32(file, &arity)) goto corrupted;
        if (!read_i32(file, &upvalue_count)) goto corrupted;
        if (!read_i32(file, &stack_size)) goto corrupted;
        proto->arity = arity;
        proto->upvalue_count = upvalue_count;
        proto->stack_size = stack_size;
        proto->required_arity = arity; // versions 1-2 have no defaults
        proto->variadic = false;
        proto->default_count = 0;
        proto->defaults = NULL;
        if (version >= 3u) {
            int32_t required = 0;
            int32_t default_count = 0;
            uint8_t variadic = 0;
            if (!read_i32(file, &required)) goto corrupted;
            if (!read_u8(file, &variadic)) goto corrupted;
            if (!read_i32(file, &default_count)) goto corrupted;
            proto->required_arity = required;
            proto->variadic = variadic != 0;
            proto->default_count = default_count;
            if (default_count > 0) {
                proto->defaults = (Value*)mem_alloc(&program->mem,
                                                    sizeof(Value) * (size_t)default_count);
                for (int32_t j = 0; j < default_count; j++) {
                    if (!read_value_tagged(file, program, vm, &proto->defaults[j])) goto corrupted;
                }
            }
        }
        if (version >= 4u) {
            uint8_t has_kwargs = 0, is_generator = 0;
            if (!read_u8(file, &has_kwargs)) goto corrupted;
            if (!read_u8(file, &is_generator)) goto corrupted;
            proto->has_kwargs = has_kwargs != 0;
            proto->is_generator = is_generator != 0;
            if (arity > 0) {
                proto->param_names = (char**)mem_calloc(&program->mem, sizeof(char*), (size_t)arity + 1);
                for (int32_t j = 0; j < arity; j++) {
                    proto->param_names[j] = read_named(file, program);
                    if (!proto->param_names[j]) goto corrupted;
                }
            }
            proto->kwargs_name = read_named(file, program);
            if (!proto->kwargs_name) goto corrupted;
            if (proto->kwargs_name[0] == '\0') proto->kwargs_name = NULL;
        }

        uint32_t code_len = 0;
        if (!read_u32(file, &code_len)) goto corrupted;
        proto->code = (Instr*)mem_alloc(&program->mem, sizeof(Instr) * (size_t)(code_len ? code_len : 1));
        proto->code_len = (int)code_len;
        proto->code_cap = (int)code_len;
        for (uint32_t j = 0; j < code_len; j++) {
            Instr* instr = &proto->code[j];
            if (!read_u8(file, &instr->op)) goto corrupted;
            if (!read_u8(file, &instr->a)) goto corrupted;
            if (!read_u8(file, &instr->b)) goto corrupted;
            if (!read_u8(file, &instr->_pad)) goto corrupted;
            if (!read_i32(file, &instr->c)) goto corrupted;
            if (!read_i32(file, &instr->line)) goto corrupted;
        }

        uint32_t const_count = 0;
        if (!read_u32(file, &const_count)) goto corrupted;
        proto->constants = (Value*)mem_alloc(&program->mem, sizeof(Value) * (size_t)(const_count ? const_count : 1));
        proto->const_count = (int)const_count;
        proto->const_cap = (int)const_count;
        for (uint32_t j = 0; j < const_count; j++) {
            if (!read_value_tagged(file, program, vm, &proto->constants[j])) goto corrupted;
        }

        uint32_t upvalues = 0;
        if (!read_u32(file, &upvalues)) goto corrupted;
        proto->upvalues = (UpvalueDesc*)mem_alloc(&program->mem, sizeof(UpvalueDesc) * (size_t)(upvalues ? upvalues : 1));
        for (uint32_t j = 0; j < upvalues; j++) {
            int32_t index = 0;
            uint8_t is_local = 0;
            if (!read_i32(file, &index)) goto corrupted;
            if (!read_u8(file, &is_local)) goto corrupted;
            proto->upvalues[j].index = index;
            proto->upvalues[j].is_local = is_local != 0;
            proto->upvalues[j].name = NULL;
            proto->upvalues[j].name_len = 0;
        }

        program_add_proto(program, proto);
    }

    uint32_t class_count = 0;
    if (!read_u32(file, &class_count)) goto corrupted;
    for (uint32_t i = 0; i < class_count; i++) {
        uint32_t name_len = 0;
        if (!read_u32(file, &name_len)) goto corrupted;
        char* raw = (char*)mem_alloc(&program->mem, name_len + 1);
        if (name_len && fread(raw, 1, name_len, file) != name_len) {
            goto corrupted;
        }
        raw[name_len] = '\0';

        ClassProto* klass = (ClassProto*)mem_calloc(&program->mem, 1, sizeof(ClassProto));
        klass->name = mem_strndup(&program->mem, raw, name_len);
        free(raw);

        uint8_t is_struct = 0;
        if (!read_u8(file, &is_struct)) goto corrupted;
        klass->is_struct = is_struct != 0;

        uint32_t field_count = 0;
        if (!read_u32(file, &field_count)) goto corrupted;
        klass->field_count = field_count;
        klass->field_names = (char**)mem_calloc(&program->mem, sizeof(char*), field_count + 1);
        for (uint32_t j = 0; j < field_count; j++) {
            uint32_t len = 0;
            if (!read_u32(file, &len)) goto corrupted;
            char* item = (char*)mem_alloc(&program->mem, len + 1);
            if (len && fread(item, 1, len, file) != len) {
                goto corrupted;
            }
            item[len] = '\0';
            klass->field_names[j] = mem_strndup(&program->mem, item, len);
        }

        uint32_t method_count = 0;
        if (!read_u32(file, &method_count)) goto corrupted;
        klass->method_count = method_count;
        klass->method_names = (char**)mem_calloc(&program->mem, sizeof(char*), method_count + 1);
        klass->method_protos = (int*)mem_calloc(&program->mem, sizeof(int), method_count + 1);
        klass->method_static = (uint8_t*)mem_calloc(&program->mem, 1, method_count + 1);
        for (uint32_t j = 0; j < method_count; j++) {
            uint32_t len = 0;
            if (!read_u32(file, &len)) goto corrupted;
            char* item = (char*)mem_alloc(&program->mem, len + 1);
            if (len && fread(item, 1, len, file) != len) {
                goto corrupted;
            }
            item[len] = '\0';
            klass->method_names[j] = mem_strndup(&program->mem, item, len);
            int32_t proto_index = 0;
            if (!read_i32(file, &proto_index)) goto corrupted;
            klass->method_protos[j] = proto_index;
            if (version >= 2u) {
                uint8_t is_static = 0;
                if (!read_u8(file, &is_static)) goto corrupted;
                klass->method_static[j] = is_static;
            }
        }

        if (version >= 4u) {
            uint32_t prop_count = 0;
            if (!read_u32(file, &prop_count)) goto corrupted;
            klass->prop_count = prop_count;
            klass->prop_names = (char**)mem_calloc(&program->mem, sizeof(char*), (size_t)prop_count + 1);
            klass->prop_getters = (int*)mem_calloc(&program->mem, sizeof(int), (size_t)prop_count + 1);
            klass->prop_setters = (int*)mem_calloc(&program->mem, sizeof(int), (size_t)prop_count + 1);
            for (uint32_t j = 0; j < prop_count; j++) {
                klass->prop_names[j] = read_named(file, program);
                if (!klass->prop_names[j]) goto corrupted;
                int32_t getter = -1, setter = -1;
                if (!read_i32(file, &getter)) goto corrupted;
                if (!read_i32(file, &setter)) goto corrupted;
                klass->prop_getters[j] = getter;
                klass->prop_setters[j] = setter;
            }
        }

        int32_t init_proto = -1;
        if (!read_i32(file, &init_proto)) goto corrupted;
        klass->init_proto = init_proto;

        program_add_class(program, klass);
    }

    uint32_t global_count = 0;
    if (!read_u32(file, &global_count)) goto corrupted;
    for (uint32_t i = 0; i < global_count; i++) {
        uint32_t length = 0;
        if (!read_u32(file, &length)) goto corrupted;
        char* name = (char*)mem_alloc(&program->mem, length + 1);
        if (length && fread(name, 1, length, file) != length) {
            goto corrupted;
        }
        name[length] = '\0';
        program_add_global_name(program, name, (int)length);
    }

    uint32_t entry = 0;
    if (!read_u32(file, &entry)) goto corrupted;
    program->entry_proto = (int)entry;

    fclose(file);
    return true;

corrupted:
    fclose(file);
    fprintf(stderr, "sps: '%s' is corrupted\n", path);
    return false;
}
