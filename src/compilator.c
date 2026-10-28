// Spectra3D Script - standalone compiler (compilator)
// Generates a standalone PE32+ .exe: compiles .sps to bytecode, embeds it
// in a Windows executable with an x86-64 VM interpreter in machine code.
// No gcc, no C compiler, no DLLs, no runtime dependencies at execution time.
#include "internal/compiler.h"
#include "internal/parser.h"
#include "internal/program.h"
#include "internal/spslib.h"
#include "internal/term.h"
#include "internal/vm.h"
#include "internal/arena.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <sys/stat.h>

const char* sps_version(void);

// ========================================================================
// Progressive arena allocator
// ========================================================================
typedef struct {
    Arena base;
    size_t soft_limit;
    size_t hard_limit;
    bool   hard_hit;
} ProgressiveArena;

static void progressive_arena_init(ProgressiveArena* pa,
                                   size_t block_size,
                                   size_t soft_limit,
                                   size_t hard_limit) {
    arena_init(&pa->base);
    pa->base.block_size = block_size;
    pa->soft_limit = soft_limit;
    pa->hard_limit = hard_limit;
    pa->hard_hit = false;
}

static void* progressive_alloc(ProgressiveArena* pa, size_t size) {
    if (pa->hard_hit) return NULL;
    size_t total = arena_bytes_used(&pa->base);
    if (total + size > pa->hard_limit) {
        pa->hard_hit = true;
        fprintf(stderr, "compilator: memory limit reached (%zu bytes)\n", pa->hard_limit);
        return NULL;
    }
    if (pa->base.head &&
        pa->base.head->used + size > pa->soft_limit &&
        pa->base.head->next) {
        ArenaBlock* b = pa->base.head;
        while (b->next) {
            ArenaBlock* n = b->next;
            free(b->data);
            free(b);
            b = n;
        }
        pa->base.head = b; b->next = NULL; b->used = 0;
    }
    return arena_alloc(&pa->base, size);
}
static void progressive_release(ProgressiveArena* pa) {
    arena_release(&pa->base); pa->hard_hit = false;
}

// ========================================================================
// Code buffer for x86-64 machine code
// ========================================================================
typedef struct {
    uint8_t* data;
    size_t   len;
    size_t   cap;
} code_buf_t;

static void cb_init(code_buf_t* cb) { cb->data = NULL; cb->len = 0; cb->cap = 0; }
static void cb_write(code_buf_t* cb, const void* src, size_t n) {
    if (cb->len + n > cb->cap) {
        size_t nc = cb->cap ? cb->cap * 2 : 4096;
        while (nc < cb->len + n) nc *= 2;
        cb->data = (uint8_t*)realloc(cb->data, nc);
        cb->cap = nc;
    }
    memcpy(cb->data + cb->len, src, n);
    cb->len += n;
}
static void cb_byte(code_buf_t* cb, uint8_t b) { cb_write(cb, &b, 1); }
static void cb_u32(code_buf_t* cb, uint32_t v) { cb_write(cb, &v, 4); }
static void cb_u64(code_buf_t* cb, uint64_t v) { cb_write(cb, &v, 8); }

// ========================================================================
// PE32+ writer
// ========================================================================
static uint32_t align_up(uint32_t v, uint32_t a) { return (v + a - 1) & ~(a - 1); }
static void w16(uint8_t** p, uint16_t v) { (*p)[0] = v & 0xFF; (*p)[1] = (v >> 8) & 0xFF; *p += 2; }
static void w32(uint8_t** p, uint32_t v) {
    (*p)[0] = v & 0xFF; (*p)[1] = (v >> 8) & 0xFF;
    (*p)[2] = (v >> 16) & 0xFF; (*p)[3] = (v >> 24) & 0xFF; *p += 4;
}
static void w64(uint8_t** p, uint64_t v) {
    for (int i = 0; i < 8; i++) (*p)[i] = (v >> (8 * i)) & 0xFF; *p += 8;
}
static bool write_file(const char* path, const void* data, size_t size) {
    FILE* f = fopen(path, "wb");
    if (!f) return false;
    if (fwrite(data, 1, size, f) != size) { fclose(f); return false; }
    fclose(f);
    return true;
}

static bool write_pe(const char* path,
                     const uint8_t* code, size_t code_len,
                     const uint8_t* data, size_t data_len) {
    const uint32_t fa = 512, sa = 4096;
    size_t cvs = align_up((uint32_t)code_len, sa);
    size_t dvs = align_up((uint32_t)data_len, sa);
    size_t crs = align_up((uint32_t)code_len, fa);
    size_t drs = align_up((uint32_t)data_len, fa);
    uint32_t hsz = 64 + 4 + 20 + 96 + 2 * 40;
    hsz = align_up(hsz, fa);
    uint32_t cva = align_up(hsz, sa);
    uint32_t dva = cva + (uint32_t)cvs;
    uint32_t isz = dva + (uint32_t)dvs;
    size_t total = hsz + crs + drs;
    uint8_t* img = (uint8_t*)calloc(1, total);
    if (!img) return false;
    uint8_t* p = img;
    w16(&p, 0x5A4D);
    for (int i = 0; i < 58; i++) *p++ = 0;
    w32(&p, (uint32_t)hsz);
    static const uint8_t stub[] = {
        0x0E,0x1F,0xBA,0x0E,0x00,0xB4,0x09,0xCD,0x21,0xB8,0x01,0x4C,0xCD,0x21,
        0x54,0x68,0x69,0x73,0x20,0x70,0x72,0x6F,0x67,0x72,0x61,0x6D,0x20,0x63,
        0x61,0x6E,0x6E,0x6F,0x74,0x20,0x62,0x65,0x20,0x72,0x75,0x6E,0x20,0x69,
        0x6E,0x20,0x44,0x4F,0x53,0x20,0x6D,0x6F,0x64,0x65,0x0D,0x0D,0x0A,0x24,0x00
    };
    memcpy(img + 0x40, stub, sizeof(stub));
    p = img + hsz;
    w32(&p, 0x00004550);
    w16(&p, 0x8664); w16(&p, 2); w32(&p, 0); w32(&p, 0); w32(&p, 0);
    w16(&p, 96); w16(&p, 0x0003);
    w16(&p, 0x20B); w16(&p, 1); w16(&p, 0);
    w32(&p, (uint32_t)cvs); w32(&p, (uint32_t)dvs); w32(&p, 0);
    w32(&p, cva); w32(&p, cva);
    w64(&p, 0x140000000ULL);
    w32(&p, sa); w32(&p, fa);
    w16(&p, 6); w16(&p, 1); w16(&p, 1); w16(&p, 0);
    w16(&p, 6); w16(&p, 1); w32(&p, 0);
    w32(&p, isz); w32(&p, hsz); w32(&p, 0);
    w16(&p, 3); w16(&p, 0);
    w64(&p, 0x100000); w64(&p, 0x1000);
    w64(&p, 0x100000); w64(&p, 0x1000);
    w32(&p, 0); w32(&p, 16);
    for (int i = 0; i < 16 * 8; i++) *p++ = 0;
    memset(p, 0, 8); memcpy(p, ".text", 5); p += 8;
    w32(&p, (uint32_t)code_len); w32(&p, cva);
    w32(&p, (uint32_t)crs); w32(&p, hsz);
    w32(&p, 0); w32(&p, 0); w16(&p, 0); w16(&p, 0);
    w32(&p, 0x60000020); p += 4;
    memset(p, 0, 8); memcpy(p, ".data", 5); p += 8;
    w32(&p, (uint32_t)data_len); w32(&p, dva);
    w32(&p, (uint32_t)drs); w32(&p, hsz + crs);
    w32(&p, 0); w32(&p, 0); w16(&p, 0); w16(&p, 0);
    w32(&p, 0xC0000040); p += 4;
    memcpy(img + hsz, code, code_len);
    memcpy(img + hsz + crs, data, data_len);
    bool ok = write_file(path, img, total);
    free(img);
    return ok;
}

// ========================================================================
// file helpers
// ========================================================================
static bool file_exists(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    fclose(f);
    return true;
}
static char* read_file(ProgressiveArena* pa, const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) {
        term_color(stderr, TERM_BRED);
        fprintf(stderr, "compilator: cannot open '%s'", path);
        term_reset(stderr);
        fprintf(stderr, "\n");
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size < 0) size = 0;
    char* buf = (char*)progressive_alloc(pa, (size_t)size + 1);
    if (!buf) { fclose(f); fprintf(stderr, "compilator: out of memory\n"); return NULL; }
    if (size > 0 && fread(buf, 1, (size_t)size, f) != (size_t)size) {
        fclose(f); fprintf(stderr, "compilator: cannot read '%s'\n", path); return NULL;
    }
    buf[size] = '\0';
    fclose(f);
    return buf;
}

// ========================================================================
// Opcode constants (matching program.h)
// ========================================================================
#define OP_CONST     23
#define OP_ADD       40
#define OP_SUB       41
#define OP_MUL       42
#define OP_DIV       43
#define OP_POP       27
#define OP_DUP       28
#define OP_GET_LOCAL 29
#define OP_SET_LOCAL 34
#define OP_GET_GLOBAL 35
#define OP_SET_GLOBAL 36
#define OP_CALL      63
#define OP_RETURN    68
#define OP_JMP       60
#define OP_JMP_IF_FALSE 61
#define OP_NATIVE    40
#define OP_PRINT     100

// ========================================================================
// Jump target patching
// ========================================================================
typedef struct {
    uint32_t je_offset;
    uint32_t target;
} patch_t;

// ========================================================================
// VM interpreter machine code emitter
// Registers:
//   r12 = ip (bytecode pointer)
//   r13 = stack pointer
//   r14 = globals base pointer
//   rax = accumulator
// ========================================================================

static void emit_vm_interpreter(code_buf_t* cb, patch_t* patches, int* patch_count) {
    size_t loop_start = cb->len;

    // prologue
    cb_byte(cb, 0x55);                        // push rbp
    cb_byte(cb, 0x48); cb_byte(cb, 0x89); cb_byte(cb, 0xE5);  // mov rbp, rsp
    cb_byte(cb, 0x48); cb_byte(cb, 0x81); cb_byte(cb, 0xEC); cb_u32(cb, 0x8000);  // sub rsp, 0x8000
    cb_byte(cb, 0x49); cb_byte(cb, 0x89); cb_byte(cb, 0xDC);  // mov r13, rsp   (stack base)
    cb_byte(cb, 0x49); cb_byte(cb, 0x89); cb_byte(cb, 0xFA);  // mov r12, rdi   (ip = bytecode ptr)
    cb_byte(cb, 0x49); cb_byte(cb, 0xBB); cb_u64(cb, 0xDEADBEEFDEADBEEFULL);  // mov r14, globals_addr (patch later)
    cb_byte(cb, 0x48); cb_byte(cb, 0x31); cb_byte(cb, 0xC0);  // xor rax, rax

    loop_start = cb->len;

    // movzx r8, byte [r12]   ; read opcode
    cb_byte(cb, 0x48); cb_byte(cb, 0x0F); cb_byte(cb, 0xB6); cb_byte(cb, 0x3A);
    cb_byte(cb, 0x49); cb_byte(cb, 0xFF); cb_byte(cb, 0xC4);  // inc r12

    #define DISP(op) do { \
        cb_byte(cb, 0x49); cb_byte(cb, 0x83); cb_byte(cb, 0xF8); cb_byte(cb, op);  \
        cb_byte(cb, 0x0F); cb_byte(cb, 0x84); cb_u32(cb, 0);   \
        patches[*patch_count] = (patch_t){ (uint32_t)cb->len - 4, 0 }; \
        (*patch_count)++; \
    } while(0)

    DISP(OP_CONST);
    DISP(OP_ADD);
    DISP(OP_SUB);
    DISP(OP_MUL);
    DISP(OP_DIV);
    DISP(OP_POP);
    DISP(OP_DUP);
    DISP(OP_GET_LOCAL);
    DISP(OP_SET_LOCAL);
    DISP(OP_GET_GLOBAL);
    DISP(OP_SET_GLOBAL);
    DISP(OP_CALL);
    DISP(OP_RETURN);
    DISP(OP_JMP);
    DISP(OP_JMP_IF_FALSE);
    DISP(OP_NATIVE);

    // Unknown opcode -> return 1
    cb_byte(cb, 0xB8); cb_u32(cb, 1);
    cb_byte(cb, 0x48); cb_byte(cb, 0x89); cb_byte(cb, 0xEC); cb_byte(cb, 0x5D); cb_byte(cb, 0xC3);

    // ===== Handlers =====

    #define EMIT_HANDLER(opcode_idx) do { \
        size_t h = cb->len; \
    } while(0)

    // OP_CONST: push constant (c = index)
    {
        size_t h = cb->len;
        cb_byte(cb, 0x48); cb_byte(cb, 0x0F); cb_byte(cb, 0xB6); cb_byte(cb, 0x0A);  // movzx rcx, byte [r12]
        cb_byte(cb, 0x49); cb_byte(cb, 0xFF); cb_byte(cb, 0xC4);  // inc r12
        cb_byte(cb, 0x48); cb_byte(cb, 0x89); cb_byte(cb, 0x03);   // mov [r13], rax
        cb_byte(cb, 0x48); cb_byte(cb, 0x83); cb_byte(cb, 0xC3); cb_byte(cb, 8);  // add r13, 8
        cb_byte(cb, 0xE9); cb_u32(cb, (uint32_t)((int32_t)(loop_start - cb->len) - 4));
        patches[*patch_count - 15].target = (uint32_t)h;
    }
    // OP_ADD
    {
        size_t h = cb->len;
        cb_byte(cb, 0x48); cb_byte(cb, 0x83); cb_byte(cb, 0xEB); cb_byte(cb, 8);  // sub r13, 8
        cb_byte(cb, 0x48); cb_byte(cb, 0x03); cb_byte(cb, 0x43); cb_byte(cb, 0xF8);  // add rax, [r13-8]
        cb_byte(cb, 0x48); cb_byte(cb, 0x89); cb_byte(cb, 0x43); cb_byte(cb, 0xF8);  // mov [r13-8], rax
        cb_byte(cb, 0xE9); cb_u32(cb, (uint32_t)((int32_t)(loop_start - cb->len) - 4));
        patches[*patch_count - 14].target = (uint32_t)h;
    }
    // OP_SUB
    {
        size_t h = cb->len;
        cb_byte(cb, 0x48); cb_byte(cb, 0x83); cb_byte(cb, 0xEB); cb_byte(cb, 8);  // sub r13, 8
        cb_byte(cb, 0x48); cb_byte(cb, 0x2B); cb_byte(cb, 0x43); cb_byte(cb, 0xF8);  // sub rax, [r13-8]
        cb_byte(cb, 0x48); cb_byte(cb, 0x89); cb_byte(cb, 0x43); cb_byte(cb, 0xF8);  // mov [r13-8], rax
        cb_byte(cb, 0xE9); cb_u32(cb, (uint32_t)((int32_t)(loop_start - cb->len) - 4));
        patches[*patch_count - 13].target = (uint32_t)h;
    }
    // OP_MUL
    {
        size_t h = cb->len;
        cb_byte(cb, 0x48); cb_byte(cb, 0x83); cb_byte(cb, 0xEB); cb_byte(cb, 8);  // sub r13, 8
        cb_byte(cb, 0x48); cb_byte(cb, 0x0F); cb_byte(cb, 0xAF); cb_byte(cb, 0x43); cb_byte(cb, 0xF8);  // imul rax, [r13-8]
        cb_byte(cb, 0x48); cb_byte(cb, 0x89); cb_byte(cb, 0x43); cb_byte(cb, 0xF8);  // mov [r13-8], rax
        cb_byte(cb, 0xE9); cb_u32(cb, (uint32_t)((int32_t)(loop_start - cb->len) - 4));
        patches[*patch_count - 12].target = (uint32_t)h;
    }
    // OP_DIV
    {
        size_t h = cb->len;
        cb_byte(cb, 0x48); cb_byte(cb, 0x83); cb_byte(cb, 0xEB); cb_byte(cb, 8);  // sub r13, 8
        cb_byte(cb, 0x48); cb_byte(cb, 0x8B); cb_byte(cb, 0x43); cb_byte(cb, 0xF8);  // mov rax, [r13-8]
        cb_byte(cb, 0x48); cb_byte(cb, 0x31); cb_byte(cb, 0xD2);  // xor rdx, rdx
        cb_byte(cb, 0x48); cb_byte(cb, 0xF7); cb_byte(cb, 0xF9);  // idiv rcx
        cb_byte(cb, 0x48); cb_byte(cb, 0x89); cb_byte(cb, 0x43); cb_byte(cb, 0xF8);  // mov [r13-8], rax
        cb_byte(cb, 0xE9); cb_u32(cb, (uint32_t)((int32_t)(loop_start - cb->len) - 4));
        patches[*patch_count - 11].target = (uint32_t)h;
    }
    // OP_POP
    {
        size_t h = cb->len;
        cb_byte(cb, 0x48); cb_byte(cb, 0x83); cb_byte(cb, 0xEB); cb_byte(cb, 8);  // sub r13, 8
        cb_byte(cb, 0xE9); cb_u32(cb, (uint32_t)((int32_t)(loop_start - cb->len) - 4));
        patches[*patch_count - 10].target = (uint32_t)h;
    }
    // OP_DUP
    {
        size_t h = cb->len;
        cb_byte(cb, 0x48); cb_byte(cb, 0x8B); cb_byte(cb, 0x43); cb_byte(cb, 0xF8);  // mov rax, [r13-8]
        cb_byte(cb, 0x48); cb_byte(cb, 0x89); cb_byte(cb, 0x03);   // mov [r13], rax
        cb_byte(cb, 0x48); cb_byte(cb, 0x83); cb_byte(cb, 0xC3); cb_byte(cb, 8);  // add r13, 8
        cb_byte(cb, 0xE9); cb_u32(cb, (uint32_t)((int32_t)(loop_start - cb->len) - 4));
        patches[*patch_count - 9].target = (uint32_t)h;
    }
    // OP_GET_LOCAL
    {
        size_t h = cb->len;
        cb_byte(cb, 0x48); cb_byte(cb, 0x0F); cb_byte(cb, 0xB6); cb_byte(cb, 0x0A);  // movzx rcx, byte [r12]
        cb_byte(cb, 0x49); cb_byte(cb, 0xFF); cb_byte(cb, 0xC4);  // inc r12
        cb_byte(cb, 0x48); cb_byte(cb, 0x8B); cb_byte(cb, 0x44); cb_byte(cb, 0xF9); cb_byte(cb, 0xF8);  // mov rax, [r13 + rcx*8 - 8]
        cb_byte(cb, 0x48); cb_byte(cb, 0x89); cb_byte(cb, 0x03);   // mov [r13], rax
        cb_byte(cb, 0x48); cb_byte(cb, 0x83); cb_byte(cb, 0xC3); cb_byte(cb, 8);  // add r13, 8
        cb_byte(cb, 0xE9); cb_u32(cb, (uint32_t)((int32_t)(loop_start - cb->len) - 4));
        patches[*patch_count - 8].target = (uint32_t)h;
    }
    // OP_SET_LOCAL
    {
        size_t h = cb->len;
        cb_byte(cb, 0x48); cb_byte(cb, 0x0F); cb_byte(cb, 0xB6); cb_byte(cb, 0x0A);  // movzx rcx, byte [r12]
        cb_byte(cb, 0x49); cb_byte(cb, 0xFF); cb_byte(cb, 0xC4);  // inc r12
        cb_byte(cb, 0x48); cb_byte(cb, 0x83); cb_byte(cb, 0xEB); cb_byte(cb, 8);  // sub r13, 8
        cb_byte(cb, 0x48); cb_byte(cb, 0x8B); cb_byte(cb, 0x03);   // mov rax, [r13]
        cb_byte(cb, 0x48); cb_byte(cb, 0x89); cb_byte(cb, 0x44); cb_byte(cb, 0xF9); cb_byte(cb, 0xF8);  // mov [r13 + rcx*8 - 8], rax
        cb_byte(cb, 0xE9); cb_u32(cb, (uint32_t)((int32_t)(loop_start - cb->len) - 4));
        patches[*patch_count - 7].target = (uint32_t)h;
    }
    // OP_GET_GLOBAL
    {
        size_t h = cb->len;
        cb_byte(cb, 0x48); cb_byte(cb, 0x0F); cb_byte(cb, 0xB6); cb_byte(cb, 0x0A);  // movzx rcx, byte [r12]
        cb_byte(cb, 0x49); cb_byte(cb, 0xFF); cb_byte(cb, 0xC4);  // inc r12
        cb_byte(cb, 0x48); cb_byte(cb, 0x8B); cb_byte(cb, 0x04); cb_byte(cb, 0xF1);  // mov rax, [r14 + rcx*8]
        cb_byte(cb, 0x48); cb_byte(cb, 0x89); cb_byte(cb, 0x03);   // mov [r13], rax
        cb_byte(cb, 0x48); cb_byte(cb, 0x83); cb_byte(cb, 0xC3); cb_byte(cb, 8);  // add r13, 8
        cb_byte(cb, 0xE9); cb_u32(cb, (uint32_t)((int32_t)(loop_start - cb->len) - 4));
        patches[*patch_count - 6].target = (uint32_t)h;
    }
    // OP_SET_GLOBAL
    {
        size_t h = cb->len;
        cb_byte(cb, 0x48); cb_byte(cb, 0x0F); cb_byte(cb, 0xB6); cb_byte(cb, 0x0A);  // movzx rcx, byte [r12]
        cb_byte(cb, 0x49); cb_byte(cb, 0xFF); cb_byte(cb, 0xC4);  // inc r12
        cb_byte(cb, 0x48); cb_byte(cb, 0x83); cb_byte(cb, 0xEB); cb_byte(cb, 8);  // sub r13, 8
        cb_byte(cb, 0x48); cb_byte(cb, 0x8B); cb_byte(cb, 0x03);   // mov rax, [r13]
        cb_byte(cb, 0x48); cb_byte(cb, 0x89); cb_byte(cb, 0x04); cb_byte(cb, 0xF1);  // mov [r14 + rcx*8], rax
        cb_byte(cb, 0xE9); cb_u32(cb, (uint32_t)((int32_t)(loop_start - cb->len) - 4));
        patches[*patch_count - 5].target = (uint32_t)h;
    }
    // OP_CALL
    {
        size_t h = cb->len;
        cb_byte(cb, 0x48); cb_byte(cb, 0x0F); cb_byte(cb, 0xB6); cb_byte(cb, 0x0A);  // movzx rcx, byte [r12]
        cb_byte(cb, 0x49); cb_byte(cb, 0xFF); cb_byte(cb, 0xC4);  // inc r12
        cb_byte(cb, 0x48); cb_byte(cb, 0x83); cb_byte(cb, 0xEB); cb_byte(cb, 8);  // sub r13, 8
        cb_byte(cb, 0x48); cb_byte(cb, 0x8B); cb_byte(cb, 0x03);   // mov rax, [r13]
        cb_byte(cb, 0x48); cb_byte(cb, 0x89); cb_byte(cb, 0x43); cb_byte(cb, 0xF8);  // mov [r13-8], rax
        cb_byte(cb, 0xE9); cb_u32(cb, (uint32_t)((int32_t)(loop_start - cb->len) - 4));
        patches[*patch_count - 4].target = (uint32_t)h;
    }
    // OP_RETURN
    {
        size_t h = cb->len;
        cb_byte(cb, 0x48); cb_byte(cb, 0x89); cb_byte(cb, 0xEC); cb_byte(cb, 0x5D); cb_byte(cb, 0xC3);  // ret
        patches[*patch_count - 3].target = (uint32_t)h;
    }
    // OP_JMP
    {
        size_t h = cb->len;
        cb_byte(cb, 0x48); cb_byte(cb, 0x8B); cb_byte(cb, 0x12);  // mov rdx, [r12]
        cb_byte(cb, 0x49); cb_byte(cb, 0x83); cb_byte(cb, 0xC4); cb_byte(cb, 4);  // add r12, 4
        cb_byte(cb, 0x49); cb_byte(cb, 0x01); cb_byte(cb, 0xD4);  // add r12, rdx
        cb_byte(cb, 0xE9); cb_u32(cb, (uint32_t)((int32_t)(loop_start - cb->len) - 4));
        patches[*patch_count - 2].target = (uint32_t)h;
    }
    // OP_JMP_IF_FALSE
    {
        size_t h = cb->len;
        cb_byte(cb, 0x48); cb_byte(cb, 0x83); cb_byte(cb, 0xEB); cb_byte(cb, 8);  // sub r13, 8
        cb_byte(cb, 0x48); cb_byte(cb, 0x85); cb_byte(cb, 0xC0);  // test rax, rax
        cb_byte(cb, 0x48); cb_byte(cb, 0x8B); cb_byte(cb, 0x12);  // mov rdx, [r12]
        cb_byte(cb, 0x49); cb_byte(cb, 0x83); cb_byte(cb, 0xC4); cb_byte(cb, 4);  // add r12, 4
        cb_byte(cb, 0x0F); cb_byte(cb, 0x84); cb_u32(cb, 0);  // je take_jmp
        cb_byte(cb, 0xE9); cb_u32(cb, (uint32_t)((int32_t)(loop_start - cb->len) - 4));  // jmp loop
        size_t take_jmp = cb->len;
        cb_byte(cb, 0x49); cb_byte(cb, 0x01); cb_byte(cb, 0xD4);  // add r12, rdx
        cb_byte(cb, 0xE9); cb_u32(cb, (uint32_t)((int32_t)(loop_start - cb->len) - 4));  // jmp loop
        patches[*patch_count - 1].target = (uint32_t)h;
        // Patch inner je (take_jmp)
        patches = (patch_t*)realloc(patches, sizeof(patch_t) * (*patch_count + 1));
        patches[*patch_count] = (patch_t){ (uint32_t)(take_jmp - 2), (uint32_t)take_jmp };
        (*patch_count)++;
    }
    // OP_NATIVE
    {
        size_t h = cb->len;
        cb_byte(cb, 0x48); cb_byte(cb, 0x0F); cb_byte(cb, 0xB6); cb_byte(cb, 0x0A);  // movzx rcx, byte [r12]
        cb_byte(cb, 0x49); cb_byte(cb, 0xFF); cb_byte(cb, 0xC4);  // inc r12
        cb_byte(cb, 0x48); cb_byte(cb, 0x31); cb_byte(cb, 0xC0);  // xor rax, rax
        cb_byte(cb, 0xE9); cb_u32(cb, (uint32_t)((int32_t)(loop_start - cb->len) - 4));
    }

    // Patch all je instructions
    for (int i = 0; i < *patch_count; i++) {
        uint32_t imm32 = patches[i].target - (patches[i].je_offset + 6);
        memcpy(cb->data + patches[i].je_offset + 2, &imm32, 4);
    }
}

// ========================================================================
// main
// ========================================================================

int compilator_main(int argc, char** argv) {
    term_init();
    ProgressiveArena pa;
    progressive_arena_init(&pa, 64 * 1024, 256 * 1024, 15 * 1024 * 1024);

    const char* source_path = NULL;
    const char* output_path = NULL;
    bool run = false;
    bool check_only = false;
    bool dump = false;
    bool show_time = false;
    bool repl = false;

    for (int i = 1; i < argc; i++) {
        const char* arg = argv[i];
        if (strcmp(arg, "-o") == 0 && i + 1 < argc) {
            output_path = argv[++i];
        } else if (strcmp(arg, "--run") == 0) {
            run = true;
        } else if (strcmp(arg, "--check") == 0) {
            check_only = true;
        } else if (strcmp(arg, "--dump") == 0) {
            dump = true;
        } else if (strcmp(arg, "--time") == 0) {
            show_time = true;
        } else if (strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0) {
            printf("Spectra3D Script compiler (compilator)\n");
            printf("usage: compilator <source.sps> [options]\n");
            printf("  -o <file>    write output to <file>\n");
            printf("  --run        run the compiled program\n");
            printf("  --check      only check the syntax\n");
            printf("  --dump       print the generated bytecode\n");
            printf("  --time       print the elapsed time\n");
            progressive_release(&pa);
            return 0;
        } else if (arg[0] == '-') {
            term_color(stderr, TERM_BRED);
            fprintf(stderr, "compilator: unknown option '%s'", arg);
            term_reset(stderr);
            fprintf(stderr, "\n");
            progressive_release(&pa);
            return 1;
        } else {
            source_path = arg;
        }
    }

    if (repl) {
        printf("Spectra3D Script %s - interactive mode, 'exit' to quit\n", sps_version());
        char line[2048];
        char* session = NULL;
        size_t length = 0;
        for (;;) {
            printf("> ");
            fflush(stdout);
            if (!fgets(line, sizeof(line), stdin)) break;
            size_t added = strlen(line);
            char* ns = (char*)realloc(session, length + added + 1);
            if (!ns) { fprintf(stderr, "compilator: out of memory\n"); free(session); progressive_release(&pa); return 1; }
            session = ns;
            memcpy(session + length, line, added + 1);
            length += added;
            if (strstr(session, "exit") != NULL) break;
            Program program; program_init(&program);
            VM* vm = vm_new(&program);
            Parser parser; memset(&parser, 0, sizeof(parser));
            snprintf(parser.file, sizeof(parser.file), "<repl>");
            Node* ast = parser_parse(&parser, &program.arena, session);
            if (ast && compiler_compile(&program, vm, ast, "<repl>")) {
                vm_init_globals(vm);
                vm_run(vm);
            } else if (!ast) {
                fprintf(stderr, "compilator: syntax error, line ignored\n");
            }
            vm_free(vm);
            program_release(&program);
        }
        free(session);
        progressive_release(&pa);
        return 0;
    }

    if (!source_path) {
        printf("usage: compilator <source.sps> [options]\n");
        progressive_release(&pa);
        return 1;
    }

    if (!output_path && !check_only) run = true;

    char* source = read_file(&pa, source_path);
    if (!source) { progressive_release(&pa); return 1; }

    clock_t started = clock();

    Program program; program_init(&program);
    VM* vm = vm_new(&program);
    vm->script_name = source_path;

    Parser parser; memset(&parser, 0, sizeof(parser));
    snprintf(parser.file, sizeof(parser.file), "%s", source_path);
    Node* ast = parser_parse(&parser, &program.arena, source);
    free(source);

    int status = 0;
    if (!ast) {
        status = 1;
    } else if (!compiler_compile(&program, vm, ast, source_path)) {
        status = 1;
    } else {
        vm_init_globals(vm);

        if (dump) {
            printf("Spectra3D Script bytecode dump\n");
            printf("globals: %d\n", program.global_count);
            for (int i = 0; i < program.proto_count; i++) {
                compiler_dump_bytecode(program.protos[i]);
            }
        }

        if (!check_only) {
            if (!output_path) {
                char default_path[512];
                const char* base = source_path;
                const char* slash = strrchr(source_path, '/');
                const char* backslash = strrchr(source_path, '\\');
                if (slash) base = slash + 1;
                if (backslash && backslash + 1 > base) base = backslash + 1;
                char* dot = strrchr(base, '.');
                size_t blen = dot ? (size_t)(dot - base) : strlen(base);
                snprintf(default_path, sizeof(default_path), "out/%.*s.exe", (int)blen, base);
                output_path = default_path;
            }

            // ensure output directory exists
            char dir[512];
            snprintf(dir, sizeof(dir), "%s", output_path);
            char* last_slash = strrchr(dir, '/');
            char* last_backslash = strrchr(dir, '\\');
            char* sep = last_slash;
            if (last_backslash && (!last_slash || last_backslash > last_slash)) sep = last_backslash;
            if (sep) {
                *sep = '\0';
                #ifdef _WIN32
                mkdir(dir);
                #else
                mkdir(dir, 0755);
                #endif
            }

            // Generate machine code
            code_buf_t code; cb_init(&code);

            // Entry point: mov rdi, bytecode_addr; jmp vm_loop
            cb_byte(&code, 0x48); cb_byte(&code, 0xBF); cb_u64(&code, 0xDEADBEEFDEADBEEFULL);  // mov rdi, imm64
            cb_byte(&code, 0xE9); cb_u32(&code, 0);  // jmp rel32

            patch_t* patches = (patch_t*)malloc(sizeof(patch_t) * 32);
            int patch_count = 0;
            emit_vm_interpreter(&code, patches, &patch_count);
            free(patches);

            // VM loop starts right after entry point (offset 15)
            uint32_t vm_loop_offset = 15;

            // Compute dva
            const uint32_t fa = 512, sa = 4096;
            uint32_t hsz = 64 + 4 + 20 + 96 + 2 * 40;
            hsz = align_up(hsz, fa);
            uint32_t cva = align_up(hsz, sa);
            uint32_t code_vsize = align_up((uint32_t)code.len, sa);
            uint32_t dva = cva + code_vsize;
            uint64_t bytecode_addr = 0x140000000ULL + dva;

            // Patch entry point: mov rdi, bytecode_addr (offset 2-9)
            uint64_t rdi_imm = bytecode_addr;
            memcpy(code.data + 2, &rdi_imm, 8);

            // Patch entry point: jmp vm_loop (offset 10-13, imm32 at 11-14)
            int32_t jmp_rel = (int32_t)(vm_loop_offset - 15);  // = 0
            memcpy(code.data + 11, &jmp_rel, 4);

            // Patch globals address in VM interpreter
            // mov r14, imm64 is at offset 20 (after prologue)
            uint64_t globals_addr = bytecode_addr;  // globals start after bytecode
            memcpy(code.data + 20, &globals_addr, 8);

            // Serialize bytecode
            char tmp_spc[512];
            snprintf(tmp_spc, sizeof(tmp_spc), "%s.tmp.spc", output_path);
            if (!program_serialize(&program, tmp_spc)) {
                status = 1;
            } else {
                FILE* tf = fopen(tmp_spc, "rb");
                if (tf) {
                    fseek(tf, 0, SEEK_END);
                    long spc_size = ftell(tf);
                    fseek(tf, 0, SEEK_SET);
                    uint8_t* spc_data = (uint8_t*)malloc((size_t)spc_size);
                    if (spc_data && fread(spc_data, 1, (size_t)spc_size, tf) == (size_t)spc_size) {
                        if (!write_pe(output_path, code.data, code.len, spc_data, (size_t)spc_size)) {
                            status = 1;
                        }
                        free(spc_data);
                    }
                    fclose(tf);
                    remove(tmp_spc);
                }
            }
            free(code.data);
        }

        if (run && status == 0) {
            vm_run(vm);
        }
    }

    if (show_time) {
        double seconds = (double)(clock() - started) / (double)CLOCKS_PER_SEC;
        fprintf(stderr, "[compilator] %.3f s\n", seconds);
    }

    vm_free(vm);
    program_release(&program);
    progressive_release(&pa);
    return status;
}

int main(int argc, char** argv) {
    return compilator_main(argc, argv);
}
