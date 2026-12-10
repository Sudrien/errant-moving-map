/*
 * make_waypoints.c -- a waypoints.dat (m5tab5/main/waypoints.h's format,
 * the Tab5's and the CardputerZero's) from the command line, for the
 * screenshot script's saved points.
 *
 *   make_waypoints OUT name lat lon [name lat lon ...]
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <stdlib.h>

#include "waypoints.h"

int main(int argc, char **argv)
{
    if (argc < 5 || (argc - 2) % 3) {
        fprintf(stderr, "usage: %s OUT name lat lon [name lat lon ...]\n", argv[0]);
        return 2;
    }
    wp_list_t l;
    wp_init(&l);
    for (int i = 2; i + 2 < argc; i += 3)
        wp_add(&l, atof(argv[i + 1]), atof(argv[i + 2]), argv[i], 0);
    uint8_t buf[WP_FILE_MAX];
    const size_t n = wp_save(&l, buf, sizeof(buf));
    FILE *f = fopen(argv[1], "wb");
    if (!f || fwrite(buf, 1, n, f) != n || fclose(f) != 0) {
        perror(argv[1]);
        return 1;
    }
    return 0;
}
