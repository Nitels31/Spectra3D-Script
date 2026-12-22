// Spectra3D Script - methods of the built-in types
//
// A method is a native function that receives the receiver as the first
// argument: fn(vm, argc, args) where args[0] is the receiver and
// args[1..argc) are the arguments of the call.

#include "internal/methods.h"
#include "internal/dict.h"
#include "internal/spslib.h"
#include "internal/term.h"
#include "internal/vm.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ------------------------------------------------------------------
// helpers
// ------------------------------------------------------------------

static ObjString* receiver_string(VM* vm, Value receiver, const char* method) {
    if (receiver.type != VAL_STRING) {
        vm_runtime_error(vm, 0, "'%s' expects a string", method);
    }
    return (ObjString*)receiver.as.obj;
}

// Maps a color name to RGB. Returns false when the name is unknown.
static bool color_name_to_rgb(const char* name, int* r, int* g, int* b) {
    if      (strcmp(name, "red")     == 0) { *r = 255; *g = 0;   *b = 0;   return true; }
    else if (strcmp(name, "green")   == 0) { *r = 0;   *g = 255; *b = 0;   return true; }
    else if (strcmp(name, "blue")    == 0) { *r = 0;   *g = 0;   *b = 255; return true; }
    else if (strcmp(name, "yellow")  == 0) { *r = 255; *g = 255; *b = 0;   return true; }
    else if (strcmp(name, "magenta") == 0) { *r = 255; *g = 0;   *b = 255; return true; }
    else if (strcmp(name, "cyan")    == 0) { *r = 0;   *g = 255; *b = 255; return true; }
    else if (strcmp(name, "white")   == 0) { *r = 255; *g = 255; *b = 255; return true; }
    else if (strcmp(name, "black")   == 0) { *r = 0;   *g = 0;   *b = 0;   return true; }
    else if (strcmp(name, "orange")  == 0) { *r = 255; *g = 165; *b = 0;   return true; }
    else if (strcmp(name, "purple")  == 0) { *r = 128; *g = 0;   *b = 128; return true; }
    else if (strcmp(name, "pink")    == 0) { *r = 255; *g = 192; *b = 203; return true; }
    else if (strcmp(name, "gray")    == 0) { *r = 128; *g = 128; *b = 128; return true; }
    else if (strcmp(name, "grey")    == 0) { *r = 128; *g = 128; *b = 128; return true; }
    return false;
}

// Resolves a single color argument: either a color name string ("red") or a
// HEX string ("#FF0000", "FF0000", "#F00"). Returns false on failure.
static bool resolve_color_arg(VM* vm, Value arg, const char* method, int* r, int* g, int* b) {
    if (arg.type != VAL_STRING) return false;
    const char* text = ((ObjString*)arg.as.obj)->chars;
    if (color_name_to_rgb(text, r, g, b)) return true;
    return parse_hex_color(text, r, g, b);
}

static ObjList* receiver_list(VM* vm, Value receiver, const char* method) {
    if (receiver.type != VAL_LIST) {
        vm_runtime_error(vm, 0, "'%s' expects a list", method);
    }
    return (ObjList*)receiver.as.obj;
}

static ObjDict* receiver_dict(VM* vm, Value receiver, const char* method) {
    if (receiver.type != VAL_DICT) {
        vm_runtime_error(vm, 0, "'%s' expects a dictionary", method);
    }
    return (ObjDict*)receiver.as.obj;
}

static ObjSet* receiver_set(VM* vm, Value receiver, const char* method) {
    if (receiver.type != VAL_SET) {
        vm_runtime_error(vm, 0, "'%s' expects a set", method);
    }
    return (ObjSet*)receiver.as.obj;
}

static ObjBytes* receiver_bytes(VM* vm, Value receiver, const char* method) {
    if (receiver.type != VAL_BYTES) {
        vm_runtime_error(vm, 0, "'%s' expects bytes", method);
    }
    return (ObjBytes*)receiver.as.obj;
}

// ------------------------------------------------------------------
// string methods
// ------------------------------------------------------------------

// Decodes one UTF-8 code point at *pos and advances it. Invalid bytes are
// returned as is (one byte), so the callers never lose data.
static uint32_t utf8_decode_at(const char* s, uint32_t len, uint32_t* pos) {
    unsigned char c = (unsigned char)s[*pos];
    if (c < 0x80) { (*pos)++; return c; }
    if ((c & 0xE0) == 0xC0 && *pos + 1 < len) {
        uint32_t cp = ((uint32_t)(c & 0x1F) << 6) | ((unsigned char)s[*pos + 1] & 0x3F);
        *pos += 2;
        return cp;
    }
    if ((c & 0xF0) == 0xE0 && *pos + 2 < len) {
        uint32_t cp = ((uint32_t)(c & 0x0F) << 12) |
                      ((uint32_t)((unsigned char)s[*pos + 1] & 0x3F) << 6) |
                      ((unsigned char)s[*pos + 2] & 0x3F);
        *pos += 3;
        return cp;
    }
    if ((c & 0xF8) == 0xF0 && *pos + 3 < len) {
        uint32_t cp = ((uint32_t)(c & 0x07) << 18) |
                      ((uint32_t)((unsigned char)s[*pos + 1] & 0x3F) << 12) |
                      ((uint32_t)((unsigned char)s[*pos + 2] & 0x3F) << 6) |
                      ((unsigned char)s[*pos + 3] & 0x3F);
        *pos += 4;
        return cp;
    }
    (*pos)++;
    return c;
}

static uint32_t utf8_encode_at(uint32_t cp, char* out) {
    if (cp < 0x80) { out[0] = (char)cp; return 1; }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

static uint32_t cp_to_lower(uint32_t c) {
    if (c >= 'A' && c <= 'Z') return c + 32;
    // Latin-1: À-Þ -> à-þ (× stays)
    if (c >= 0xC0 && c <= 0xDE && c != 0xD7) return c + 32;
    if (c == 0x178) return 0xFF; // Ÿ -> ÿ
    // Cyrillic: А-Я -> а-я
    if (c >= 0x410 && c <= 0x42F) return c + 32;
    // Cyrillic supplement: Ѐ-ӿ -> paired lower case
    if (c >= 0x400 && c <= 0x40F) return c + 0x50;
    if (c >= 0x460 && c <= 0x4FF && (c & 1) == 0) return c + 1;
    return c;
}

static uint32_t cp_to_upper(uint32_t c) {
    if (c >= 'a' && c <= 'z') return c - 32;
    if (c >= 0xE0 && c <= 0xFE && c != 0xF7) return c - 32;
    if (c == 0xFF) return 0x178;
    if (c >= 0x430 && c <= 0x44F) return c - 32;
    if (c >= 0x450 && c <= 0x45F) return c - 0x50;
    if (c >= 0x461 && c <= 0x4FF && (c & 1) == 1) return c - 1;
    return c;
}

static bool cp_is_space(uint32_t c) {
    if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f') return true;
    switch (c) {
        case 0x0085: case 0x00A0: case 0x1680: case 0x2028:
        case 0x2029: case 0x202F: case 0x205F: case 0x3000:
            return true;
        default: break;
    }
    return c >= 0x2000 && c <= 0x200A;
}

static Value string_change_case(VM* vm, Value receiver, const char* name, bool to_lower) {
    ObjString* str = receiver_string(vm, receiver, name);
    uint32_t capacity = str->len * 4 + 1;
    char* buffer = (char*)mem_alloc(&vm->mem, capacity);
    uint32_t out = 0;
    uint32_t pos = 0;
    while (pos < str->len) {
        uint32_t cp = utf8_decode_at(str->chars, str->len, &pos);
        cp = to_lower ? cp_to_lower(cp) : cp_to_upper(cp);
        out += utf8_encode_at(cp, buffer + out);
    }
    ObjString* result = string_new(vm, buffer, out);
    mem_free(&vm->mem, buffer);
    return value_obj(&result->obj);
}

static Value string_upper(VM* vm, int argc, Value* args, void* user) {
    (void)argc; (void)user;
    return string_change_case(vm, args[0], "upper", false);
}

static Value string_lower(VM* vm, int argc, Value* args, void* user) {
    (void)argc; (void)user;
    return string_change_case(vm, args[0], "lower", true);
}

// Finds the start of the code point that ends at byte index 'end'.
static uint32_t prev_cp_start(const char* s, uint32_t end) {
    uint32_t start = end - 1;
    while (start > 0 && ((unsigned char)s[start] & 0xC0) == 0x80) start--;
    return start;
}

static Value string_strip_range(VM* vm, Value receiver, const char* name, bool left, bool right) {
    ObjString* str = receiver_string(vm, receiver, name);
    uint32_t start = 0;
    uint32_t end = str->len;
    if (left) {
        while (start < end) {
            uint32_t pos = start;
            uint32_t cp = utf8_decode_at(str->chars, str->len, &pos);
            if (!cp_is_space(cp)) break;
            start = pos;
        }
    }
    if (right) {
        while (end > start) {
            uint32_t cp_start = prev_cp_start(str->chars, end);
            uint32_t pos = cp_start;
            uint32_t cp = utf8_decode_at(str->chars, str->len, &pos);
            if (pos != end || !cp_is_space(cp)) break;
            end = cp_start;
        }
    }
    return value_obj(&string_new(vm, str->chars + start, end - start)->obj);
}

static Value string_strip(VM* vm, int argc, Value* args, void* user) {
    (void)argc; (void)user;
    return string_strip_range(vm, args[0], "strip", true, true);
}

static Value string_lstrip(VM* vm, int argc, Value* args, void* user) {
    (void)argc; (void)user;
    return string_strip_range(vm, args[0], "lstrip", true, false);
}

static Value string_rstrip(VM* vm, int argc, Value* args, void* user) {
    (void)argc; (void)user;
    return string_strip_range(vm, args[0], "rstrip", false, true);
}

static Value string_title(VM* vm, int argc, Value* args, void* user) {
    (void)argc; (void)user;
    ObjString* str = receiver_string(vm, args[0], "title");
    char* buffer = (char*)mem_alloc(&vm->mem, str->len + 1);
    bool word_start = true;
    for (uint32_t i = 0; i < str->len; i++) {
        unsigned char c = (unsigned char)str->chars[i];
        bool alpha = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        if (word_start && c >= 'a' && c <= 'z') c = (unsigned char)(c - 'a' + 'A');
        else if (!word_start && c >= 'A' && c <= 'Z') c = (unsigned char)(c - 'A' + 'a');
        buffer[i] = (char)c;
        word_start = !alpha;
    }
    ObjString* result = string_new(vm, buffer, str->len);
    mem_free(&vm->mem, buffer);
    return value_obj(&result->obj);
}

static Value string_capitalize(VM* vm, int argc, Value* args, void* user) {
    (void)argc; (void)user;
    ObjString* str = receiver_string(vm, args[0], "capitalize");
    char* buffer = (char*)mem_alloc(&vm->mem, str->len + 1);
    for (uint32_t i = 0; i < str->len; i++) {
        unsigned char c = (unsigned char)str->chars[i];
        if (i == 0 && c >= 'a' && c <= 'z') c = (unsigned char)(c - 'a' + 'A');
        else if (i > 0 && c >= 'A' && c <= 'Z') c = (unsigned char)(c - 'A' + 'a');
        buffer[i] = (char)c;
    }
    ObjString* result = string_new(vm, buffer, str->len);
    mem_free(&vm->mem, buffer);
    return value_obj(&result->obj);
}

static Value string_splitlines(VM* vm, int argc, Value* args, void* user) {
    (void)argc; (void)user;
    ObjString* str = receiver_string(vm, args[0], "splitlines");
    ObjList* list = list_new(vm);
    uint32_t start = 0;
    for (uint32_t i = 0; i <= str->len; i++) {
        if (i == str->len || str->chars[i] == '\n') {
            if (i == str->len && start == str->len) break;
            uint32_t end = i;
            if (end > start && str->chars[end - 1] == '\r') end--;
            list_push(vm, list, value_obj(&string_new(vm, str->chars + start, end - start)->obj));
            start = i + 1;
        }
    }
    return value_obj(&list->obj);
}

static Value string_split(VM* vm, int argc, Value* args, void* user) {
    if (argc < 2) vm_runtime_error(vm, 0, "'split' expects 1 argument");
    ObjString* str = receiver_string(vm, args[0], "split");
    ObjString* separator = receiver_string(vm, args[1], "split");
    if (separator->len == 0) vm_runtime_error(vm, 0, "'split' separator must not be empty");

    ObjList* list = list_new(vm);
    uint32_t start = 0;
    for (uint32_t i = 0; i + separator->len <= str->len;) {
        if (memcmp(str->chars + i, separator->chars, separator->len) == 0) {
            ObjString* part = string_new(vm, str->chars + start, i - start);
            list_push(vm, list, value_obj(&part->obj));
            i += separator->len;
            start = i;
            continue;
        }
        i++;
    }
    ObjString* tail = string_new(vm, str->chars + start, str->len - start);
    list_push(vm, list, value_obj(&tail->obj));
    return value_obj(&list->obj);
}

static Value string_replace(VM* vm, int argc, Value* args, void* user) {
    if (argc < 3) vm_runtime_error(vm, 0, "'replace' expects 2 arguments");
    ObjString* str = receiver_string(vm, args[0], "replace");
    ObjString* from = receiver_string(vm, args[1], "replace");
    ObjString* to = receiver_string(vm, args[2], "replace");
    if (from->len == 0) vm_runtime_error(vm, 0, "'replace' pattern must not be empty");

    size_t capacity = str->len + 1;
    char* buffer = (char*)mem_alloc(&vm->mem, capacity);
    size_t length = 0;
    for (uint32_t i = 0; i < str->len;) {
        if (i + from->len <= str->len && memcmp(str->chars + i, from->chars, from->len) == 0) {
            memcpy(buffer + length, to->chars, to->len);
            length += to->len;
            i += from->len;
            continue;
        }
        buffer[length++] = str->chars[i++];
    }
    ObjString* result = string_new(vm, buffer, length);
    mem_free(&vm->mem, buffer);
    return value_obj(&result->obj);
}

static Value string_find(VM* vm, int argc, Value* args, void* user) {
    if (argc < 2) vm_runtime_error(vm, 0, "'find' expects 1 argument");
    ObjString* str = receiver_string(vm, args[0], "find");
    ObjString* needle = receiver_string(vm, args[1], "find");
    if (needle->len == 0) return value_int(0);
    for (uint32_t i = 0; i + needle->len <= str->len; i++) {
        if (memcmp(str->chars + i, needle->chars, needle->len) == 0) {
            return value_int((int64_t)i);
        }
    }
    return value_int(-1);
}

static Value string_startswith(VM* vm, int argc, Value* args, void* user) {
    if (argc < 2) vm_runtime_error(vm, 0, "'startswith' expects 1 argument");
    ObjString* str = receiver_string(vm, args[0], "startswith");
    ObjString* prefix = receiver_string(vm, args[1], "startswith");
    if (prefix->len > str->len) return value_bool(false);
    return value_bool(memcmp(str->chars, prefix->chars, prefix->len) == 0);
}

static Value string_endswith(VM* vm, int argc, Value* args, void* user) {
    if (argc < 2) vm_runtime_error(vm, 0, "'endswith' expects 1 argument");
    ObjString* str = receiver_string(vm, args[0], "endswith");
    ObjString* suffix = receiver_string(vm, args[1], "endswith");
    if (suffix->len > str->len) return value_bool(false);
    return value_bool(memcmp(str->chars + str->len - suffix->len, suffix->chars, suffix->len) == 0);
}

static Value string_contains(VM* vm, int argc, Value* args, void* user) {
    if (argc < 2) vm_runtime_error(vm, 0, "'contains' expects 1 argument");
    ObjString* str = receiver_string(vm, args[0], "contains");
    ObjString* needle = receiver_string(vm, args[1], "contains");
    if (needle->len == 0) return value_bool(true);
    for (uint32_t i = 0; i + needle->len <= str->len; i++) {
        if (memcmp(str->chars + i, needle->chars, needle->len) == 0) {
            return value_bool(true);
        }
    }
    return value_bool(false);
}

static Value string_count(VM* vm, int argc, Value* args, void* user) {
    if (argc < 2) vm_runtime_error(vm, 0, "'count' expects 1 argument");
    ObjString* str = receiver_string(vm, args[0], "count");
    ObjString* needle = receiver_string(vm, args[1], "count");
    if (needle->len == 0) return value_int(0);
    int64_t count = 0;
    for (uint32_t i = 0; i + needle->len <= str->len;) {
        if (memcmp(str->chars + i, needle->chars, needle->len) == 0) {
            count++;
            i += needle->len;
            continue;
        }
        i++;
    }
    return value_int(count);
}

static Value string_isdigit(VM* vm, int argc, Value* args, void* user) {
    (void)argc;
    ObjString* str = receiver_string(vm, args[0], "isdigit");
    if (str->len == 0) return value_bool(false);
    for (uint32_t i = 0; i < str->len; i++) {
        if (str->chars[i] < '0' || str->chars[i] > '9') return value_bool(false);
    }
    return value_bool(true);
}

static Value string_isalpha(VM* vm, int argc, Value* args, void* user) {
    (void)argc;
    ObjString* str = receiver_string(vm, args[0], "isalpha");
    if (str->len == 0) return value_bool(false);
    for (uint32_t i = 0; i < str->len; i++) {
        char c = str->chars[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) return value_bool(false);
    }
    return value_bool(true);
}

static Value string_isspace(VM* vm, int argc, Value* args, void* user) {
    (void)argc;
    ObjString* str = receiver_string(vm, args[0], "isspace");
    if (str->len == 0) return value_bool(false);
    for (uint32_t i = 0; i < str->len; i++) {
        char c = str->chars[i];
        if (c != ' ' && c != '\t' && c != '\n' && c != '\r') return value_bool(false);
    }
    return value_bool(true);
}

static Value string_color(VM* vm, int argc, Value* args, void* user) {
    ObjString* str = receiver_string(vm, args[0], "color");
    int r = 255, g = 255, b = 255;
    if (argc == 2 && args[1].type == VAL_STRING) {
        if (!resolve_color_arg(vm, args[1], "color", &r, &g, &b)) {
            vm_runtime_error(vm, 0, "'color' unknown color name or invalid HEX: '%s'",
                             ((ObjString*)args[1].as.obj)->chars);
        }
    } else {
        if (argc < 4) vm_runtime_error(vm, 0, "'color' expects 3 arguments (r, g, b) or 1 color/HEX string");
        r = (int)arg_number(vm, args[1], "color");
        g = (int)arg_number(vm, args[2], "color");
        b = (int)arg_number(vm, args[3], "color");
    }
    if (r < 0) r = 0;
    if (r > 255) r = 255;
    if (g < 0) g = 0;
    if (g > 255) g = 255;
    if (b < 0) b = 0;
    if (b > 255) b = 255;
    // Colors are emitted only to a terminal (see term.h): when stdout is
    // piped/captured the string stays plain, exactly like printRed() & co.
    // The color argument above is still validated either way.
    if (!term_is_tty(stdout)) return value_obj(&str->obj);
    char buffer[64];
    int n = snprintf(buffer, sizeof(buffer), "\x1b[38;2;%d;%d;%dm", r, g, b);
    size_t total = (size_t)n + str->len + 4;
    char* result = (char*)mem_alloc(&vm->mem, total + 1);
    memcpy(result, buffer, (size_t)n);
    memcpy(result + n, str->chars, str->len);
    memcpy(result + n + str->len, "\x1b[0m", 4);
    result[total] = '\0';
    ObjString* out = string_new(vm, result, (int)total);
    mem_free(&vm->mem, result);
    return value_obj(&out->obj);
}

static Value number_color(VM* vm, int argc, Value* args, void* user) {
    Value receiver = args[0];
    ObjString* str = string_from_value(vm, receiver);
    int r = 255, g = 255, b = 255;
    if (argc == 2 && args[1].type == VAL_STRING) {
        if (!resolve_color_arg(vm, args[1], "color", &r, &g, &b)) {
            vm_runtime_error(vm, 0, "'color' unknown color name or invalid HEX: '%s'",
                             ((ObjString*)args[1].as.obj)->chars);
        }
    } else {
        if (argc < 4) vm_runtime_error(vm, 0, "'color' expects 3 arguments (r, g, b) or 1 color/HEX string");
        r = (int)arg_number(vm, args[1], "color");
        g = (int)arg_number(vm, args[2], "color");
        b = (int)arg_number(vm, args[3], "color");
    }
    if (r < 0) r = 0;
    if (r > 255) r = 255;
    if (g < 0) g = 0;
    if (g > 255) g = 255;
    if (b < 0) b = 0;
    if (b > 255) b = 255;
    // Colors are emitted only to a terminal (see term.h): when stdout is
    // piped/captured the string stays plain, exactly like printRed() & co.
    // The color argument above is still validated either way.
    if (!term_is_tty(stdout)) return value_obj(&str->obj);
    char buffer[64];
    int n = snprintf(buffer, sizeof(buffer), "\x1b[38;2;%d;%d;%dm", r, g, b);
    size_t total = (size_t)n + str->len + 4;
    char* result = (char*)mem_alloc(&vm->mem, total + 1);
    memcpy(result, buffer, (size_t)n);
    memcpy(result + n, str->chars, str->len);
    memcpy(result + n + str->len, "\x1b[0m", 4);
    result[total] = '\0';
    ObjString* out = string_new(vm, result, (int)total);
    mem_free(&vm->mem, result);
    return value_obj(&out->obj);
}

// The method "length()" of the strings, the lists and the dictionaries.
static Value string_length(VM* vm, int argc, Value* args, void* user) {
    (void)argc;
    (void)user;
    ObjString* str = receiver_string(vm, args[0], "length");
    return value_int(str->len);
}

static Value list_length(VM* vm, int argc, Value* args, void* user) {
    (void)argc;
    (void)user;
    ObjList* list = receiver_list(vm, args[0], "length");
    return value_int((int64_t)list->count);
}

static Value dict_length(VM* vm, int argc, Value* args, void* user) {
    (void)argc;
    (void)user;
    ObjDict* dict = receiver_dict(vm, args[0], "length");
    return value_int((int64_t)dict->count);
}

// ------------------------------------------------------------------
// list methods
// ------------------------------------------------------------------

static Value list_append(VM* vm, int argc, Value* args, void* user) {
    if (argc < 2) vm_runtime_error(vm, 0, "'append' expects 1 argument");
    ObjList* list = receiver_list(vm, args[0], "append");
    list_push(vm, list, args[1]);
    return value_nil();
}

static Value list_pop(VM* vm, int argc, Value* args, void* user) {
    (void)argc;
    ObjList* list = receiver_list(vm, args[0], "pop");
    if (list->count == 0) vm_runtime_error(vm, 0, "'pop' on an empty list");
    Value result = list->items[--list->count];
    return result;
}

static Value list_insert(VM* vm, int argc, Value* args, void* user) {
    if (argc < 3) vm_runtime_error(vm, 0, "'insert' expects 2 arguments");
    ObjList* list = receiver_list(vm, args[0], "insert");
    if (args[1].type != VAL_INT) vm_runtime_error(vm, 0, "'insert' index must be an integer");
    int64_t position = args[1].as.integer;
    if (position < 0) position += (int64_t)list->count;
    if (position < 0 || position > (int64_t)list->count) {
        vm_runtime_error(vm, 0, "'insert' index out of range");
    }
    list_push(vm, list, value_nil());
    for (int64_t i = (int64_t)list->count - 1; i > position; i--) {
        list->items[i] = list->items[i - 1];
    }
    list->items[position] = args[2];
    return value_nil();
}

static Value list_remove(VM* vm, int argc, Value* args, void* user) {
    if (argc < 2) vm_runtime_error(vm, 0, "'remove' expects 1 argument");
    ObjList* list = receiver_list(vm, args[0], "remove");
    for (uint32_t i = 0; i < list->count; i++) {
        if (values_equal(list->items[i], args[1])) {
            for (uint32_t j = i; j + 1 < list->count; j++) {
                list->items[j] = list->items[j + 1];
            }
            list->count--;
            return value_nil();
        }
    }
    vm_runtime_error(vm, 0, "'remove': value not found");
    return value_nil();
}

static Value list_index(VM* vm, int argc, Value* args, void* user) {
    if (argc < 2) vm_runtime_error(vm, 0, "'index' expects 1 argument");
    ObjList* list = receiver_list(vm, args[0], "index");
    for (uint32_t i = 0; i < list->count; i++) {
        if (values_equal(list->items[i], args[1])) return value_int((int64_t)i);
    }
    return value_int(-1);
}

static Value list_count(VM* vm, int argc, Value* args, void* user) {
    if (argc < 2) vm_runtime_error(vm, 0, "'count' expects 1 argument");
    ObjList* list = receiver_list(vm, args[0], "count");
    int64_t count = 0;
    for (uint32_t i = 0; i < list->count; i++) {
        if (values_equal(list->items[i], args[1])) count++;
    }
    return value_int(count);
}

static Value list_contains(VM* vm, int argc, Value* args, void* user) {
    if (argc < 2) vm_runtime_error(vm, 0, "'contains' expects 1 argument");
    ObjList* list = receiver_list(vm, args[0], "contains");
    for (uint32_t i = 0; i < list->count; i++) {
        if (values_equal(list->items[i], args[1])) return value_bool(true);
    }
    return value_bool(false);
}

static Value list_reverse(VM* vm, int argc, Value* args, void* user) {
    (void)argc;
    ObjList* list = receiver_list(vm, args[0], "reverse");
    for (uint32_t i = 0, j = list->count ? list->count - 1 : 0; i < j; i++, j--) {
        Value tmp = list->items[i];
        list->items[i] = list->items[j];
        list->items[j] = tmp;
    }
    return value_nil();
}

static int compare_values(const void* a, const void* b) {
    Value x = *(const Value*)a;
    Value y = *(const Value*)b;
    int result = 0;
    if (!values_compare(x, y, &result)) return 0;
    return result;
}

static Value list_sort(VM* vm, int argc, Value* args, void* user) {
    (void)user;
    ObjList* list = receiver_list(vm, args[0], "sort");
    // optional arguments: a key function and/or a reverse bool, in any order:
    // sort(), sort(reverse), sort(fn), sort(fn, true)
    Value fn = value_nil();
    bool have_fn = false;
    bool reverse = false;
    for (int i = 1; i < argc; i++) {
        if (args[i].type == VAL_BOOL) reverse = args[i].as.boolean;
        else if (args[i].type == VAL_CLOSURE || args[i].type == VAL_NATIVE) { fn = args[i]; have_fn = true; }
        else vm_runtime_error(vm, 0, "'sort' expects a function and/or a bool");
    }
    if (list->count > 1) {
        if (have_fn) {
            // insertion sort by computed keys (the same approach as sortBy)
            uint32_t count = list->count;
            Value* keys = (Value*)mem_alloc(&vm->mem, sizeof(Value) * count);
            for (uint32_t i = 0; i < count; i++) {
                if (!vm_call_value(vm, fn, 1, &list->items[i], &keys[i])) {
                    mem_free(&vm->mem, keys);
                    vm_runtime_error(vm, 0, "the key function of 'sort' failed");
                }
            }
            for (uint32_t i = 1; i < count; i++) {
                Value item = list->items[i];
                Value key = keys[i];
                uint32_t j = i;
                while (j > 0) {
                    int cmp = 0;
                    if (!values_compare(keys[j - 1], key, &cmp) || cmp <= 0) break;
                    list->items[j] = list->items[j - 1];
                    keys[j] = keys[j - 1];
                    j--;
                }
                list->items[j] = item;
                keys[j] = key;
            }
            mem_free(&vm->mem, keys);
        } else {
            qsort(list->items, list->count, sizeof(Value), compare_values);
        }
        if (reverse) {
            for (uint32_t i = 0, j = list->count - 1; i < j; i++, j--) {
                Value tmp = list->items[i];
                list->items[i] = list->items[j];
                list->items[j] = tmp;
            }
        }
    }
    return value_nil();
}

static Value list_extend(VM* vm, int argc, Value* args, void* user) {
    (void)user;
    if (argc < 2) vm_runtime_error(vm, 0, "'extend' expects 1 argument");
    ObjList* list = receiver_list(vm, args[0], "extend");
    ObjList* other = receiver_list(vm, args[1], "extend");
    uint32_t count = other->count; // snapshot: extend(self) doubles the list once
    for (uint32_t i = 0; i < count; i++) list_push(vm, list, other->items[i]);
    return value_nil();
}

static Value list_copy(VM* vm, int argc, Value* args, void* user) {
    (void)argc; (void)user;
    ObjList* list = receiver_list(vm, args[0], "copy");
    ObjList* copy = list_new(vm);
    for (uint32_t i = 0; i < list->count; i++) list_push(vm, copy, list->items[i]);
    return value_obj(&copy->obj);
}

static Value list_clear(VM* vm, int argc, Value* args, void* user) {
    (void)argc;
    ObjList* list = receiver_list(vm, args[0], "clear");
    list->count = 0;
    return value_nil();
}

static Value list_join(VM* vm, int argc, Value* args, void* user) {
    if (argc < 2) vm_runtime_error(vm, 0, "'join' expects 1 argument");
    ObjList* list = receiver_list(vm, args[0], "join");
    ObjString* separator = receiver_string(vm, args[1], "join");

    size_t capacity = 16;
    char* buffer = (char*)mem_alloc(&vm->mem, capacity);
    size_t length = 0;
    for (uint32_t i = 0; i < list->count; i++) {
        if (list->items[i].type != VAL_STRING) {
            mem_free(&vm->mem, buffer);
            vm_runtime_error(vm, 0, "'join' expects a list of strings");
        }
        ObjString* item = (ObjString*)list->items[i].as.obj;
        while (length + item->len + separator->len + 1 > capacity) {
            capacity *= 2;
            char* grown = (char*)mem_realloc(&vm->mem, buffer, capacity);
            buffer = grown;
        }
        memcpy(buffer + length, item->chars, item->len);
        length += item->len;
        if (i + 1 < list->count) {
            memcpy(buffer + length, separator->chars, separator->len);
            length += separator->len;
        }
    }
    ObjString* result = string_new(vm, buffer, length);
    mem_free(&vm->mem, buffer);
    return value_obj(&result->obj);
}

// ------------------------------------------------------------------
// dictionary methods
// ------------------------------------------------------------------

static Value method_dict_get(VM* vm, int argc, Value* args, void* user) {
    if (argc < 2) vm_runtime_error(vm, 0, "'get' expects 1 argument");
    ObjDict* dict = receiver_dict(vm, args[0], "get");
    Value value;
    if (dict_get(dict, args[1], &value)) return value;
    if (argc >= 3) return args[2];
    return value_nil();
}

static Value method_dict_has(VM* vm, int argc, Value* args, void* user) {
    if (argc < 2) vm_runtime_error(vm, 0, "'has' expects 1 argument");
    ObjDict* dict = receiver_dict(vm, args[0], "has");
    Value value;
    return value_bool(dict_get(dict, args[1], &value));
}

static Value method_dict_remove(VM* vm, int argc, Value* args, void* user) {
    if (argc < 2) vm_runtime_error(vm, 0, "'remove' expects 1 argument");
    ObjDict* dict = receiver_dict(vm, args[0], "remove");
    Value removed;
    if (!dict_get(dict, args[1], &removed)) return value_nil();
    dict_remove(dict, args[1]);
    return removed;
}

static Value method_dict_keys(VM* vm, int argc, Value* args, void* user) {
    (void)argc;
    ObjDict* dict = receiver_dict(vm, args[0], "keys");
    ObjList* list = list_new(vm);
    for (uint32_t i = 0; i < dict->capacity; i++) {
        if (dict->entries[i].state == 1) list_push(vm, list, dict->entries[i].key);
    }
    return value_obj(&list->obj);
}

static Value method_dict_values(VM* vm, int argc, Value* args, void* user) {
    (void)argc;
    ObjDict* dict = receiver_dict(vm, args[0], "values");
    ObjList* list = list_new(vm);
    for (uint32_t i = 0; i < dict->capacity; i++) {
        if (dict->entries[i].state == 1) list_push(vm, list, dict->entries[i].value);
    }
    return value_obj(&list->obj);
}

static Value method_dict_items(VM* vm, int argc, Value* args, void* user) {
    (void)argc;
    ObjDict* dict = receiver_dict(vm, args[0], "items");
    ObjList* list = list_new(vm);
    for (uint32_t i = 0; i < dict->capacity; i++) {
        if (dict->entries[i].state != 1) continue;
        ObjList* pair = list_new(vm);
        list_push(vm, pair, dict->entries[i].key);
        list_push(vm, pair, dict->entries[i].value);
        list_push(vm, list, value_obj(&pair->obj));
    }
    return value_obj(&list->obj);
}

static Value method_dict_clear(VM* vm, int argc, Value* args, void* user) {
    (void)argc;
    ObjDict* dict = receiver_dict(vm, args[0], "clear");
    dict_clear(dict);
    return value_nil();
}

static Value method_dict_update(VM* vm, int argc, Value* args, void* user) {
    (void)user;
    if (argc < 2) vm_runtime_error(vm, 0, "'update' expects 1 argument");
    ObjDict* dict = receiver_dict(vm, args[0], "update");
    ObjDict* other = receiver_dict(vm, args[1], "update");
    // snapshot the pairs first: update(self) must stay safe
    ObjList* keys = list_new(vm);
    ObjList* values = list_new(vm);
    for (uint32_t i = 0; i < other->capacity; i++) {
        if (other->entries[i].state != 1) continue;
        list_push(vm, keys, other->entries[i].key);
        list_push(vm, values, other->entries[i].value);
    }
    for (uint32_t i = 0; i < keys->count; i++) dict_set(vm, dict, keys->items[i], values->items[i]);
    return value_nil();
}

static Value method_dict_setdefault(VM* vm, int argc, Value* args, void* user) {
    if (argc < 2) vm_runtime_error(vm, 0, "'setdefault' expects 1 or 2 arguments");
    ObjDict* dict = receiver_dict(vm, args[0], "setdefault");
    Value value;
    if (dict_get(dict, args[1], &value)) return value;
    value = argc >= 3 ? args[2] : value_nil();
    dict_set(vm, dict, args[1], value);
    return value;
}

static Value method_dict_pop(VM* vm, int argc, Value* args, void* user) {
    if (argc < 2) vm_runtime_error(vm, 0, "'pop' expects 1 or 2 arguments");
    ObjDict* dict = receiver_dict(vm, args[0], "pop");
    Value removed;
    if (!dict_get(dict, args[1], &removed)) return argc >= 3 ? args[2] : value_nil();
    dict_remove(dict, args[1]);
    return removed;
}

static Value method_dict_copy(VM* vm, int argc, Value* args, void* user) {
    (void)argc; (void)user;
    ObjDict* dict = receiver_dict(vm, args[0], "copy");
    ObjDict* copy = dict_new(vm);
    for (uint32_t i = 0; i < dict->capacity; i++) {
        if (dict->entries[i].state != 1) continue;
        dict_set(vm, copy, dict->entries[i].key, dict->entries[i].value);
    }
    return value_obj(&copy->obj);
}

// ------------------------------------------------------------------
// set and bytes methods
// ------------------------------------------------------------------

static Value method_set_add(VM* vm, int argc, Value* args, void* user) {
    (void)user;
    if (argc < 2) vm_runtime_error(vm, 0, "'add' expects 1 argument");
    ObjSet* set = receiver_set(vm, args[0], "add");
    bool inserted = set_add(vm, set, args[1]);
    return value_bool(inserted);
}

static Value set_remove_method(VM* vm, int argc, Value* args, void* user) {
    (void)user;
    if (argc < 2) vm_runtime_error(vm, 0, "'remove' expects 1 argument");
    ObjSet* set = receiver_set(vm, args[0], "remove");
    return value_bool(dict_remove(set->dict, args[1]));
}

static Value set_has(VM* vm, int argc, Value* args, void* user) {
    (void)user;
    if (argc < 2) vm_runtime_error(vm, 0, "'has' expects 1 argument");
    return value_bool(set_contains(receiver_set(vm, args[0], "has"), args[1]));
}

static Value set_clear(VM* vm, int argc, Value* args, void* user) {
    (void)argc; (void)user;
    dict_clear(receiver_set(vm, args[0], "clear")->dict);
    return value_nil();
}

static Value set_length(VM* vm, int argc, Value* args, void* user) {
    (void)argc; (void)user;
    return value_int(receiver_set(vm, args[0], "length")->dict->count);
}

static Value set_copy(VM* vm, int argc, Value* args, void* user) {
    (void)argc; (void)user;
    ObjSet* set = receiver_set(vm, args[0], "copy");
    ObjSet* copy = set_new(vm);
    for (uint32_t i = 0; i < set->dict->capacity; i++) {
        if (set->dict->entries[i].state == 1) {
            dict_set(vm, copy->dict, set->dict->entries[i].key, value_nil());
        }
    }
    return value_obj(&copy->obj);
}

static Value set_union(VM* vm, int argc, Value* args, void* user) {
    (void)user;
    if (argc < 2) vm_runtime_error(vm, 0, "'union' expects 1 argument");
    ObjSet* left = receiver_set(vm, args[0], "union");
    ObjSet* right = receiver_set(vm, args[1], "union");
    ObjSet* result = set_new(vm);
    for (uint32_t i = 0; i < left->dict->capacity; i++) {
        if (left->dict->entries[i].state == 1) dict_set(vm, result->dict, left->dict->entries[i].key, value_nil());
    }
    for (uint32_t i = 0; i < right->dict->capacity; i++) {
        if (right->dict->entries[i].state == 1) dict_set(vm, result->dict, right->dict->entries[i].key, value_nil());
    }
    return value_obj(&result->obj);
}

static Value set_intersection(VM* vm, int argc, Value* args, void* user) {
    (void)user;
    if (argc < 2) vm_runtime_error(vm, 0, "'intersection' expects 1 argument");
    ObjSet* left = receiver_set(vm, args[0], "intersection");
    ObjSet* right = receiver_set(vm, args[1], "intersection");
    ObjSet* result = set_new(vm);
    for (uint32_t i = 0; i < left->dict->capacity; i++) {
        if (left->dict->entries[i].state != 1) continue;
        if (dict_get(right->dict, left->dict->entries[i].key, NULL)) {
            dict_set(vm, result->dict, left->dict->entries[i].key, value_nil());
        }
    }
    return value_obj(&result->obj);
}

static Value set_difference(VM* vm, int argc, Value* args, void* user) {
    (void)user;
    if (argc < 2) vm_runtime_error(vm, 0, "'difference' expects 1 argument");
    ObjSet* left = receiver_set(vm, args[0], "difference");
    ObjSet* right = receiver_set(vm, args[1], "difference");
    ObjSet* result = set_new(vm);
    for (uint32_t i = 0; i < left->dict->capacity; i++) {
        if (left->dict->entries[i].state != 1) continue;
        if (!dict_get(right->dict, left->dict->entries[i].key, NULL)) {
            dict_set(vm, result->dict, left->dict->entries[i].key, value_nil());
        }
    }
    return value_obj(&result->obj);
}

static Value set_to_list(VM* vm, int argc, Value* args, void* user) {
    (void)argc; (void)user;
    ObjSet* set = receiver_set(vm, args[0], "toList");
    ObjList* list = list_new(vm);
    for (uint32_t i = 0; i < set->dict->capacity; i++) {
        if (set->dict->entries[i].state == 1) list_push(vm, list, set->dict->entries[i].key);
    }
    return value_obj(&list->obj);
}

static Value bytes_to_string(VM* vm, int argc, Value* args, void* user) {
    (void)argc; (void)user;
    ObjBytes* bytes = receiver_bytes(vm, args[0], "toString");
    return value_obj(&string_new(vm, (const char*)bytes->data, bytes->len)->obj);
}

static Value bytes_hex(VM* vm, int argc, Value* args, void* user) {
    (void)user;
    ObjBytes* bytes = receiver_bytes(vm, args[0], "hex");
    Value wrap[1] = { args[0] };
    (void)bytes;
    return sps_hex_encode(vm, 1, wrap, NULL);
}

static Value bytes_length(VM* vm, int argc, Value* args, void* user) {
    (void)argc; (void)user;
    return value_int(receiver_bytes(vm, args[0], "length")->len);
}

// ------------------------------------------------------------------
// the method table
// ------------------------------------------------------------------

const MethodDef SPS_METHODS[] = {
    // strings
    { "upper",      VAL_STRING, string_upper },
    { "format",     VAL_STRING, sps_method_format },
    { "lower",      VAL_STRING, string_lower },
    { "strip",      VAL_STRING, string_strip },
    { "lstrip",     VAL_STRING, string_lstrip },
    { "rstrip",     VAL_STRING, string_rstrip },
    { "title",      VAL_STRING, string_title },
    { "capitalize", VAL_STRING, string_capitalize },
    { "splitlines", VAL_STRING, string_splitlines },
    { "split",      VAL_STRING, string_split },
    { "replace",    VAL_STRING, string_replace },
    { "find",       VAL_STRING, string_find },
    { "startswith", VAL_STRING, string_startswith },
    { "endswith",   VAL_STRING, string_endswith },
    { "contains",   VAL_STRING, string_contains },
    { "count",      VAL_STRING, string_count },
    { "isdigit",    VAL_STRING, string_isdigit },
    { "isalpha",    VAL_STRING, string_isalpha },
    { "isspace",    VAL_STRING, string_isspace },
    { "color",      VAL_STRING, string_color },
    { "colour",     VAL_STRING, string_color },
    { "color",      VAL_INT,    number_color },
    { "colour",     VAL_INT,    number_color },
    { "color",      VAL_FLOAT,  number_color },
    { "colour",     VAL_FLOAT,  number_color },
    { "color",      VAL_FLOAT32, number_color },
    { "colour",     VAL_FLOAT32, number_color },
    { "length",     VAL_STRING, string_length },

    // lists
    { "append",     VAL_LIST, list_append },
    { "pop",        VAL_LIST, list_pop },
    { "insert",     VAL_LIST, list_insert },
    { "remove",     VAL_LIST, list_remove },
    { "index",      VAL_LIST, list_index },
    { "count",      VAL_LIST, list_count },
    { "contains",   VAL_LIST, list_contains },
    { "reverse",    VAL_LIST, list_reverse },
    { "sort",       VAL_LIST, list_sort },
    { "clear",      VAL_LIST, list_clear },
    { "join",       VAL_LIST, list_join },
    { "extend",     VAL_LIST, list_extend },
    { "copy",       VAL_LIST, list_copy },
    { "length",     VAL_LIST, list_length },

    // dictionaries
    { "get",        VAL_DICT, method_dict_get },
    { "has",        VAL_DICT, method_dict_has },
    { "remove",     VAL_DICT, method_dict_remove },
    { "keys",       VAL_DICT, method_dict_keys },
    { "values",     VAL_DICT, method_dict_values },
    { "items",      VAL_DICT, method_dict_items },
    { "clear",      VAL_DICT, method_dict_clear },
    { "update",     VAL_DICT, method_dict_update },
    { "setdefault", VAL_DICT, method_dict_setdefault },
    { "pop",        VAL_DICT, method_dict_pop },
    { "copy",       VAL_DICT, method_dict_copy },
    { "length",     VAL_DICT, dict_length },

    // sets
    { "add",          VAL_SET, method_set_add },
    { "remove",       VAL_SET, set_remove_method },
    { "has",          VAL_SET, set_has },
    { "contains",     VAL_SET, set_has },
    { "clear",        VAL_SET, set_clear },
    { "copy",         VAL_SET, set_copy },
    { "union",        VAL_SET, set_union },
    { "intersection", VAL_SET, set_intersection },
    { "difference",   VAL_SET, set_difference },
    { "toList",       VAL_SET, set_to_list },
    { "length",       VAL_SET, set_length },

    // bytes
    { "toString", VAL_BYTES, bytes_to_string },
    { "decode",   VAL_BYTES, bytes_to_string },
    { "hex",      VAL_BYTES, bytes_hex },
    { "length",   VAL_BYTES, bytes_length }
};

const int SPS_METHOD_COUNT = (int)(sizeof(SPS_METHODS) / sizeof(SPS_METHODS[0]));

// ------------------------------------------------------------------
// method groups
// ------------------------------------------------------------------

#define MAX_GROUPS 64

typedef struct {
    char*    name;
    NativeFn impl[VAL_NATIVE + 1];
} MethodGroup;

static MethodGroup groups[MAX_GROUPS];
static int group_count = 0;
static bool groups_ready = false;

void methods_init(void) {
    if (groups_ready) return;
    groups_ready = true;
    group_count = 0;

    for (int i = 0; i < SPS_METHOD_COUNT; i++) {
        const MethodDef* method = &SPS_METHODS[i];
        int group = -1;
        for (int g = 0; g < group_count; g++) {
            if (strcmp(groups[g].name, method->name) == 0) {
                group = g;
                break;
            }
        }
        if (group < 0) {
            if (group_count >= MAX_GROUPS) {
                fprintf(stderr, "sps: too many method groups\n");
                abort();
            }
            group = group_count++;
            groups[group].name = (char*)method->name;
        }
        groups[group].impl[method->type] = method->fn;
    }
}

int method_group_count(void) {
    methods_init();
    return group_count;
}

int method_group_find(const char* name, int length) {
    methods_init();
    for (int g = 0; g < group_count; g++) {
        if ((int)strlen(groups[g].name) == length &&
            memcmp(groups[g].name, name, (size_t)length) == 0) {
            return g;
        }
    }
    return -1;
}

const char* method_group_name(int group) {
    methods_init();
    if (group < 0 || group >= group_count) return "?";
    return groups[group].name;
}

NativeFn method_lookup(int group, ValueType type) {
    methods_init();
    if (group < 0 || group >= group_count) return NULL;
    if ((int)type < 0 || (int)type > VAL_NATIVE) return NULL;
    return groups[group].impl[type];
}
