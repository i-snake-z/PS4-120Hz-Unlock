#pragma once

#include "store.h"

/*
 * The order of the grid: A to Z by the name the card shows. store_load() sorts
 * with order_cmp(), and the PC preview (tools/preview/preview.c) runs the same
 * function over a table of cases and over its own title list - so what
 * "alphabetical" means is written down in one place and checked there.
 */

/* <0, 0, >0: which of the two titles the grid puts first. A total order for
 * two different titles (the title id breaks the last tie), so the grid is the
 * same on every launch whatever order the directory was read in. */
int order_cmp(const Title *a, const Title *b);
