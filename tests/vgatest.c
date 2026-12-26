/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
#include <dpmi.h>
#include <go32.h>
#include <sys/nearptr.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    __dpmi_regs r;
    unsigned char *vga;
    int i;

    memset(&r, 0, sizeof(r));
    r.x.ax = 0x0013;
    __dpmi_int(0x10, &r);

    if (__djgpp_nearptr_enable() == 0) {
        printf("nearptr fail\n");
        return 1;
    }
    vga = (unsigned char *)(0xA0000 + __djgpp_conventional_base);
    memset(vga, 14, 64000);   /* amarillo */

    for (i = 0; i < 40; ++i) {
        volatile unsigned long spin;
        for (spin = 0; spin < 2000000UL; ++spin)
            ;
    }

    __djgpp_nearptr_disable();
    memset(&r, 0, sizeof(r));
    r.x.ax = 0x0003;
    __dpmi_int(0x10, &r);
    return 0;
}
