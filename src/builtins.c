// Spectra3D Script - built-in functions
#include "internal/builtins.h"
#include "internal/dict.h"
#include "internal/spslib.h"
#include "internal/vm.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static Value builtin_print(VM* vm, int argc, Value* args, void* user) {
    (void)user;
    for (int i = 0; i < argc; i++) {
        if (i > 0) fputc(' ', stdout);
        if (args[i].type == VAL_OBJECT && vm_has_method(vm, args[i], "toString")) {
            ObjString* text = string_from_value(vm, args[i]);
            fwrite(text->chars, 1, text->len, stdout);
        } else {
            value_write(vm, stdout, args[i]);
        }
    }
    fputc('\n', stdout);
    return value_nil();
}

static Value builtin_len(VM* vm, int argc, Value* args, void* user) {
    if (argc != 1) vm_runtime_error(vm, 0, "len() expects exactly 1 argument");
    if (args[0].type == VAL_STRING) {
        ObjString* str = (ObjString*)args[0].as.obj;
        // count UTF-8 code points (not bytes)
        uint32_t count = 0;
        for (uint32_t i = 0; i < str->len; i++) {
            unsigned char c = (unsigned char)str->chars[i];
            if (c < 0x80 || c >= 0xC0) count++; // lead byte of a UTF-8 sequence
        }
        return value_int(count);
    }
    if (args[0].type == VAL_LIST) return value_int(((ObjList*)args[0].as.obj)->count);
    if (args[0].type == VAL_DICT) return value_int(((ObjDict*)args[0].as.obj)->count);
    if (args[0].type == VAL_SET) return value_int(((ObjSet*)args[0].as.obj)->dict->count);
    if (args[0].type == VAL_BYTES) return value_int(((ObjBytes*)args[0].as.obj)->len);
    if (args[0].type == VAL_ITERATOR) {
        ObjIterator* iter = (ObjIterator*)args[0].as.obj;
        int64_t total = iter->count;
        if (iter->kind == ITER_LIST) total = (int64_t)((ObjList*)iter->target.as.obj)->count;
        int64_t left = total - (int64_t)iter->index;
        return value_int(left > 0 ? left : 0);
    }
    if (args[0].type == VAL_OBJECT && vm_has_method(vm, args[0], "length")) {
        Value out;
        if (vm_call_method(vm, args[0], "length", 0, NULL, &out) && out.type == VAL_INT) return out;
        vm_runtime_error(vm, 0, "the 'length' method must return an int");
    }
    vm_runtime_error(vm, 0, "len() is not supported for this type");
    return value_nil();
}

// next(iterator): the following value, or nil at the end (generators)
static Value builtin_next(VM* vm, int argc, Value* args, void* user) {
    (void)user;
    if (argc != 1) vm_runtime_error(vm, 0, "next() expects exactly 1 argument");
    if (args[0].type != VAL_ITERATOR) vm_runtime_error(vm, 0, "next() expects an iterator");
    ObjIterator* iter = (ObjIterator*)args[0].as.obj;
    uint32_t limit = iter->count;
    if (iter->kind == ITER_LIST) {
        uint32_t current = ((ObjList*)iter->target.as.obj)->count;
        if (current < limit) limit = current;
    }
    if (iter->index >= limit) return value_nil();
    Value next;
    switch (iter->kind) {
        case ITER_LIST:
            next = ((ObjList*)iter->target.as.obj)->items[iter->index];
            break;
        case ITER_STRING: {
            ObjString* str = (ObjString*)iter->target.as.obj;
            next = value_obj(&string_new(vm, str->chars + iter->index, 1)->obj);
            break;
        }
        default:
            next = iter->keys->items[iter->index];
            break;
    }
    iter->index++;
    return next;
}

static void set_add_value(VM* vm, ObjSet* set, Value value) {
    if (value.type == VAL_LIST || value.type == VAL_DICT || value.type == VAL_NIL) {
        vm_runtime_error(vm, 0, "unhashable value in set()");
    }
    dict_set(vm, set->dict, value, value_nil());
}

static Value builtin_set(VM* vm, int argc, Value* args, void* user) {
    (void)user;
    ObjSet* set = set_new(vm);
    if (argc == 0) return value_obj(&set->obj);
    if (argc == 1) {
        Value source = args[0];
        if (source.type == VAL_LIST) {
            ObjList* list = (ObjList*)source.as.obj;
            for (uint32_t i = 0; i < list->count; i++) set_add_value(vm, set, list->items[i]);
            return value_obj(&set->obj);
        }
        if (source.type == VAL_DICT) {
            ObjDict* dict = (ObjDict*)source.as.obj;
            for (uint32_t i = 0; i < dict->capacity; i++) {
                if (dict->entries[i].state == 1) set_add_value(vm, set, dict->entries[i].key);
            }
            return value_obj(&set->obj);
        }
        if (source.type == VAL_SET) {
            ObjSet* other = (ObjSet*)source.as.obj;
            for (uint32_t i = 0; i < other->dict->capacity; i++) {
                if (other->dict->entries[i].state == 1) set_add_value(vm, set, other->dict->entries[i].key);
            }
            return value_obj(&set->obj);
        }
        if (source.type == VAL_STRING) {
            ObjString* text = (ObjString*)source.as.obj;
            for (uint32_t i = 0; i < text->len; i++) {
                set_add_value(vm, set, value_obj(&string_new(vm, text->chars + i, 1)->obj));
            }
            return value_obj(&set->obj);
        }
        if (source.type == VAL_BYTES) {
            ObjBytes* bytes = (ObjBytes*)source.as.obj;
            for (uint32_t i = 0; i < bytes->len; i++) set_add_value(vm, set, value_int(bytes->data[i]));
            return value_obj(&set->obj);
        }
    }
    for (int i = 0; i < argc; i++) set_add_value(vm, set, args[i]);
    return value_obj(&set->obj);
}

static Value builtin_bytes(VM* vm, int argc, Value* args, void* user) {
    (void)user;
    if (argc == 0) return value_obj(&bytes_new(vm, NULL, 0)->obj);
    if (argc != 1) vm_runtime_error(vm, 0, "bytes() expects 0 or 1 argument");
    Value source = args[0];
    if (source.type == VAL_STRING) {
        ObjString* text = (ObjString*)source.as.obj;
        return value_obj(&bytes_new(vm, text->chars, text->len)->obj);
    }
    if (source.type == VAL_BYTES) {
        ObjBytes* bytes = (ObjBytes*)source.as.obj;
        return value_obj(&bytes_new(vm, bytes->data, bytes->len)->obj);
    }
    if (source.type == VAL_LIST) {
        ObjList* list = (ObjList*)source.as.obj;
        ObjBytes* bytes = bytes_new(vm, NULL, list->count);
        for (uint32_t i = 0; i < list->count; i++) {
            if (list->items[i].type != VAL_INT || list->items[i].as.integer < 0 ||
                list->items[i].as.integer > 255) {
                vm_runtime_error(vm, 0, "bytes() list items must be integers in 0..255");
            }
            bytes->data[i] = (unsigned char)list->items[i].as.integer;
        }
        return value_obj(&bytes->obj);
    }
    if (source.type == VAL_INT) {
        if (source.as.integer < 0 || source.as.integer > 16777216) {
            vm_runtime_error(vm, 0, "bytes() size out of range");
        }
        return value_obj(&bytes_new(vm, NULL, (uint32_t)source.as.integer)->obj);
    }
    vm_runtime_error(vm, 0, "bytes() expects a string, bytes, a list of ints or a size");
    return value_nil();
}

static bool bytes_arg_data(VM* vm, Value value, const unsigned char** data, uint32_t* len,
                           const char* function) {
    if (value.type == VAL_BYTES) {
        *data = ((ObjBytes*)value.as.obj)->data;
        *len = ((ObjBytes*)value.as.obj)->len;
        return true;
    }
    if (value.type == VAL_STRING) {
        *data = (const unsigned char*)((ObjString*)value.as.obj)->chars;
        *len = ((ObjString*)value.as.obj)->len;
        return true;
    }
    vm_runtime_error(vm, 0, "'%s' expects bytes or a string", function);
    return false;
}

static Value builtin_read_bytes(VM* vm, int argc, Value* args, void* user) {
    (void)user;
    if (argc != 1 || args[0].type != VAL_STRING) vm_runtime_error(vm, 0, "readBytes() expects a string path");
    const char* path = ((ObjString*)args[0].as.obj)->chars;
    FILE* file = fopen(path, "rb");
    if (!file) return value_nil();
    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    if (size < 0) size = 0;
    fseek(file, 0, SEEK_SET);
    char* buffer = (char*)mem_alloc(&vm->mem, (size_t)size + 1);
    size_t got = fread(buffer, 1, (size_t)size, file);
    fclose(file);
    Value result = value_obj(&bytes_new(vm, buffer, (uint32_t)got)->obj);
    mem_free(&vm->mem, buffer);
    return result;
}

static Value builtin_write_bytes(VM* vm, int argc, Value* args, void* user, bool append) {
    (void)user;
    if (argc != 2 || args[0].type != VAL_STRING) {
        vm_runtime_error(vm, 0, "%s() expects a path and bytes", append ? "appendBytes" : "writeBytes");
    }
    const unsigned char* data = NULL;
    uint32_t len = 0;
    bytes_arg_data(vm, args[1], &data, &len, append ? "appendBytes" : "writeBytes");
    FILE* file = fopen(((ObjString*)args[0].as.obj)->chars, append ? "ab" : "wb");
    if (!file) return value_bool(false);
    if (len) fwrite(data, 1, len, file);
    fclose(file);
    return value_bool(true);
}

static Value builtin_write_bytes_fn(VM* vm, int argc, Value* args, void* user) {
    return builtin_write_bytes(vm, argc, args, user, false);
}

static Value builtin_append_bytes(VM* vm, int argc, Value* args, void* user) {
    return builtin_write_bytes(vm, argc, args, user, true);
}

static Value builtin_str(VM* vm, int argc, Value* args, void* user) {
    if (argc != 1) vm_runtime_error(vm, 0, "str() expects exactly 1 argument");
    ObjString* result = string_from_value(vm, args[0]);
    return value_obj(&result->obj);
}

static Value builtin_int(VM* vm, int argc, Value* args, void* user) {
    if (argc != 1) vm_runtime_error(vm, 0, "int() expects exactly 1 argument");
    Value value = args[0];
    if (value.type == VAL_INT) return value;
    if (value.type == VAL_FLOAT) return value_int((int64_t)value.as.number);
    if (value.type == VAL_FLOAT32) return value_int((int64_t)value.as.number);
    if (value.type == VAL_BOOL) return value_int(value.as.boolean ? 1 : 0);
    if (value.type == VAL_STRING) {
        ObjString* str = (ObjString*)value.as.obj;
        char* buffer = (char*)mem_alloc(&vm->mem, str->len + 1);
        memcpy(buffer, str->chars, str->len);
        buffer[str->len] = '\0';
        char* end = NULL;
        long long parsed = strtoll(buffer, &end, 10);
        mem_free(&vm->mem, buffer);
        if (end == buffer) vm_runtime_error(vm, 0, "int() cannot parse this string");
        return value_int((int64_t)parsed);
    }
    vm_runtime_error(vm, 0, "int() is not supported for this type");
    return value_nil();
}

static Value builtin_float(VM* vm, int argc, Value* args, void* user) {
    if (argc != 1) vm_runtime_error(vm, 0, "float() expects exactly 1 argument");
    Value value = args[0];
    if (value.type == VAL_FLOAT32) return value;
    if (value.type == VAL_FLOAT) return value_float32(value.as.number);
    if (value.type == VAL_INT) return value_float32((double)value.as.integer);
    if (value.type == VAL_STRING) {
        ObjString* str = (ObjString*)value.as.obj;
        char* buffer = (char*)mem_alloc(&vm->mem, str->len + 1);
        memcpy(buffer, str->chars, str->len);
        buffer[str->len] = '\0';
        char* end = NULL;
        double parsed = strtod(buffer, &end);
        mem_free(&vm->mem, buffer);
        if (end == buffer) vm_runtime_error(vm, 0, "float() cannot parse this string");
        return value_float32(parsed);
    }
    vm_runtime_error(vm, 0, "float() is not supported for this type");
    return value_nil();
}

static Value builtin_double(VM* vm, int argc, Value* args, void* user) {
    if (argc != 1) vm_runtime_error(vm, 0, "double() expects exactly 1 argument");
    Value value = args[0];
    if (value.type == VAL_FLOAT) return value;
    if (value.type == VAL_FLOAT32) return value_float(value.as.number);
    if (value.type == VAL_INT) return value_float((double)value.as.integer);
    if (value.type == VAL_STRING) {
        ObjString* str = (ObjString*)value.as.obj;
        char* buffer = (char*)mem_alloc(&vm->mem, str->len + 1);
        memcpy(buffer, str->chars, str->len);
        buffer[str->len] = '\0';
        char* end = NULL;
        double parsed = strtod(buffer, &end);
        mem_free(&vm->mem, buffer);
        if (end == buffer) vm_runtime_error(vm, 0, "double() cannot parse this string");
        return value_float(parsed);
    }
    vm_runtime_error(vm, 0, "double() is not supported for this type");
    return value_nil();
}

static Value builtin_bool(VM* vm, int argc, Value* args, void* user) {
    if (argc != 1) vm_runtime_error(vm, 0, "bool() expects exactly 1 argument");
    return value_bool(value_is_truthy(args[0]));
}

static Value builtin_type(VM* vm, int argc, Value* args, void* user) {
    if (argc != 1) vm_runtime_error(vm, 0, "type() expects exactly 1 argument");
    const char* name = "nil";
    switch (args[0].type) {
        case VAL_NIL:     name = "nil"; break;
        case VAL_BOOL:    name = "bool"; break;
        case VAL_INT:     name = "int"; break;
        case VAL_FLOAT:   name = "double"; break;
        case VAL_FLOAT32: name = "float"; break;
        case VAL_STRING:  name = "str"; break;
        case VAL_LIST:    name = "list"; break;
        case VAL_DICT:    name = "dict"; break;
        case VAL_OBJECT:  name = "object"; break;
        case VAL_USERDATA: name = "object"; break;
        case VAL_HOSTCLASS: name = "class"; break;
        case VAL_CLASS:   name = "class"; break;
        case VAL_CLOSURE: name = "fn"; break;
        case VAL_NATIVE:  name = "fn"; break;
        case VAL_SET:     name = "set"; break;
        case VAL_BYTES:   name = "bytes"; break;
        case VAL_ITERATOR: name = "iterator"; break;
    }
    ObjString* result = string_new_cstr(vm, name);
    return value_obj(&result->obj);
}

static Value builtin_input(VM* vm, int argc, Value* args, void* user) {
    if (argc > 1) vm_runtime_error(vm, 0, "input() expects at most 1 argument");
    if (argc == 1 && args[0].type == VAL_STRING) {
        ObjString* prompt = (ObjString*)args[0].as.obj;
        fwrite(prompt->chars, 1, prompt->len, stdout);
    }
    fflush(stdout);

    size_t capacity = 64;
    size_t length = 0;
    char* buffer = (char*)mem_alloc(&vm->mem, capacity);
    int c;
    while ((c = getchar()) != EOF && c != '\n') {
        if (length + 1 >= capacity) {
            capacity *= 2;
            char* grown = (char*)mem_realloc(&vm->mem, buffer, capacity);
            buffer = grown;
        }
        buffer[length++] = (char)c;
    }
    ObjString* result = string_new(vm, buffer, length);
    mem_free(&vm->mem, buffer);
    return value_obj(&result->obj);
}

static Value builtin_range(VM* vm, int argc, Value* args, void* user) {
    if (argc < 1 || argc > 3) vm_runtime_error(vm, 0, "range() expects 1 to 3 arguments");

    int64_t start = 0;
    int64_t stop = 0;
    int64_t step = 1;

    if (argc == 1) {
        stop = args[0].as.integer;
    } else {
        start = args[0].as.integer;
        stop = args[1].as.integer;
        if (argc == 3) step = args[2].as.integer;
    }
    if (argc == 1 && args[0].type != VAL_INT) vm_runtime_error(vm, 0, "range() expects integers");
    if (step == 0) vm_runtime_error(vm, 0, "range() step must not be zero");

    ObjList* list = list_new(vm);
    if (step > 0) {
        for (int64_t i = start; i < stop; i += step) list_push(vm, list, value_int(i));
    } else {
        for (int64_t i = start; i > stop; i += step) list_push(vm, list, value_int(i));
    }
    return value_obj(&list->obj);
}

static Value builtin_abs(VM* vm, int argc, Value* args, void* user) {
    if (argc != 1) vm_runtime_error(vm, 0, "abs() expects exactly 1 argument");
    if (args[0].type == VAL_INT) {
        int64_t value = args[0].as.integer;
        return value_int(value < 0 ? -value : value);
    }
    if (args[0].type == VAL_FLOAT) {
        double value = args[0].as.number;
        return value_float(value < 0 ? -value : value);
    }
    vm_runtime_error(vm, 0, "abs() expects a number");
    return value_nil();
}

static bool list_of_numbers(VM* vm, Value value, ObjList** out) {
    if (value.type != VAL_LIST) {
        vm_runtime_error(vm, 0, "expected a list of numbers");
        return false;
    }
    *out = (ObjList*)value.as.obj;
    return true;
}

static Value builtin_min(VM* vm, int argc, Value* args, void* user) {
    (void)user;
    if (argc < 1) vm_runtime_error(vm, 0, "min() expects at least 1 argument");
    // one list argument keeps the historical meaning; anything else is variadic
    Value* items = args;
    uint32_t count = (uint32_t)argc;
    ObjList* list = NULL;
    if (argc == 1 && args[0].type == VAL_LIST) {
        list = (ObjList*)args[0].as.obj;
        items = list->items;
        count = list->count;
    }
    if (count == 0) vm_runtime_error(vm, 0, "min() of an empty list");
    Value best = items[0];
    for (uint32_t i = 1; i < count; i++) {
        int cmp = 0;
        if (!values_compare(items[i], best, &cmp)) {
            vm_runtime_error(vm, 0, "min() requires comparable values");
        }
        if (cmp < 0) best = items[i];
    }
    return best;
}

static Value builtin_max(VM* vm, int argc, Value* args, void* user) {
    (void)user;
    if (argc < 1) vm_runtime_error(vm, 0, "max() expects at least 1 argument");
    Value* items = args;
    uint32_t count = (uint32_t)argc;
    ObjList* list = NULL;
    if (argc == 1 && args[0].type == VAL_LIST) {
        list = (ObjList*)args[0].as.obj;
        items = list->items;
        count = list->count;
    }
    if (count == 0) vm_runtime_error(vm, 0, "max() of an empty list");
    Value best = items[0];
    for (uint32_t i = 1; i < count; i++) {
        int cmp = 0;
        if (!values_compare(items[i], best, &cmp)) {
            vm_runtime_error(vm, 0, "max() requires comparable values");
        }
        if (cmp > 0) best = items[i];
    }
    return best;
}

static Value builtin_sum(VM* vm, int argc, Value* args, void* user) {
    if (argc != 1) vm_runtime_error(vm, 0, "sum() expects exactly 1 argument");
    ObjList* list = NULL;
    list_of_numbers(vm, args[0], &list);
    bool is_float = false;
    double total = 0.0;
    int64_t integer_total = 0;
    for (uint32_t i = 0; i < list->count; i++) {
        Value item = list->items[i];
        if (item.type == VAL_FLOAT) is_float = true;
        else if (item.type != VAL_INT) vm_runtime_error(vm, 0, "sum() requires numbers");
        if (item.type == VAL_INT) integer_total += item.as.integer;
        total += (item.type == VAL_INT ? (double)item.as.integer : item.as.number);
    }
    return is_float ? value_float(total) : value_int(integer_total);
}

static Value builtin_ord(VM* vm, int argc, Value* args, void* user) {
    if (argc != 1 || args[0].type != VAL_STRING) {
        vm_runtime_error(vm, 0, "ord() expects a single character string");
    }
    ObjString* str = (ObjString*)args[0].as.obj;
    if (str->len == 0) vm_runtime_error(vm, 0, "ord() expects a single character string");
    // decode the first UTF-8 code point
    unsigned char lead = (unsigned char)str->chars[0];
    int64_t cp;
    if (lead < 0x80) {
        cp = lead;
    } else if (lead < 0xE0 && str->len >= 2) {
        cp = ((int64_t)(lead & 0x1F) << 6) | ((unsigned char)str->chars[1] & 0x3F);
    } else if (lead < 0xF0 && str->len >= 3) {
        cp = ((int64_t)(lead & 0x0F) << 12) |
             ((int64_t)((unsigned char)str->chars[1] & 0x3F) << 6) |
             ((int64_t)((unsigned char)str->chars[2] & 0x3F));
    } else if (lead < 0xF8 && str->len >= 4) {
        cp = ((int64_t)(lead & 0x07) << 18) |
             ((int64_t)((unsigned char)str->chars[1] & 0x3F) << 12) |
             ((int64_t)((unsigned char)str->chars[2] & 0x3F) << 6) |
             ((int64_t)((unsigned char)str->chars[3] & 0x3F));
    } else {
        vm_runtime_error(vm, 0, "ord() invalid UTF-8 sequence");
        return value_nil();
    }
    return value_int(cp);
}

static Value builtin_chr(VM* vm, int argc, Value* args, void* user) {
    if (argc != 1 || args[0].type != VAL_INT) {
        vm_runtime_error(vm, 0, "chr() expects a single integer");
    }
    int64_t cp = args[0].as.integer;
    if (cp < 0 || cp > 0x10FFFF) {
        vm_runtime_error(vm, 0, "chr() code point out of range");
    }
    char buffer[4];
    int n = 0;
    if (cp < 0x80) {
        buffer[n++] = (char)cp;
    } else if (cp < 0x800) {
        buffer[n++] = (char)(0xC0 | (cp >> 6));
        buffer[n++] = (char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        buffer[n++] = (char)(0xE0 | (cp >> 12));
        buffer[n++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        buffer[n++] = (char)(0x80 | (cp & 0x3F));
    } else {
        buffer[n++] = (char)(0xF0 | (cp >> 18));
        buffer[n++] = (char)(0x80 | ((cp >> 12) & 0x3F));
        buffer[n++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        buffer[n++] = (char)(0x80 | (cp & 0x3F));
    }
    ObjString* result = string_new(vm, buffer, (size_t)n);
    return value_obj(&result->obj);
}

static Value builtin_exit(VM* vm, int argc, Value* args, void* user) {
    (void)user;
    int code = 0;
    if (argc == 1) {
        if (args[0].type == VAL_INT) code = (int)args[0].as.integer;
        else if (args[0].type == VAL_FLOAT || args[0].type == VAL_FLOAT32) code = (int)args[0].as.number;
        else vm_runtime_error(vm, 0, "exit() expects an integer code");
    } else if (argc != 0) {
        vm_runtime_error(vm, 0, "exit() expects at most 1 argument");
    }
    vm->exit_code = code;
    if (vm->error_jump != NULL) {
        // unwind like an uncaught error, but without reporting one
        longjmp(*vm->error_jump, 2);
    }
    exit(code);
    return value_nil();
}

static Value builtin_getenv(VM* vm, int argc, Value* args, void* user) {
    (void)user;
    if (argc != 1 || args[0].type != VAL_STRING) {
        vm_runtime_error(vm, 0, "getenv() expects a string");
    }
    ObjString* name = (ObjString*)args[0].as.obj;
    char* buffer = (char*)mem_alloc(&vm->mem, name->len + 1);
    memcpy(buffer, name->chars, name->len);
    buffer[name->len] = '\0';
    const char* value = getenv(buffer);
    mem_free(&vm->mem, buffer);
    if (!value) return value_nil();
    ObjString* result = string_new_cstr(vm, value);
    return value_obj(&result->obj);
}

const BuiltinDef SPS_BUILTINS[] = {
    { "print",  builtin_print },
    { "len",    builtin_len },
    { "str",    builtin_str },
    { "int",    builtin_int },
    { "float",  builtin_float },
    { "double", builtin_double },
    { "bool",   builtin_bool },
    { "type",   builtin_type },
    { "input",  builtin_input },
    { "range",  builtin_range },
    { "abs",    builtin_abs },
    { "min",    builtin_min },
    { "max",    builtin_max },
    { "sum",    builtin_sum },
    { "ord",    builtin_ord },
    { "chr",    builtin_chr },

    // the standard library
    { "read_file",     sps_read_file },
    { "write_file",    sps_write_file },
    { "append_file",   sps_append_file },
    { "file_exists",   sps_file_exists },
    { "delete_file",   sps_delete_file },
    { "file_size",     sps_file_size },
    { "list_dir",      sps_list_dir },
    { "make_dir",      sps_make_dir },
    { "time",          sps_time },
    { "now",           sps_now },
    { "sleep",         sps_sleep },
    { "json_parse",    sps_json_parse },
    { "json_stringify", sps_json_stringify },
    { "json_pretty",   sps_json_pretty },

    // the compact format of Spectra3D
    { "spl_parse",     spl_builtin_parse },
    { "spl_stringify", spl_builtin_stringify },
    { "spl_pretty",    spl_builtin_pretty },
    { "spl_load",      spl_builtin_load },
    { "spl_save",      spl_builtin_save },

    // the collections, the formats and the assertions
    { "zip",        sps_zip },
    { "unique",     sps_unique },
    { "flatten",    sps_flatten },
    { "sortBy",     sps_sort_by },
    { "merge",      sps_merge },
    { "deepCopy",   sps_deep_copy },
    { "first",      sps_first },
    { "last",       sps_last },
    { "take",       sps_take },
    { "skip",       sps_skip },
    { "indexOf",    sps_index_of },
    { "toHex",      sps_to_hex },
    { "toBinary",   sps_to_binary },
    { "toFixed",    sps_to_fixed },
    { "padStart",   sps_pad_start },
    { "padEnd",     sps_pad_end },
    { "charCode",   sps_char_code },
    { "fromCharCode", sps_from_char_code },
    { "assert",     sps_assert },
    { "assertEqual", sps_assert_equal },

    // the regular expressions
    { "regex",         sps_regex_new },
    { "regexMatch",    sps_regex_match },
    { "regexTest",     sps_regex_test },
    { "regexSearch",   sps_regex_search },
    { "regexReplace",  sps_regex_replace },
    { "regexSplit",    sps_regex_split },
    { "regexGroupCount", sps_regex_group_count },

    // the result
    { "resultOk",     sps_result_ok },
    { "resultError",  sps_result_error },
    { "isOk",         sps_is_ok },
    { "isError",      sps_is_error },
    { "unwrap",       sps_unwrap },
    { "unwrapOr",     sps_unwrap_or },

    // the functions of the collections
    { "map",           sps_map },
    { "filter",        sps_filter },
    { "reduce",        sps_reduce },
    { "sqrt",          sps_sqrt },
    { "sin",           sps_sin },
    { "cos",           sps_cos },
    { "tan",           sps_tan },
    { "atan2",         sps_atan2 },
    { "pow",           sps_pow },
    { "floor",         sps_floor },
    { "ceil",          sps_ceil },
    { "round",         sps_round },

    // additional trigonometry
    { "asin",          sps_asin },
    { "acos",          sps_acos },
    { "atan",          sps_atan },
    { "sinh",          sps_sinh },
    { "cosh",          sps_cosh },
    { "tanh",          sps_tanh },

    // logarithms and exponentials
    { "exp",           sps_exp },
    { "exp2",          sps_exp2 },
    { "log",           sps_log },
    { "log10",         sps_log10 },
    { "log2",          sps_log2 },

    // number theory
    { "gcd",           sps_gcd },
    { "lcm",           sps_lcm },
    { "is_prime",      sps_is_prime },
    { "factorial",     sps_factorial },

    // statistics
    { "mean",          sps_mean },
    { "median",        sps_median },

    // constants
    { "tau",           sps_math_tau },
    { "inf",           sps_math_inf },
    { "nan",           sps_math_nan },

    { "random",        sps_random },
    { "random_range",  sps_random_range },

    // formatting
    { "format",        sps_builtin_format },

    // math constants
    { "pi",           sps_math_pi },
    { "e",            sps_math_e },

    // physics
    { "force",        sps_physics_force },
    { "thrust",       sps_physics_thrust },
    { "velocity",     sps_physics_velocity },
    { "calc_time",    sps_physics_calc_time },
    { "distance",     sps_physics_distance },
    { "acceleration", sps_physics_acceleration },

    // geometry
    { "circle_area",         sps_geometry_circle_area },
    { "circle_circumference", sps_geometry_circle_circumference },
    { "sphere_volume",       sps_geometry_sphere_volume },
    { "sphere_surface_area", sps_geometry_sphere_surface_area },
    { "cube_volume",         sps_geometry_cube_volume },
    { "cube_surface_area",   sps_geometry_cube_surface_area },
    { "rectangle_area",      sps_geometry_rectangle_area },
    { "triangle_area",       sps_geometry_triangle_area },
    { "cylinder_volume",     sps_geometry_cylinder_volume },
    { "cylinder_surface_area", sps_geometry_cylinder_surface_area },

    // ASCII art print variants
    { "printBox",        sps_print_box },
    { "printBanner",     sps_print_banner },
    { "printTable",      sps_print_table },
    { "printProgressBar", sps_print_progress_bar },
    { "printTree",       sps_print_tree },
    { "printChart",      sps_print_chart },

    // colored output
    { "printRed",      sps_print_red },
    { "printGreen",    sps_print_green },
    { "printYellow",   sps_print_yellow },
    { "printBlue",     sps_print_blue },
    { "printCyan",     sps_print_cyan },
    { "printMagenta",  sps_print_magenta },
    { "printBold",     sps_print_bold },
    { "printColored",  sps_print_colored },

    // process control (appended: builtin indices are baked into .spc files)
    { "exit",   builtin_exit },
    { "getenv", builtin_getenv },
    { "seed",   sps_seed },

    // game math and random helpers (in the core: standalone scripts need them too)
    { "clamp",           sps_clamp },
    { "lerp",            sps_lerp },
    { "invLerp",         sps_inv_lerp },
    { "remap",           sps_remap },
    { "moveTowards",     sps_move_towards },
    { "move_towards",    sps_move_towards },
    { "wrap",            sps_wrap },
    { "repeat",          sps_repeat },
    { "sign",            sps_sign },
    { "smoothstep",      sps_smoothstep },
    { "pingPong",        sps_ping_pong },
    { "fract",           sps_fract },
    { "degToRad",        sps_deg_to_rad },
    { "deg_to_rad",      sps_deg_to_rad },
    { "radToDeg",        sps_rad_to_deg },
    { "rad_to_deg",      sps_rad_to_deg },
    { "angleLerp",       sps_angle_lerp },
    { "moveTowardsAngle", sps_move_towards_angle },
    { "randfRange",      sps_randf_range },
    { "randf_range",     sps_randf_range },
    { "randChoice",      sps_rand_choice },
    { "rand_choice",     sps_rand_choice },
    { "shuffle",         sps_shuffle },
    { "randomPoint",     sps_random_point },
    { "noise2",          sps_noise2 },
    { "fbm2",            sps_fbm2 },

    // collections
    { "enumerate", sps_enumerate },
    { "any",       sps_any },
    { "all",       sps_all },
    { "reversed",  sps_reversed },
    { "sorted",    sps_sorted },
    { "minBy",     sps_min_by },
    { "maxBy",     sps_max_by },
    { "groupBy",   sps_group_by },
    { "countBy",   sps_count_by },

    // files, paths and encodings
    { "loadJson",           sps_load_json },
    { "load_json",          sps_load_json },
    { "saveJson",           sps_save_json },
    { "save_json",          sps_save_json },
    { "readLines",          sps_read_lines },
    { "read_lines",         sps_read_lines },
    { "pathJoin",           sps_path_join },
    { "path_join",          sps_path_join },
    { "pathDir",            sps_path_dir },
    { "path_dir",           sps_path_dir },
    { "pathName",           sps_path_name },
    { "path_name",          sps_path_name },
    { "pathExt",            sps_path_ext },
    { "path_ext",           sps_path_ext },
    { "isDir",              sps_is_dir },
    { "is_dir",             sps_is_dir },
    { "cwd",                sps_cwd },
    { "listFilesRecursive", sps_list_files_recursive },
    { "hash",               sps_hash },
    { "base64Encode",       sps_base64_encode },
    { "base64_encode",      sps_base64_encode },
    { "base64Decode",       sps_base64_decode },
    { "base64_decode",      sps_base64_decode },
    { "hexEncode",          sps_hex_encode },
    { "hex_encode",         sps_hex_encode },
    { "hexDecode",          sps_hex_decode },
    { "hex_decode",         sps_hex_decode },
    { "next",               builtin_next },
    { "set",                builtin_set },
    { "bytes",              builtin_bytes },
    { "readBytes",          builtin_read_bytes },
    { "read_bytes",         builtin_read_bytes },
    { "writeBytes",         builtin_write_bytes_fn },
    { "write_bytes",        builtin_write_bytes_fn },
    { "appendBytes",        builtin_append_bytes },
    { "append_bytes",       builtin_append_bytes },
};

const int SPS_BUILTIN_COUNT = (int)(sizeof(SPS_BUILTINS) / sizeof(SPS_BUILTINS[0]));
