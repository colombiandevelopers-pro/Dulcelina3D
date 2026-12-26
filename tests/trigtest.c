/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
#include <stdio.h>
#include "mw_fixed.h"

int main(void)
{
    FILE *f;
    int i;
    long long acc = 0;

    f = fopen("T0.TXT", "wb");
    if (f) { fputs("before trig", f); fclose(f); }

    fx_trig_init();

    f = fopen("T1.TXT", "wb");
    if (f) { fputs("after trig", f); fclose(f); }

    for (i = 0; i < MW_TURN; i += 7) {
        fx s = fx_sin(i);
        fx c = fx_cos(i);
        acc += ((long long)s * s + (long long)c * c) >> 16;
    }

    f = fopen("TRIGOK.TXT", "wb");
    if (f) {
        fprintf(f, "OK %lld sin129=%d\n", acc, (int)fx_sin(129));
        fclose(f);
    }
    return 0;
}
