#ifdef __clang__
#pragma STDC FP_CONTRACT OFF
#endif
/* Prints a hash of what every shared algorithm makes of fixed inputs, one "name hash" per line.
 *
 * check_shared.ps1 builds this twice on Windows: as Windows uses the shared code (assembly
 * rasterizer, SSE2) and as every other system does (MICA_PORTABLE). Both must print what
 * shared_golden.txt says, and so must the build on a Mac. An argument picks cases by their first
 * letters. */
#include "shared_cases.h"
#include <inttypes.h>
#include <stdio.h>

int main(int argc, char **argv)
{
    const SharedCase *const groups[] = {kDrawCases, kPictureCases, kTextCases, kHistoryCases, kScrollCases, kS9Cases};
    for (int g = 0; g < COUNTOF(groups); g++)
        for (const SharedCase *c = groups[g]; c->name; c++) {
            if (argc > 1 && strncmp(c->name, argv[1], strlen(argv[1])))
                continue;
            Hash h = {0xCBF29CE484222325ull};
            c->run(&h);
            printf("%s %016" PRIx64 "\n", c->name, h.v);
            fflush(stdout);
        }
    return 0;
}
