#pragma once
#include <stddef.h>
#include <stdint.h>

/* The PC has one heap; the capability flags are accepted and ignored. */
#define MALLOC_CAP_DEFAULT  (1u << 0)
#define MALLOC_CAP_INTERNAL (1u << 1)
#define MALLOC_CAP_SPIRAM   (1u << 2)
#define MALLOC_CAP_8BIT     (1u << 3)

void *heap_caps_malloc(size_t size, uint32_t caps);
void *heap_caps_calloc(size_t n, size_t size, uint32_t caps);
void *heap_caps_aligned_calloc(size_t alignment, size_t n, size_t size, uint32_t caps);
void *heap_caps_realloc(void *ptr, size_t size, uint32_t caps);
size_t heap_caps_get_free_size(uint32_t caps);
