#include "buddy.h"
#include <stdlib.h>
#include <stdint.h>

#define NULL ((void *)0)

static uint8_t *block_rank;    // rank at block head index (0 means not a head)
static uint8_t *block_alloc;   // 1 = allocated, 0 = free (only meaningful when block_rank!=0)
static char *base;
static int total_pages;
static int max_rank = 16; // ranks in [1,16], size in pages = 1<<(rank-1)

static inline int pages_for_rank(int r) { return 1 << (r - 1); }
static inline int page_index_from_ptr(void *p) {
    if (p == NULL || base == NULL) return -1;
    intptr_t d = (char *)p - base;
    if (d < 0) return -1;
    if (d % (1024 * 4) != 0) return -1;
    int idx = (int)(d / (1024 * 4));
    if (idx < 0 || idx >= total_pages) return -1;
    return idx;
}

static inline int compute_top_rank(int pages) {
    // largest r such that 1<<(r-1) == pages; if not exact power-of-two, return -1
    int r = 1;
    int s = 1;
    while (r < 16 && s < pages) { s <<= 1; r++; }
    return (s == pages) ? r : -1;
}

int init_page(void *p, int pgcount){
    // basic validation
    if (p == NULL || pgcount <= 0) return -EINVAL;

    // free previous state if any
    if (block_rank) { free(block_rank); block_rank = NULL; }
    if (block_alloc) { free(block_alloc); block_alloc = NULL; }

    base = (char *)p;
    total_pages = pgcount;

    block_rank = (uint8_t *)calloc((size_t)total_pages, sizeof(uint8_t));
    block_alloc = (uint8_t *)calloc((size_t)total_pages, sizeof(uint8_t));
    if (!block_rank || !block_alloc) return -ENOSPC;

    int top = compute_top_rank(total_pages);
    if (top < 0) return -EINVAL;
    max_rank = top; // set max rank to actual size

    // single free block covering entire memory
    block_rank[0] = (uint8_t)max_rank;
    block_alloc[0] = 0;

    return OK;
}

void *alloc_pages(int rank){
    if (rank < 1 || rank > max_rank) return ERR_PTR(-EINVAL);

    // find the smallest free block with rank >= desired
    for (int r = rank; r <= max_rank; ++r) {
        int sz = pages_for_rank(r);
        for (int i = 0; i < total_pages; i += 1) {
            if (block_rank[i] == r && block_alloc[i] == 0) {
                // split down to desired rank
                int cur_rank = r;
                int head = i;
                while (cur_rank > rank) {
                    int cur_sz = pages_for_rank(cur_rank);
                    int half = cur_sz / 2;
                    // replace current block with two free buddies of lower rank
                    block_rank[head] = (uint8_t)(cur_rank - 1);
                    block_alloc[head] = 0;
                    block_rank[head + half] = (uint8_t)(cur_rank - 1);
                    block_alloc[head + half] = 0;
                    cur_rank -= 1;
                    // continue splitting the left half (head stays the same)
                }
                // allocate the final block
                block_alloc[head] = 1;
                return (void *)(base + (intptr_t)head * (1024 * 4));
            }
        }
    }
    return ERR_PTR(-ENOSPC);
}

int return_pages(void *p){
    int idx = page_index_from_ptr(p);
    if (idx < 0) return -EINVAL;
    if (block_rank[idx] == 0) return -EINVAL; // not a block head
    if (block_alloc[idx] == 0) return -EINVAL; // already free

    // free this block
    block_alloc[idx] = 0;
    int r = block_rank[idx];

    // try to coalesce upwards
    while (r < max_rank) {
        int sz = pages_for_rank(r);
        int buddy = idx ^ sz; // toggle the bit corresponding to this size
        // buddy must be within bounds and be a free block of same rank
        if (buddy < 0 || buddy >= total_pages) break;
        if (block_rank[buddy] != r || block_alloc[buddy] != 0) break;

        // merge into parent block
        int left = (buddy < idx) ? buddy : idx;
        // clear children heads
        block_rank[idx] = 0;
        block_rank[buddy] = 0;
        // create parent free block
        block_rank[left] = (uint8_t)(r + 1);
        block_alloc[left] = 0;

        idx = left;
        r += 1;
    }

    return OK;
}

int query_ranks(void *p){
    int idx = page_index_from_ptr(p);
    if (idx < 0) return -EINVAL;

    // find the block head covering idx by descending ranks
    for (int r = max_rank; r >= 1; --r) {
        int sz = pages_for_rank(r);
        int head = (idx / sz) * sz;
        if (head >= 0 && head < total_pages && block_rank[head] == r) {
            return r; // return rank regardless of alloc/free per spec
        }
    }
    return -EINVAL;
}

int query_page_counts(int rank){
    if (rank < 1 || rank > max_rank) return -EINVAL;
    int cnt = 0;
    for (int i = 0; i < total_pages; ++i) {
        if (block_rank[i] == rank && block_alloc[i] == 0) cnt++;
    }
    return cnt;
}
