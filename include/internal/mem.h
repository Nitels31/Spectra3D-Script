// Spectra3D Script - hybrid memory system (optimized, replaces arena)
// Each MemSystem instance owns an isolated pool: no global state. One
// MemSystem per thread/process is safe; sharing one between threads is not.
#ifndef SPS_MEM_H
#define SPS_MEM_H

#include <stddef.h>
#include <stdbool.h>
#include <setjmp.h>
#include <stdint.h>

#ifndef MEM_DEBUG
#define MEM_DEBUG 0
#endif

typedef enum {
    MEM_TYPE_STRING,
    MEM_TYPE_OBJECT,
    MEM_TYPE_DICT,
    MEM_TYPE_METHOD,
    MEM_TYPE_VALUE,
    MEM_TYPE_FRAME,
    MEM_TYPE_HANDLER,
    MEM_TYPE_NATIVE,
    MEM_TYPE_OTHER,
    MEM_TYPE_COUNT
} MemType;

typedef struct BlockHdr {
    size_t  size;     // total block size including this header
    struct BlockHdr* next; // free-list link (when pooled)
#if MEM_DEBUG
    uint32_t magic;   // BLK_MAGIC_ALIVE when allocated, BLK_MAGIC_FREED when freed
    uint32_t pad;
#endif
} BlockHdr;

#define BLK_ALIGN 16
#define BLK_HDR_SIZE (((sizeof(BlockHdr) + BLK_ALIGN - 1) / BLK_ALIGN) * BLK_ALIGN)

// Small-block pool: blocks <= this size go to the free-list pool; larger
// blocks are allocated with malloc/realloc and returned to the OS on free.
#define MEM_POOL_MAX 512

// Pool buckets: cover all totals up to MEM_POOL_MAX + BLK_HDR_SIZE.
#define POOL_BUCKETS (((MEM_POOL_MAX + BLK_HDR_SIZE) / BLK_ALIGN) + 1)

#if MEM_DEBUG
#define BLK_MAGIC_ALIVE 0x4D454D53u  // "MEMS"
#define BLK_MAGIC_FREED 0x44454144u  // "DEAD"
#endif

typedef struct {
    jmp_buf*  error_jump;   // recovery point; longjmps here on OOM. Must outlive this MemSystem.
    size_t    mem_cap;      // hard cap on bytes allocated (0 = none). Enforced in all builds.
    // Per-instance pool free-lists (no global state).
    BlockHdr* pool[POOL_BUCKETS];
    size_t    bytes_allocated; // live bytes tracked by this MemSystem
    size_t    bytes_freed;     // bytes returned by mem_free
    size_t    alloc_count;
    size_t    free_count;
#if MEM_DEBUG
    size_t    type_alloc[MEM_TYPE_COUNT];
    size_t    type_bytes[MEM_TYPE_COUNT];
#endif
    bool      has_oom;
} MemSystem;

void  mem_system_init(MemSystem* mem, jmp_buf* error_jump, size_t mem_cap);
void  mem_system_free(MemSystem* mem);

void* mem_alloc(MemSystem* mem, size_t size);
void* mem_calloc(MemSystem* mem, size_t count, size_t size);
void* mem_realloc(MemSystem* mem, void* ptr, size_t size);
void  mem_free(MemSystem* mem, void* ptr);

void* mem_alloc_typed(MemSystem* mem, MemType type, size_t size);
void  mem_free_typed(MemSystem* mem, MemType type, void* ptr, size_t size);

char* mem_strndup(MemSystem* mem, const char* src, size_t len);
char* mem_strdup(MemSystem* mem, const char* src);

void  mem_system_release_all(MemSystem* mem);

size_t mem_bytes_allocated(const MemSystem* mem);
size_t mem_bytes_freed(const MemSystem* mem);
size_t mem_alloc_count(const MemSystem* mem);
size_t mem_free_count(const MemSystem* mem);
bool   mem_has_oom(const MemSystem* mem);

#endif /* SPS_MEM_H */
