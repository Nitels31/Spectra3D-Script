// Spectra3D Script - hybrid memory system (optimized)
#include "internal/mem.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static size_t pool_index(size_t total) {
    return (total + BLK_ALIGN - 1) / BLK_ALIGN;
}

_Noreturn static void mem_oom(MemSystem* mem) {
    mem->has_oom = true;
    if (mem->error_jump != NULL) {
        longjmp(*mem->error_jump, 1);
    }
    fprintf(stderr, "sps: out of memory\n");
    abort();
}

static bool mem_check_cap(MemSystem* mem, size_t total) {
    if (mem->mem_cap == 0) return true;
    return total <= mem->mem_cap - mem->bytes_allocated;
}

void mem_system_init(MemSystem* mem, jmp_buf* error_jump, size_t mem_cap) {
    memset(mem, 0, sizeof(*mem));
    mem->error_jump = error_jump;
    mem->mem_cap = mem_cap;
    mem->has_oom = false;
    for (size_t i = 0; i < POOL_BUCKETS; i++) {
        mem->pool[i] = NULL;
    }
#if MEM_DEBUG
    for (size_t i = 0; i < (size_t)MEM_TYPE_COUNT; i++) {
        mem->type_alloc[i] = 0;
        mem->type_bytes[i] = 0;
    }
#endif
}

void mem_system_free(MemSystem* mem) {
    mem_system_release_all(mem);
}

void* mem_alloc(MemSystem* mem, size_t size) {
    if (size == 0) size = 1;
    if (size > SIZE_MAX - BLK_HDR_SIZE - (BLK_ALIGN - 1)) mem_oom(mem);
    size_t total = BLK_HDR_SIZE + size;
    total = (total + BLK_ALIGN - 1) & ~(BLK_ALIGN - 1);

    if (!mem_check_cap(mem, total)) mem_oom(mem);

    if (total <= MEM_POOL_MAX + BLK_HDR_SIZE) {
        size_t idx = pool_index(total);
        BlockHdr* node = mem->pool[idx];
        if (node) {
#if MEM_DEBUG
            if (node->magic != BLK_MAGIC_FREED) mem_oom(mem);
            node->magic = BLK_MAGIC_ALIVE;
#endif
            mem->pool[idx] = node->next;
            node->size = total;
            mem->alloc_count++;
            mem->bytes_allocated += total;
            return (char*)node + BLK_HDR_SIZE;
        }
    }

    BlockHdr* hdr = (BlockHdr*)malloc(total);
    if (!hdr) mem_oom(mem);
    hdr->size = total;
    hdr->next = NULL;
#if MEM_DEBUG
    hdr->magic = BLK_MAGIC_ALIVE;
#endif
    mem->alloc_count++;
    mem->bytes_allocated += total;
    return (char*)hdr + BLK_HDR_SIZE;
}

void* mem_calloc(MemSystem* mem, size_t count, size_t size) {
    if (count != 0 && size > (size_t)-1 / count) mem_oom(mem);
    size_t total = count * size;
    void* p = mem_alloc(mem, total);
    memset(p, 0, total);
    return p;
}

void* mem_realloc(MemSystem* mem, void* ptr, size_t size) {
    if (ptr == NULL) return mem_alloc(mem, size);
    if (size == 0) {
        mem_free(mem, ptr);
        return NULL;
    }
    if (size > SIZE_MAX - BLK_HDR_SIZE - (BLK_ALIGN - 1)) mem_oom(mem);

    BlockHdr* hdr = (BlockHdr*)((char*)ptr - BLK_HDR_SIZE);
#if MEM_DEBUG
    if (hdr->magic != BLK_MAGIC_ALIVE) mem_oom(mem);
#endif
    size_t old_total = hdr->size;
    size_t old_user = old_total - BLK_HDR_SIZE;

    size_t new_total = BLK_HDR_SIZE + size;
    new_total = (new_total + BLK_ALIGN - 1) & ~(BLK_ALIGN - 1);

    if (new_total <= old_total) {
        // Shrink: heap blocks physically shrink via realloc; pooled blocks keep size.
        if (old_total > MEM_POOL_MAX + BLK_HDR_SIZE) {
            BlockHdr* nhdr = (BlockHdr*)realloc(hdr, new_total);
            if (!nhdr) mem_oom(mem);
            nhdr->size = new_total;
#if MEM_DEBUG
            nhdr->magic = BLK_MAGIC_ALIVE;
#endif
            return (char*)nhdr + BLK_HDR_SIZE;
        }
        return ptr;
    }

    // Growth: extend heap blocks in place via realloc.
    if (old_total > MEM_POOL_MAX + BLK_HDR_SIZE) {
        BlockHdr* nhdr = (BlockHdr*)realloc(hdr, new_total);
        if (!nhdr) mem_oom(mem);
        nhdr->size = new_total;
#if MEM_DEBUG
        nhdr->magic = BLK_MAGIC_ALIVE;
#endif
        return (char*)nhdr + BLK_HDR_SIZE;
    }

    // Pooled block: allocate new, copy, free old.
    void* new_p = mem_alloc(mem, size);
    memcpy(new_p, ptr, old_user);
    mem_free(mem, ptr);
    return new_p;
}

void mem_free(MemSystem* mem, void* ptr) {
    if (ptr == NULL) return;
    BlockHdr* hdr = (BlockHdr*)((char*)ptr - BLK_HDR_SIZE);
#if MEM_DEBUG
    if (hdr->magic != BLK_MAGIC_ALIVE) mem_oom(mem);
    hdr->magic = BLK_MAGIC_FREED;
#endif
    size_t total = hdr->size;

    mem->free_count++;
    mem->bytes_freed += total;
    mem->bytes_allocated = (mem->bytes_allocated >= total) ? mem->bytes_allocated - total : 0;

    if (total <= MEM_POOL_MAX + BLK_HDR_SIZE) {
        size_t idx = pool_index(total);
        hdr->next = mem->pool[idx];
        mem->pool[idx] = hdr;
    } else {
        free(hdr);
    }
}

void* mem_alloc_typed(MemSystem* mem, MemType type, size_t size) {
    void* ptr = mem_alloc(mem, size);
#if MEM_DEBUG
    if (type < MEM_TYPE_COUNT) {
        mem->type_alloc[type]++;
        mem->type_bytes[type] += size;
    }
#endif
    return ptr;
}

void mem_free_typed(MemSystem* mem, MemType type, void* ptr, size_t size) {
#if MEM_DEBUG
    if (type < MEM_TYPE_COUNT) {
        mem->type_alloc[type] = (mem->type_alloc[type] > 0) ? mem->type_alloc[type] - 1 : 0;
        mem->type_bytes[type] = (mem->type_bytes[type] >= size) ? mem->type_bytes[type] - size : 0;
    }
#endif
    mem_free(mem, ptr);
}

char* mem_strndup(MemSystem* mem, const char* src, size_t len) {
    if (len == SIZE_MAX) mem_oom(mem);
    char* copy = (char*)mem_alloc(mem, len + 1);
    if (len) memcpy(copy, src, len);
    copy[len] = '\0';
    return copy;
}

char* mem_strdup(MemSystem* mem, const char* src) {
    return mem_strndup(mem, src, strlen(src));
}

void mem_system_release_all(MemSystem* mem) {
    for (size_t i = 0; i < POOL_BUCKETS; i++) {
        BlockHdr* node = mem->pool[i];
        while (node) {
            BlockHdr* next = node->next;
            free(node);
            node = next;
        }
        mem->pool[i] = NULL;
    }
    mem->bytes_allocated = 0;
    mem->bytes_freed = 0;
    mem->alloc_count = 0;
    mem->free_count = 0;
    mem->has_oom = false;
#if MEM_DEBUG
    memset(mem->type_alloc, 0, sizeof(mem->type_alloc));
    memset(mem->type_bytes, 0, sizeof(mem->type_bytes));
#endif
}

size_t mem_bytes_allocated(const MemSystem* mem) { return mem->bytes_allocated; }
size_t mem_bytes_freed(const MemSystem* mem)    { return mem->bytes_freed; }
size_t mem_alloc_count(const MemSystem* mem)    { return mem->alloc_count; }
size_t mem_free_count(const MemSystem* mem)     { return mem->free_count; }
bool   mem_has_oom(const MemSystem* mem)        { return mem->has_oom; }
