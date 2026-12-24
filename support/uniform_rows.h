/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef H700_UNIFORM_ROWS_H
#define H700_UNIFORM_ROWS_H

#include <stddef.h>
#include <string.h>

/*
 * Pack adjacent identical uniform ranges in place. The caller starts a fresh
 * table for every batch, binds the first row and rebinds on a slot change.
 * Each row has a stride of 1024 bytes. The GPU can read the first 992.
 * Supply n rows in storage and space for n unsigned indices in slots.
 */
static inline unsigned h700_uniform_rows(void *storage, unsigned n, unsigned *slots)
{
    enum { stride = 1024, visible = 992 };
    unsigned char *rows = storage;
    unsigned used = 0;
    for (unsigned i = 0; i < n; ++i) {
        unsigned char *row = rows + (size_t)i * stride;
        if (used == 0 || memcmp(rows + (size_t)(used - 1) * stride, row, visible) != 0) {
            if (used != i)
                memcpy(rows + (size_t)used * stride, row, stride);
            ++used;
        }
        slots[i] = used - 1;
    }
    return used;
}

#endif
