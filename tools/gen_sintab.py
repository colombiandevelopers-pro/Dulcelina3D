# Dulcelina 3d engine (c) copyright 2026 Colombian Developers
# Licensed under the GNU General Public License, version 2 (GPL-2.0).
# See LICENSE for details.
import math
n = 4096
vals = [max(-32767, min(32767, round(math.sin(2*math.pi*i/n)*32767))) for i in range(n)]
with open('src/core/mw_sintab.h', 'w', encoding='ascii') as f:
    f.write("/* mw_sintab.h - Tabla seno 4096 pasos (Q15), generada offline.\n * sin(2*pi*i/4096) * 32767. Se guarda en ROM: 8 KB.\n * NO editar a mano: regenerar con tools/gen_sintab.py. */\n#ifndef MW_SINTAB_H\n#define MW_SINTAB_H\n\nstatic const s16 mw_sin_q15[4096] = {\n")
    for i in range(0, n, 12):
        f.write('    ' + ', '.join('%6d' % v for v in vals[i:i+12]) + ',\n')
    f.write("};\n\n#endif\n")
print('ok')