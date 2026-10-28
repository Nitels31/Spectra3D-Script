// Spectra3D Script - built-in functions
#include "internal/builtins.h"
#include "internal/dict.h"
#include "internal/spslib.h"
#include "internal/vm.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static Value builtin_print(VM* vm, int argc, Value* args, void* user) {
    (void)vm;
    for (int i = 0; i < argc; i++) {
        if (i > 0) fputc(' ', stdout);
        value_write(stdout, args[i]);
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
    vm_runtime_error(vm, 0, "len() is not supported for this type");
    return value_nil();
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
        char* buffer = (char*)malloc(str->len + 1);
        if (!buffer) {
            fprintf(stderr, "sps: out of memory\n");
            exit(1);
        }
        memcpy(buffer, str->chars, str->len);
        buffer[str->len] = '\0';
        char* end = NULL;
        long long parsed = strtoll(buffer, &end, 10);
        free(buffer);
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
        char* buffer = (char*)malloc(str->len + 1);
        if (!buffer) {
            fprintf(stderr, "sps: out of memory\n");
            exit(1);
        }
        memcpy(buffer, str->chars, str->len);
        buffer[str->len] = '\0';
        char* end = NULL;
        double parsed = strtod(buffer, &end);
        free(buffer);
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
        char* buffer = (char*)malloc(str->len + 1);
        if (!buffer) {
            fprintf(stderr, "sps: out of memory\n");
            exit(1);
        }
        memcpy(buffer, str->chars, str->len);
        buffer[str->len] = '\0';
        char* end = NULL;
        double parsed = strtod(buffer, &end);
        free(buffer);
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
    char* buffer = (char*)malloc(capacity);
    if (!buffer) {
        fprintf(stderr, "sps: out of memory\n");
        exit(1);
    }
    int c;
    while ((c = getchar()) != EOF && c != '\n') {
        if (length + 1 >= capacity) {
            capacity *= 2;
            char* grown = (char*)realloc(buffer, capacity);
            if (!grown) {
                free(buffer);
                fprintf(stderr, "sps: out of memory\n");
                exit(1);
            }
            buffer = grown;
        }
        buffer[length++] = (char)c;
    }
    ObjString* result = string_new(vm, buffer, length);
    free(buffer);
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
    if (argc != 1) vm_runtime_error(vm, 0, "min() expects exactly 1 argument");
    ObjList* list = NULL;
    list_of_numbers(vm, args[0], &list);
    if (list->count == 0) vm_runtime_error(vm, 0, "min() of an empty list");
    Value best = list->items[0];
    for (uint32_t i = 1; i < list->count; i++) {
        int cmp = 0;
        if (!values_compare(list->items[i], best, &cmp)) {
            vm_runtime_error(vm, 0, "min() requires comparable values");
        }
        if (cmp < 0) best = list->items[i];
    }
    return best;
}

static Value builtin_max(VM* vm, int argc, Value* args, void* user) {
    if (argc != 1) vm_runtime_error(vm, 0, "max() expects exactly 1 argument");
    ObjList* list = NULL;
    list_of_numbers(vm, args[0], &list);
    if (list->count == 0) vm_runtime_error(vm, 0, "max() of an empty list");
    Value best = list->items[0];
    for (uint32_t i = 1; i < list->count; i++) {
        int cmp = 0;
        if (!values_compare(list->items[i], best, &cmp)) {
            vm_runtime_error(vm, 0, "max() requires comparable values");
        }
        if (cmp > 0) best = list->items[i];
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

    // GUI
    { "gui_window",   sps_gui_window },
    { "gui_button",   sps_gui_button },
    { "gui_label",    sps_gui_label },
    { "gui_input",    sps_gui_input },
    { "gui_show",     sps_gui_show },
    { "gui_poll",     sps_gui_poll },
    { "gui_close",    sps_gui_close },

    // colored output
    { "printRed",      sps_print_red },
    { "printGreen",    sps_print_green },
    { "printYellow",   sps_print_yellow },
    { "printBlue",     sps_print_blue },
    { "printCyan",     sps_print_cyan },
    { "printMagenta",  sps_print_magenta },
    { "printBold",     sps_print_bold },
    { "printColored",  sps_print_colored },
};

const int SPS_BUILTIN_COUNT = (int)(sizeof(SPS_BUILTINS) / sizeof(SPS_BUILTINS[0]));
