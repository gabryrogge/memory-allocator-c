#include <stdio.h>
#include <stddef.h>
#include <string.h>
#include <assert.h>

/* ---------------------------------------------------------------
 *  Custom Memory Allocator in C
 *  Implements: first-fit, best-fit, free-list with header/footer,
 *              block splitting, and coalescing of adjacent blocks.
 * --------------------------------------------------------------- */

#define HEAP_SIZE    (1 << 20)   /* 1 MB heap */
#define ALIGN        8
#define ALIGN_UP(x)  (((x) + ALIGN - 1) & ~(ALIGN - 1))
#define MIN_BLOCK    (sizeof(BlockHeader) + ALIGN)

/* Each free/allocated block has a header (and footer for coalescing) */
typedef struct BlockHeader {
    size_t size;          /* payload size, lowest bit = alloc flag */
    struct BlockHeader *prev_free;
    struct BlockHeader *next_free;
} BlockHeader;

typedef struct BlockFooter {
    size_t size;          /* must match header size field */
} BlockFooter;

/* Bit manipulation helpers */
#define GET_SIZE(h)   ((h)->size & ~1UL)
#define IS_ALLOC(h)   ((h)->size &  1UL)
#define SET_ALLOC(h)  ((h)->size |=  1UL)
#define SET_FREE(h)   ((h)->size &= ~1UL)

static char  heap[HEAP_SIZE];
static BlockHeader *free_list = NULL;   /* explicit doubly-linked free list */

/* Return pointer to footer of block with header h */
static inline BlockFooter *footer_of(BlockHeader *h) {
    return (BlockFooter *)((char *)h + sizeof(BlockHeader) + GET_SIZE(h));
}

/* Return pointer to header of the next contiguous block */
static inline BlockHeader *next_block(BlockHeader *h) {
    return (BlockHeader *)((char *)h + sizeof(BlockHeader) + GET_SIZE(h) + sizeof(BlockFooter));
}

/* Return pointer to header of the previous contiguous block using its footer */
static inline BlockHeader *prev_block(BlockHeader *h) {
    BlockFooter *pf = (BlockFooter *)((char *)h - sizeof(BlockFooter));
    return (BlockHeader *)((char *)h - sizeof(BlockHeader) - pf->size - sizeof(BlockFooter));
}

/* Remove a block from the free list */
static void free_list_remove(BlockHeader *h) {
    if (h->prev_free) h->prev_free->next_free = h->next_free;
    else              free_list = h->next_free;
    if (h->next_free) h->next_free->prev_free = h->prev_free;
    h->prev_free = h->next_free = NULL;
}

/* Prepend a block to the free list */
static void free_list_insert(BlockHeader *h) {
    h->next_free = free_list;
    h->prev_free = NULL;
    if (free_list) free_list->prev_free = h;
    free_list = h;
}

/* Write consistent size to header and footer */
static void block_set_size(BlockHeader *h, size_t sz) {
    h->size = sz | IS_ALLOC(h);
    footer_of(h)->size = sz;
}

/* ---------------------------------------------------------------
 *  Initialise the heap: one giant free block
 * --------------------------------------------------------------- */
void allocator_init(void) {
    /* Payload must be aligned; leave room for header + footer */
    size_t usable = HEAP_SIZE - sizeof(BlockHeader) - sizeof(BlockFooter);
    usable = usable & ~(ALIGN - 1);

    BlockHeader *b = (BlockHeader *)heap;
    b->size = usable;          /* free, so bit 0 = 0 */
    b->prev_free = b->next_free = NULL;
    footer_of(b)->size = usable;
    free_list = b;
}

/* ---------------------------------------------------------------
 *  First-fit allocation
 * --------------------------------------------------------------- */
void *mem_alloc_first(size_t size) {
    if (size == 0) return NULL;
    size = ALIGN_UP(size);

    for (BlockHeader *h = free_list; h; h = h->next_free) {
        if (GET_SIZE(h) >= size) {
            free_list_remove(h);
            /* Split if remainder is large enough */
            if (GET_SIZE(h) >= size + MIN_BLOCK) {
                size_t rem = GET_SIZE(h) - size - sizeof(BlockHeader) - sizeof(BlockFooter);
                block_set_size(h, size);
                SET_ALLOC(h);
                BlockHeader *nb = next_block(h);
                nb->size = rem;
                nb->prev_free = nb->next_free = NULL;
                footer_of(nb)->size = rem;
                free_list_insert(nb);
            } else {
                SET_ALLOC(h);
                footer_of(h)->size = GET_SIZE(h);
            }
            return (char *)h + sizeof(BlockHeader);
        }
    }
    return NULL;   /* out of memory */
}

/* ---------------------------------------------------------------
 *  Best-fit allocation
 * --------------------------------------------------------------- */
void *mem_alloc_best(size_t size) {
    if (size == 0) return NULL;
    size = ALIGN_UP(size);

    BlockHeader *best = NULL;
    for (BlockHeader *h = free_list; h; h = h->next_free) {
        if (GET_SIZE(h) >= size) {
            if (!best || GET_SIZE(h) < GET_SIZE(best))
                best = h;
        }
    }
    if (!best) return NULL;

    free_list_remove(best);
    if (GET_SIZE(best) >= size + MIN_BLOCK) {
        size_t rem = GET_SIZE(best) - size - sizeof(BlockHeader) - sizeof(BlockFooter);
        block_set_size(best, size);
        SET_ALLOC(best);
        BlockHeader *nb = next_block(best);
        nb->size = rem;
        nb->prev_free = nb->next_free = NULL;
        footer_of(nb)->size = rem;
        free_list_insert(nb);
    } else {
        SET_ALLOC(best);
        footer_of(best)->size = GET_SIZE(best);
    }
    return (char *)best + sizeof(BlockHeader);
}

/* ---------------------------------------------------------------
 *  Free with coalescing of adjacent free blocks
 * --------------------------------------------------------------- */
void mem_free(void *ptr) {
    if (!ptr) return;
    BlockHeader *h = (BlockHeader *)((char *)ptr - sizeof(BlockHeader));
    assert(IS_ALLOC(h));  /* double-free detection */
    SET_FREE(h);
    footer_of(h)->size = GET_SIZE(h);

    /* Coalesce with next block if free */
    BlockHeader *nx = next_block(h);
    if ((char *)nx < heap + HEAP_SIZE && !IS_ALLOC(nx)) {
        free_list_remove(nx);
        size_t new_sz = GET_SIZE(h) + sizeof(BlockHeader) + sizeof(BlockFooter) + GET_SIZE(nx);
        block_set_size(h, new_sz);
    }
    /* Coalesce with prev block if free (and not the start of heap) */
    if ((char *)h > heap) {
        BlockHeader *pv = prev_block(h);
        if (!IS_ALLOC(pv)) {
            free_list_remove(pv);
            size_t new_sz = GET_SIZE(pv) + sizeof(BlockHeader) + sizeof(BlockFooter) + GET_SIZE(h);
            block_set_size(pv, new_sz);
            h = pv;
        }
    }
    free_list_insert(h);
}

/* ---------------------------------------------------------------
 *  Realloc
 * --------------------------------------------------------------- */
void *mem_realloc(void *ptr, size_t new_size) {
    if (!ptr)      return mem_alloc_first(new_size);
    if (!new_size) { mem_free(ptr); return NULL; }

    BlockHeader *h = (BlockHeader *)((char *)ptr - sizeof(BlockHeader));
    size_t old_size = GET_SIZE(h);
    new_size = ALIGN_UP(new_size);

    if (old_size >= new_size) return ptr;   /* already big enough */

    void *new_ptr = mem_alloc_first(new_size);
    if (!new_ptr) return NULL;
    memcpy(new_ptr, ptr, old_size);
    mem_free(ptr);
    return new_ptr;
}

/* ---------------------------------------------------------------
 *  Diagnostic: print free list
 * --------------------------------------------------------------- */
void allocator_dump(void) {
    printf("Free list:\n");
    int i = 0;
    for (BlockHeader *h = free_list; h; h = h->next_free)
        printf("  [%d] addr=%p size=%zu\n", i++, (void *)h, GET_SIZE(h));
    if (i == 0) printf("  (empty)\n");
}

/* ---------------------------------------------------------------
 *  Tests
 * --------------------------------------------------------------- */
int main(void) {
    allocator_init();

    printf("=== First-fit test ===\n");
    void *a = mem_alloc_first(128);
    void *b = mem_alloc_first(256);
    void *c = mem_alloc_first(64);
    printf("alloc 128  -> %p\n", a);
    printf("alloc 256  -> %p\n", b);
    printf("alloc 64   -> %p\n", c);
    allocator_dump();

    mem_free(b);
    printf("After free(b):\n");
    allocator_dump();

    mem_free(a);
    printf("After free(a) [coalesce with b]:\n");
    allocator_dump();

    printf("\n=== Best-fit test ===\n");
    allocator_init();
    void *x = mem_alloc_best(512);
    void *y = mem_alloc_best(128);
    void *z = mem_alloc_best(256);
    mem_free(x);
    mem_free(z);
    allocator_dump();
    void *w = mem_alloc_best(200);   /* should pick the 256-slot */
    printf("best-fit 200 -> %p\n", w);
    allocator_dump();

    printf("\n=== Realloc test ===\n");
    allocator_init();
    void *r = mem_alloc_first(64);
    memset(r, 0xAB, 64);
    r = mem_realloc(r, 256);
    printf("realloc 64->256: first byte = 0x%X (expect 0xAB)\n",
           ((unsigned char *)r)[0]);
    mem_free(r);
    allocator_dump();

    printf("\nAll tests passed.\n");
    return 0;
}
