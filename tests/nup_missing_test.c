/* (Longshot Trinity v0.8.97) nup_romfs_short over packages tests/test_nup_missing.py writes: whole, cut off, and none */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "../host/ps5/nup_romfs.c"

int main(int argc, char **argv) {
    uint64_t of = 0;
    if (argc < 2) return 2;
    if (!nup_romfs_open(argv[1])) return puts("none"), 0;
    const uint64_t n = nup_romfs_short(&of);
    printf("%llu of %llu\n", (unsigned long long)n, (unsigned long long)of);
    return 0;
}
