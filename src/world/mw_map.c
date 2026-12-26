/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_map.c - Mapas editables: formato MWMAP 1, edicion y render.
 */
#include "mw_map.h"
#include "mw_texture.h"
#include "mw_interior.h"
#include "mw_dungeon.h"
#include "mw_file.h"
#include <string.h>

/* ------------------------------------------------------------------------- */
/* Tablas                                                                    */
/* ------------------------------------------------------------------------- */
static const struct { const char *id; int tex; } k_surf[] = {
    { "wall_a", MW_TEX_WALL_A },
    { "wall_b", MW_TEX_WALL_B },
    { "floor",  MW_TEX_FLOOR },
    { "ceil",   MW_TEX_CEIL },
    { "rock",   MW_TEX_ROCK },
    { "sand",   MW_TEX_SAND },
    { "grass",  MW_TEX_GRASS },
    { "snow",   MW_TEX_SNOW },
    { "lava",   MW_TEX_LAVA },
    { "road",   MW_TEX_ROAD },
    { "water",  MW_TEX_WATER }
};
#define SURF_N ((int)(sizeof(k_surf) / sizeof(k_surf[0])))

static const struct {
    const char *id;
    const char *label;
    int tex;            /* textura del billboard (-1 = solo marcador) */
    fx w, h;
} k_ent[MW_ENT_TYPES] = {
    { "start",    "Inicio",    -1,            0,        0 },
    { "exit",     "Salida",    MW_TEX_DOOR,   FX(1.8),  FX(2.6) },
    { "merchant", "Mercader",  MW_TEX_NPC,    FX(1.8),  FX(2.0) },
    { "npc",      "Aldeano",   MW_TEX_NPC,    FX(1.8),  FX(1.9) },
    { "chest",    "Cofre",     MW_TEX_CHEST,  FX(1.2),  FX(1.0) },
    { "enemy",    "Enemigo",   MW_TEX_ENEMY,  FX(1.6),  FX(1.9) },
    { "boss",     "Jefe",      MW_TEX_ENEMY,  FX(3.2),  FX(3.8) },
    { "key",      "Llave",     MW_TEX_KEY,    FX(0.8),  FX(0.8) },
    { "door",     "Puerta",    MW_TEX_DOOR,   FX(3.0),  FX(3.0) },
    { "trap",     "Trampa",    MW_TEX_TRAP,   FX(1.6),  FX(0.5) },
    { "stair",    "Escalera",  MW_TEX_STAIRS, FX(2.0),  FX(2.4) },
    { "light",    "Luz",       -1,            0,        0 }
};

int mw_map_surface_count(void) { return SURF_N; }

const char *mw_map_surface_name(int i)
{
    return (i >= 0 && i < SURF_N) ? k_surf[i].id : "wall_a";
}

int mw_map_surface_tex(int i)
{
    return (i >= 0 && i < SURF_N) ? k_surf[i].tex : MW_TEX_WALL_A;
}

int mw_map_surface_index(int tex)
{
    int i;
    for (i = 0; i < SURF_N; ++i)
        if (k_surf[i].tex == tex)
            return i;
    return 0;
}

const char *mw_map_ent_id(int t)
{
    return (t >= 0 && t < MW_ENT_TYPES) ? k_ent[t].id : "start";
}

const char *mw_map_ent_label(int t)
{
    return (t >= 0 && t < MW_ENT_TYPES) ? k_ent[t].label : "?";
}

int mw_map_ent_find(const char *id)
{
    int i;
    for (i = 0; i < MW_ENT_TYPES; ++i)
        if (!strcmp(k_ent[i].id, id))
            return i;
    return -1;
}

static int tex_from_token(const char *tok)
{
    int i;
    if (tok[0] >= '0' && tok[0] <= '9') {
        int v = 0;
        for (; *tok >= '0' && *tok <= '9'; ++tok)
            v = v * 10 + (*tok - '0');
        return (v >= 0 && v < MW_TEX_COUNT_ALL) ? v : -1;
    }
    for (i = 0; i < SURF_N; ++i)
        if (!strcmp(k_surf[i].id, tok))
            return k_surf[i].tex;
    return -1;
}

static const char *tex_to_token(int tex, char *buf)
{
    int i;
    for (i = 0; i < SURF_N; ++i)
        if (k_surf[i].tex == tex)
            return k_surf[i].id;
    buf[0] = (char)('0' + (tex / 100) % 10);
    buf[1] = (char)('0' + (tex / 10) % 10);
    buf[2] = (char)('0' + tex % 10);
    buf[3] = '\0';
    return buf;
}

/* ------------------------------------------------------------------------- */
/* Numeros decimales <-> punto fijo (sin coma flotante)                      */
/* ------------------------------------------------------------------------- */
static int parse_fx(const char *s, fx *out)
{
    int neg = 0;
    s64 ip = 0;
    s64 frac_num = 0, frac_den = 1;
    int digits = 0;

    if (*s == '-') { neg = 1; ++s; }
    else if (*s == '+') { ++s; }
    while (*s >= '0' && *s <= '9') {
        ip = ip * 10 + (*s - '0');
        if (ip > 30000)
            return 0;
        ++s;
        ++digits;
    }
    if (*s == '.') {
        ++s;
        while (*s >= '0' && *s <= '9') {
            if (frac_den < 1000000000LL) {
                frac_num = frac_num * 10 + (*s - '0');
                frac_den *= 10;
            }
            ++s;
            ++digits;
        }
    }
    if (digits == 0 || *s != '\0')
        return 0;
    {
        s64 raw = ip * 65536 + (frac_num * 65536 + frac_den / 2) / frac_den;
        *out = (fx)(neg ? -raw : raw);
    }
    return 1;
}

static int parse_int(const char *s, s32 *out)
{
    int neg = 0;
    s32 v = 0;
    int digits = 0;

    if (*s == '-') { neg = 1; ++s; }
    for (; *s >= '0' && *s <= '9'; ++s) {
        v = v * 10 + (*s - '0');
        if (v > 100000000)
            return 0;
        ++digits;
    }
    if (!digits || *s != '\0')
        return 0;
    *out = neg ? -v : v;
    return 1;
}

/* Escribe v con 5 decimales. Devuelve la longitud. */
static int fmt_fx(char *out, fx v)
{
    s64 a = v < 0 ? -(s64)v : (s64)v;
    s64 scaled = (a * 100000 + 32768) >> 16;
    char tmp[24];
    int n = 0, len = 0, i;
    s64 ip = scaled / 100000;
    s64 fr = scaled % 100000;

    if (v < 0 && scaled != 0)
        out[len++] = '-';
    if (ip == 0)
        tmp[n++] = '0';
    while (ip > 0) {
        tmp[n++] = (char)('0' + (int)(ip % 10));
        ip /= 10;
    }
    while (n > 0)
        out[len++] = tmp[--n];
    out[len++] = '.';
    for (i = 4; i >= 0; --i) {
        out[len + i] = (char)('0' + (int)(fr % 10));
        fr /= 10;
    }
    len += 5;
    /* Recorta ceros finales (deja al menos un decimal). */
    while (len > 2 && out[len - 1] == '0' && out[len - 2] != '.')
        --len;
    out[len] = '\0';
    return len;
}

static int fmt_int(char *out, s32 v)
{
    char tmp[16];
    int n = 0, len = 0;
    s64 a = v < 0 ? -(s64)v : (s64)v;

    if (v < 0)
        out[len++] = '-';
    if (a == 0)
        tmp[n++] = '0';
    while (a > 0) {
        tmp[n++] = (char)('0' + (int)(a % 10));
        a /= 10;
    }
    while (n > 0)
        out[len++] = tmp[--n];
    out[len] = '\0';
    return len;
}

/* ------------------------------------------------------------------------- */
/* Inicializacion                                                            */
/* ------------------------------------------------------------------------- */
void mw_map_init(mw_map *m)
{
    memset(m, 0, sizeof(*m));
    strcpy(m->name, "Mapa nuevo");
    m->ambient = 15;
    mw_portal_world_init(&m->pw);
}

int mw_map_add_sector(mw_map *m, fx x0, fx z0, fx x1, fx z1)
{
    mw_sector *s;
    int i;

    if (m->pw.sector_count >= MW_MAX_SECTORS || x1 <= x0 || z1 <= z0)
        return -1;
    s = &m->pw.sectors[m->pw.sector_count];
    memset(s, 0, sizeof(*s));
    s->minx = x0; s->minz = z0;
    s->maxx = x1; s->maxz = z1;
    s->miny = 0;
    s->maxy = FX(4.5);
    s->tex_floor = MW_TEX_FLOOR;
    s->tex_ceil = MW_TEX_CEIL;
    for (i = 0; i < 4; ++i) {
        s->tex_wall[i] = (i < 2) ? MW_TEX_WALL_A : MW_TEX_WALL_B;
        s->portal[i] = -1;
    }
    return m->pw.sector_count++;
}

void mw_map_new_room(mw_map *m)
{
    int i;
    mw_map_init(m);
    i = mw_map_add_sector(m, FX(-6), FX(-6), FX(6), FX(6));
    if (i >= 0) {
        mw_map_add_ent(m, MW_ENT_START, 0, 0);
        m->ents[0].yaw = 0;
    }
}

void mw_map_remove_portal(mw_map *m, int index)
{
    mw_portal_world *pw = &m->pw;
    int i, w;

    if (index < 0 || index >= pw->portal_count)
        return;
    for (i = 0; i < pw->sector_count; ++i)
        for (w = 0; w < 4; ++w) {
            if (pw->sectors[i].portal[w] == index)
                pw->sectors[i].portal[w] = -1;
            else if (pw->sectors[i].portal[w] > index)
                pw->sectors[i].portal[w]--;
        }
    for (i = index; i + 1 < pw->portal_count; ++i)
        pw->portals[i] = pw->portals[i + 1];
    pw->portal_count--;
    memset(&pw->portals[pw->portal_count], 0, sizeof(mw_portal));
}

void mw_map_remove_sector(mw_map *m, int index)
{
    mw_portal_world *pw = &m->pw;
    int i, w;

    if (index < 0 || index >= pw->sector_count)
        return;
    /* Quita sus portales (de atras adelante para no desplazar indices). */
    for (i = pw->portal_count - 1; i >= 0; --i)
        if (pw->portals[i].a == index || pw->portals[i].b == index)
            mw_map_remove_portal(m, i);
    for (i = index; i + 1 < pw->sector_count; ++i)
        pw->sectors[i] = pw->sectors[i + 1];
    pw->sector_count--;
    memset(&pw->sectors[pw->sector_count], 0, sizeof(mw_sector));
    for (i = 0; i < pw->portal_count; ++i) {
        if (pw->portals[i].a > index) pw->portals[i].a--;
        if (pw->portals[i].b > index) pw->portals[i].b--;
    }
    (void)w;
}

int mw_map_add_portal(mw_map *m, int a, int wall_a, int b, int wall_b,
                      fx u0, fx u1, fx v0, fx v1)
{
    mw_portal_world *pw = &m->pw;
    mw_portal *p;
    int idx;

    if (a < 0 || b < 0 || a >= pw->sector_count || b >= pw->sector_count ||
        a == b || wall_a < 0 || wall_a > 3 || wall_b < 0 || wall_b > 3 ||
        pw->portal_count >= MW_MAX_PORTALS)
        return -1;
    if (pw->sectors[a].portal[wall_a] >= 0 ||
        pw->sectors[b].portal[wall_b] >= 0)
        return -1;
    idx = pw->portal_count++;
    p = &pw->portals[idx];
    p->a = (u8)a; p->b = (u8)b;
    p->wall_a = (u8)wall_a; p->wall_b = (u8)wall_b;
    p->u0 = u0; p->u1 = u1; p->v0 = v0; p->v1 = v1;
    pw->sectors[a].portal[wall_a] = (s8)idx;
    pw->sectors[b].portal[wall_b] = (s8)idx;
    return idx;
}

int mw_map_add_ent(mw_map *m, int type, fx x, fx z)
{
    mw_map_ent *e;

    if (m->ent_count >= MW_MAP_MAX_ENTS || type < 0 || type >= MW_ENT_TYPES)
        return -1;
    if (type == MW_ENT_START) {
        /* Solo hay un inicio: reutiliza el existente. */
        int i;
        for (i = 0; i < m->ent_count; ++i)
            if (m->ents[i].type == MW_ENT_START) {
                m->ents[i].x = x;
                m->ents[i].z = z;
                return i;
            }
    }
    e = &m->ents[m->ent_count];
    memset(e, 0, sizeof(*e));
    e->type = (u8)type;
    e->x = x;
    e->z = z;
    if (type == MW_ENT_LIGHT) {
        e->y = FX(2.5);
        e->arg = 12;
    }
    return m->ent_count++;
}

void mw_map_remove_ent(mw_map *m, int index)
{
    int i;
    if (index < 0 || index >= m->ent_count)
        return;
    for (i = index; i + 1 < m->ent_count; ++i)
        m->ents[i] = m->ents[i + 1];
    m->ent_count--;
    memset(&m->ents[m->ent_count], 0, sizeof(mw_map_ent));
}

/* ------------------------------------------------------------------------- */
/* Geometria compartida entre sectores                                       */
/* ------------------------------------------------------------------------- */
#define WALL_TOL (FX_ONE / 16)

static fx fx_absv(fx v) { return v < 0 ? -v : v; }
static fx fx_max2(fx a, fx b) { return a > b ? a : b; }
static fx fx_min2(fx a, fx b) { return a < b ? a : b; }

static fx wall_plane_of(const mw_sector *s, int wall)
{
    switch (wall) {
    case MW_WALL_NX: return s->minx;
    case MW_WALL_PX: return s->maxx;
    case MW_WALL_NZ: return s->minz;
    default:         return s->maxz;
    }
}

static void wall_urange(const mw_sector *s, int wall, fx *lo, fx *hi)
{
    if (wall == MW_WALL_NX || wall == MW_WALL_PX) {
        *lo = s->minz; *hi = s->maxz;
    } else {
        *lo = s->minx; *hi = s->maxx;
    }
}

static int wall_opposite(int wall)
{
    return wall ^ 1;
}

/*
 * Tramo comun de la pared 'wall' del sector a con el sector b. Devuelve 1 si
 * las paredes coinciden en el espacio y se solapan en u y en altura.
 */
static int shared_span(const mw_sector *a, int wall, const mw_sector *b,
                       fx *u_lo, fx *u_hi, fx *v_lo, fx *v_hi)
{
    fx alo, ahi, blo, bhi;

    if (fx_absv(wall_plane_of(a, wall) -
                wall_plane_of(b, wall_opposite(wall))) > WALL_TOL)
        return 0;
    wall_urange(a, wall, &alo, &ahi);
    wall_urange(b, wall_opposite(wall), &blo, &bhi);
    *u_lo = fx_max2(alo, blo);
    *u_hi = fx_min2(ahi, bhi);
    *v_lo = fx_max2(a->miny, b->miny);
    *v_hi = fx_min2(a->maxy, b->maxy);
    return *u_hi - *u_lo >= FX(0.5) && *v_hi - *v_lo >= FX(0.5);
}

int mw_map_wall_between(const mw_map *m, fx x, fx z, fx tol,
                        int *a, int *wall_a, int *b, int *wall_b,
                        fx *u_min, fx *u_max)
{
    const mw_portal_world *pw = &m->pw;
    int i, j, w;
    int best = 0;
    fx best_d = tol + 1;

    for (i = 0; i < pw->sector_count; ++i) {
        for (w = 0; w < 4; ++w) {
            const mw_sector *sa = &pw->sectors[i];
            fx plane = wall_plane_of(sa, w);
            fx d = (w < 2) ? fx_absv(x - plane) : fx_absv(z - plane);
            fx along = (w < 2) ? z : x;
            if (d > tol || d >= best_d)
                continue;
            for (j = 0; j < pw->sector_count; ++j) {
                fx ul, uh, vl, vh;
                if (j == i)
                    continue;
                if (!shared_span(sa, w, &pw->sectors[j], &ul, &uh, &vl, &vh))
                    continue;
                if (along < ul - tol || along > uh + tol)
                    continue;
                best = 1;
                best_d = d;
                *a = i; *wall_a = w;
                *b = j; *wall_b = wall_opposite(w);
                *u_min = ul; *u_max = uh;
            }
        }
    }
    return best;
}

int mw_map_fix_portals(mw_map *m)
{
    mw_portal_world *pw = &m->pw;
    int removed = 0;
    int i;

    for (i = pw->portal_count - 1; i >= 0; --i) {
        mw_portal *p = &pw->portals[i];
        fx ul, uh, vl, vh;
        if (p->a >= pw->sector_count || p->b >= pw->sector_count ||
            p->wall_b != wall_opposite(p->wall_a) ||
            !shared_span(&pw->sectors[p->a], p->wall_a, &pw->sectors[p->b],
                         &ul, &uh, &vl, &vh)) {
            mw_map_remove_portal(m, i);
            removed++;
            continue;
        }
        /* Recoloca la apertura dentro del tramo comun. */
        if (p->u0 < ul) p->u0 = ul;
        if (p->u1 > uh) p->u1 = uh;
        if (p->u1 - p->u0 < FX(0.5)) {
            fx c = (ul + uh) / 2;
            p->u0 = c - FX(0.25);
            p->u1 = c + FX(0.25);
            if (p->u0 < ul) p->u0 = ul;
            if (p->u1 > uh) p->u1 = uh;
        }
        if (p->v0 < vl) p->v0 = vl;
        if (p->v1 > vh) p->v1 = vh;
        if (p->v1 - p->v0 < FX(0.5)) {
            p->v0 = vl;
            p->v1 = vh;
        }
    }
    return removed;
}

int mw_map_sector_at(const mw_map *m, fx x, fx z)
{
    int i;
    for (i = 0; i < m->pw.sector_count; ++i) {
        const mw_sector *s = &m->pw.sectors[i];
        if (x >= s->minx && x <= s->maxx && z >= s->minz && z <= s->maxz)
            return i;
    }
    return -1;
}

/* ------------------------------------------------------------------------- */
/* Validacion                                                                */
/* ------------------------------------------------------------------------- */
static void msg_add(char *msg, size_t cap, int *count, const char *text,
                    int a, int b)
{
    size_t used = strlen(msg);
    char num[16];
    size_t k;

    (*count)++;
    if (used + 8 >= cap)
        return;
    for (k = 0; text[k] && used + 2 < cap; ++k)
        msg[used++] = text[k];
    if (a >= 0 && used + 8 < cap) {
        msg[used++] = ' ';
        msg[used++] = '#';
        fmt_int(num, a);
        for (k = 0; num[k]; ++k)
            msg[used++] = num[k];
        if (b >= 0) {
            msg[used++] = '/';
            fmt_int(num, b);
            for (k = 0; num[k]; ++k)
                msg[used++] = num[k];
        }
    }
    if (used + 2 < cap)
        msg[used++] = '\n';
    msg[used] = '\0';
}

int mw_map_validate(const mw_map *m, char *msg, size_t cap)
{
    const mw_portal_world *pw = &m->pw;
    int count = 0, i, j, has_start = 0;

    if (msg && cap)
        msg[0] = '\0';
    else
        msg = NULL;
#define PROBLEM(text, a, b)                                              \
    do {                                                                 \
        if (msg) msg_add(msg, cap, &count, text, a, b); else count++;    \
    } while (0)

    if (pw->sector_count == 0)
        PROBLEM("El mapa no tiene salas", -1, -1);
    for (i = 0; i < pw->sector_count; ++i) {
        const mw_sector *s = &pw->sectors[i];
        if (s->maxx - s->minx < FX(1) || s->maxz - s->minz < FX(1) ||
            s->maxy - s->miny < FX(1.5))
            PROBLEM("Sala demasiado pequena", i, -1);
        for (j = i + 1; j < pw->sector_count; ++j) {
            const mw_sector *t = &pw->sectors[j];
            if (s->minx + WALL_TOL < t->maxx && t->minx + WALL_TOL < s->maxx &&
                s->minz + WALL_TOL < t->maxz && t->minz + WALL_TOL < s->maxz &&
                s->miny + WALL_TOL < t->maxy && t->miny + WALL_TOL < s->maxy)
                PROBLEM("Salas solapadas", i, j);
        }
    }
    for (i = 0; i < pw->portal_count; ++i) {
        const mw_portal *p = &pw->portals[i];
        fx ul, uh, vl, vh;
        if (p->a >= pw->sector_count || p->b >= pw->sector_count || p->a == p->b) {
            PROBLEM("Portal con salas invalidas", i, -1);
            continue;
        }
        if (p->wall_b != wall_opposite(p->wall_a) ||
            !shared_span(&pw->sectors[p->a], p->wall_a, &pw->sectors[p->b],
                         &ul, &uh, &vl, &vh)) {
            PROBLEM("Portal sin pared comun", i, -1);
            continue;
        }
        if (p->u1 <= p->u0 || p->v1 <= p->v0 ||
            p->u0 < ul - WALL_TOL || p->u1 > uh + WALL_TOL ||
            p->v0 < vl - WALL_TOL || p->v1 > vh + WALL_TOL)
            PROBLEM("Portal fuera de la pared", i, -1);
    }
    for (i = 0; i < m->ent_count; ++i) {
        const mw_map_ent *e = &m->ents[i];
        if (e->type == MW_ENT_START)
            has_start = 1;
        if (mw_map_sector_at(m, e->x, e->z) < 0)
            PROBLEM("Objeto fuera de las salas", i, -1);
    }
    if (!has_start)
        PROBLEM("Falta el punto de inicio", -1, -1);
#undef PROBLEM
    return count;
}

void mw_map_start(const mw_map *m, fx *x, fx *y, fx *z, s32 *yaw)
{
    int i;

    for (i = 0; i < m->ent_count; ++i)
        if (m->ents[i].type == MW_ENT_START) {
            const mw_map_ent *e = &m->ents[i];
            int sid = mw_map_sector_at(m, e->x, e->z);
            fx floor_y = sid >= 0 ? m->pw.sectors[sid].miny : 0;
            *x = e->x;
            *z = e->z;
            *y = floor_y + FX(1.7) + e->y;
            *yaw = e->yaw & (MW_TURN - 1);
            return;
        }
    if (m->pw.sector_count > 0) {
        const mw_sector *s = &m->pw.sectors[0];
        *x = (s->minx + s->maxx) / 2;
        *z = (s->minz + s->maxz) / 2;
        *y = s->miny + FX(1.7);
    } else {
        *x = 0; *z = 0; *y = FX(1.7);
    }
    *yaw = 0;
}

/* ------------------------------------------------------------------------- */
/* Render                                                                    */
/* ------------------------------------------------------------------------- */
void mw_map_render(const mw_map *m, const mw_camera *cam, int markers)
{
    int i;

    for (i = 0; i < m->ent_count; ++i) {
        const mw_map_ent *e = &m->ents[i];
        if (e->type == MW_ENT_LIGHT && e->arg > 0) {
            int sid = mw_map_sector_at(m, e->x, e->z);
            fx base = sid >= 0 ? m->pw.sectors[sid].miny : 0;
            mw_render_add_light(e->x, base + e->y, e->z, FX(8),
                                e->arg > 15 ? 15 : e->arg);
        }
    }
    mw_portal_world_render(&m->pw, cam);
    mw_render_set_region(MW_NULL);
    for (i = 0; i < m->ent_count; ++i) {
        const mw_map_ent *e = &m->ents[i];
        int sid = mw_map_sector_at(m, e->x, e->z);
        fx base = sid >= 0 ? m->pw.sectors[sid].miny : 0;
        int t = e->type;

        if (t == MW_ENT_START || t == MW_ENT_LIGHT) {
            if (markers)
                mw_render_billboard(e->x, base + e->y, e->z,
                                    t == MW_ENT_START ? FX(0.6) : FX(0.5),
                                    t == MW_ENT_START ? FX(1.6) : FX(0.5),
                                    MW_TEX_BEACON, 15, 0);
            continue;
        }
        if (t == MW_ENT_KEY)
            mw_render_billboard(e->x, base + e->y + FX(0.6), e->z,
                                k_ent[t].w, k_ent[t].h, k_ent[t].tex, 14, 0);
        else
            mw_render_billboard(e->x, base + e->y, e->z, k_ent[t].w,
                                k_ent[t].h, k_ent[t].tex, 12, 0);
    }
}

/* ------------------------------------------------------------------------- */
/* Texto                                                                     */
/* ------------------------------------------------------------------------- */
typedef struct {
    char *buf;
    size_t cap;
    size_t len;
    int overflow;
} wbuf;

static void w_str(wbuf *w, const char *s)
{
    size_t n = strlen(s);
    if (w->len + n + 1 > w->cap) {
        w->overflow = 1;
        return;
    }
    memcpy(w->buf + w->len, s, n);
    w->len += n;
    w->buf[w->len] = '\0';
}

static void w_fx(wbuf *w, fx v)
{
    char tmp[32];
    fmt_fx(tmp, v);
    w_str(w, " ");
    w_str(w, tmp);
}

static void w_int(wbuf *w, s32 v)
{
    char tmp[16];
    fmt_int(tmp, v);
    w_str(w, " ");
    w_str(w, tmp);
}

size_t mw_map_write(const mw_map *m, char *buf, size_t cap)
{
    wbuf w;
    int i, k;
    char tb[8];

    w.buf = buf; w.cap = cap; w.len = 0; w.overflow = 0;
    if (cap)
        buf[0] = '\0';
    w_str(&w, "MWMAP 1\n");
    w_str(&w, "name ");
    w_str(&w, m->name);
    w_str(&w, "\nambient");
    w_int(&w, m->ambient);
    w_str(&w, "\n");
    for (i = 0; i < m->pw.sector_count; ++i) {
        const mw_sector *s = &m->pw.sectors[i];
        w_str(&w, "sector");
        w_fx(&w, s->minx); w_fx(&w, s->miny); w_fx(&w, s->minz);
        w_fx(&w, s->maxx); w_fx(&w, s->maxy); w_fx(&w, s->maxz);
        w_str(&w, " ");
        w_str(&w, tex_to_token(s->tex_floor, tb));
        w_str(&w, " ");
        w_str(&w, tex_to_token(s->tex_ceil, tb));
        for (k = 0; k < 4; ++k) {
            w_str(&w, " ");
            w_str(&w, tex_to_token(s->tex_wall[k], tb));
        }
        w_str(&w, "\n");
    }
    for (i = 0; i < m->pw.portal_count; ++i) {
        const mw_portal *p = &m->pw.portals[i];
        w_str(&w, "portal");
        w_int(&w, p->a); w_int(&w, p->wall_a);
        w_int(&w, p->b); w_int(&w, p->wall_b);
        w_fx(&w, p->u0); w_fx(&w, p->u1);
        w_fx(&w, p->v0); w_fx(&w, p->v1);
        w_str(&w, "\n");
    }
    for (i = 0; i < m->ent_count; ++i) {
        const mw_map_ent *e = &m->ents[i];
        w_str(&w, "ent ");
        w_str(&w, mw_map_ent_id(e->type));
        w_fx(&w, e->x); w_fx(&w, e->y); w_fx(&w, e->z);
        w_int(&w, e->yaw); w_int(&w, e->arg);
        w_str(&w, "\n");
    }
    return w.overflow ? 0 : w.len;
}

static void set_err(char *err, size_t cap, int line, const char *what)
{
    size_t n = 0;
    char num[16];

    if (!err || !cap)
        return;
    {
        const char *p = "linea ";
        while (*p && n + 1 < cap)
            err[n++] = *p++;
        fmt_int(num, line);
        for (p = num; *p && n + 1 < cap;)
            err[n++] = *p++;
        p = ": ";
        while (*p && n + 1 < cap)
            err[n++] = *p++;
        for (p = what; *p && n + 1 < cap;)
            err[n++] = *p++;
    }
    err[n] = '\0';
}

#define MAX_TOK 16

static int tokenize(char *line, char *tok[], int max)
{
    int n = 0;
    char *p = line;

    while (*p && n < max) {
        while (*p == ' ' || *p == '\t')
            ++p;
        if (!*p)
            break;
        tok[n++] = p;
        while (*p && *p != ' ' && *p != '\t')
            ++p;
        if (*p)
            *p++ = '\0';
    }
    return n;
}

int mw_map_parse(mw_map *m, const char *text, size_t len,
                 char *err, size_t errcap)
{
    char line[256];
    size_t pos = 0;
    int lineno = 0;
    int header = 0;

    mw_map_init(m);
    m->name[0] = '\0';
    if (err && errcap)
        err[0] = '\0';
    if (len > MW_MAP_TEXT_MAX) {
        set_err(err, errcap, 0, "archivo demasiado grande");
        return 0;
    }

    while (pos < len) {
        size_t n = 0;
        char *tok[MAX_TOK];
        int nt;

        while (pos < len && text[pos] != '\n') {
            if (n + 1 < sizeof(line) && text[pos] != '\r')
                line[n++] = text[pos];
            ++pos;
        }
        if (pos < len)
            ++pos;
        line[n] = '\0';
        lineno++;
        /* Nombre: el resto de la linea tal cual. */
        if (!strncmp(line, "name ", 5) && header) {
            size_t k = 0;
            char *s = line + 5;
            while (*s == ' ')
                ++s;
            while (s[k] && k + 1 < MW_MAP_NAME_MAX) {
                m->name[k] = s[k];
                ++k;
            }
            m->name[k] = '\0';
            while (k > 0 && m->name[k - 1] == ' ')
                m->name[--k] = '\0';
            continue;
        }
        {
            char *hash = strchr(line, '#');
            if (hash)
                *hash = '\0';
        }
        nt = tokenize(line, tok, MAX_TOK);
        if (nt == 0)
            continue;
        if (!header) {
            s32 ver = 0;
            if (strcmp(tok[0], "MWMAP") != 0 || nt < 2 ||
                !parse_int(tok[1], &ver) || ver != 1) {
                set_err(err, errcap, lineno,
                        "no es un mapa MWMAP 1 (cabecera incorrecta)");
                return 0;
            }
            header = 1;
            continue;
        }
        if (!strcmp(tok[0], "ambient")) {
            s32 v;
            if (nt < 2 || !parse_int(tok[1], &v)) {
                set_err(err, errcap, lineno, "ambient necesita un numero");
                return 0;
            }
            m->ambient = v < 0 ? 0 : (v > 15 ? 15 : v);
        } else if (!strcmp(tok[0], "sector")) {
            fx v[6];
            int t[6], k, idx;
            mw_sector *s;
            if (nt < 13) {
                set_err(err, errcap, lineno,
                        "sector: faltan campos (x0 y0 z0 x1 y1 z1 + 6 texturas)");
                return 0;
            }
            for (k = 0; k < 6; ++k)
                if (!parse_fx(tok[1 + k], &v[k])) {
                    set_err(err, errcap, lineno, "sector: numero invalido");
                    return 0;
                }
            for (k = 0; k < 6; ++k) {
                t[k] = tex_from_token(tok[7 + k]);
                if (t[k] < 0) {
                    set_err(err, errcap, lineno, "sector: textura desconocida");
                    return 0;
                }
            }
            if (v[3] <= v[0] || v[5] <= v[2] || v[4] <= v[1]) {
                set_err(err, errcap, lineno, "sector: tamano no positivo");
                return 0;
            }
            idx = mw_map_add_sector(m, v[0], v[2], v[3], v[5]);
            if (idx < 0) {
                set_err(err, errcap, lineno, "demasiados sectores");
                return 0;
            }
            s = &m->pw.sectors[idx];
            s->miny = v[1];
            s->maxy = v[4];
            s->tex_floor = (u8)t[0];
            s->tex_ceil = (u8)t[1];
            for (k = 0; k < 4; ++k)
                s->tex_wall[k] = (u8)t[2 + k];
        } else if (!strcmp(tok[0], "portal")) {
            s32 iv[4];
            fx fv[4];
            int k;
            if (nt < 9) {
                set_err(err, errcap, lineno,
                        "portal: faltan campos (a pa b pb u0 u1 v0 v1)");
                return 0;
            }
            for (k = 0; k < 4; ++k)
                if (!parse_int(tok[1 + k], &iv[k])) {
                    set_err(err, errcap, lineno, "portal: indice invalido");
                    return 0;
                }
            for (k = 0; k < 4; ++k)
                if (!parse_fx(tok[5 + k], &fv[k])) {
                    set_err(err, errcap, lineno, "portal: numero invalido");
                    return 0;
                }
            if (iv[0] < 0 || iv[2] < 0 || iv[0] >= m->pw.sector_count ||
                iv[2] >= m->pw.sector_count) {
                set_err(err, errcap, lineno,
                        "portal: sala inexistente (declara antes los sectores)");
                return 0;
            }
            if (mw_map_add_portal(m, iv[0], iv[1], iv[2], iv[3], fv[0], fv[1],
                                  fv[2], fv[3]) < 0) {
                set_err(err, errcap, lineno,
                        "portal: pared repetida, salas iguales o demasiados");
                return 0;
            }
        } else if (!strcmp(tok[0], "ent")) {
            int type, idx;
            fx x, y, z;
            s32 yaw = 0, arg = 0;
            if (nt < 5) {
                set_err(err, errcap, lineno, "ent: faltan campos (tipo x y z)");
                return 0;
            }
            type = mw_map_ent_find(tok[1]);
            if (type < 0) {
                set_err(err, errcap, lineno, "ent: tipo desconocido");
                return 0;
            }
            if (!parse_fx(tok[2], &x) || !parse_fx(tok[3], &y) ||
                !parse_fx(tok[4], &z) ||
                (nt > 5 && !parse_int(tok[5], &yaw)) ||
                (nt > 6 && !parse_int(tok[6], &arg))) {
                set_err(err, errcap, lineno, "ent: numero invalido");
                return 0;
            }
            idx = mw_map_add_ent(m, type, x, z);
            if (idx < 0) {
                set_err(err, errcap, lineno, "demasiadas entidades");
                return 0;
            }
            m->ents[idx].y = y;
            m->ents[idx].yaw = yaw & (MW_TURN - 1);
            m->ents[idx].arg = arg;
        } else {
            set_err(err, errcap, lineno, "instruccion desconocida");
            return 0;
        }
    }
    if (!header) {
        set_err(err, errcap, 0, "archivo vacio");
        return 0;
    }
    if (m->name[0] == '\0')
        strcpy(m->name, "Sin nombre");
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Archivos                                                                  */
/* ------------------------------------------------------------------------- */
int mw_map_load_file(mw_map *m, const char *path, char *err, size_t errcap)
{
    static char text[MW_MAP_TEXT_MAX + 1];
    mw_file f;
    long size;
    size_t got;

    if (!mw_file_open_read(&f, path)) {
        set_err(err, errcap, 0, "no se pudo abrir el archivo");
        return 0;
    }
    size = mw_file_size(&f);
    if (size <= 0 || size > MW_MAP_TEXT_MAX) {
        mw_file_close(&f);
        set_err(err, errcap, 0, "tamano de archivo invalido");
        return 0;
    }
    got = mw_file_read(&f, text, (size_t)size);
    mw_file_close(&f);
    if (got != (size_t)size) {
        set_err(err, errcap, 0, "lectura incompleta");
        return 0;
    }
    return mw_map_parse(m, text, got, err, errcap);
}

int mw_map_save_file(const mw_map *m, const char *path)
{
    static char text[MW_MAP_TEXT_MAX + 1];
    size_t n = mw_map_write(m, text, sizeof(text));
    mw_file f;
    size_t put;

    if (n == 0 || !mw_file_open_write(&f, path))
        return 0;
    put = mw_file_write(&f, text, n);
    mw_file_close(&f);
    return put == n;
}

/* ------------------------------------------------------------------------- */
/* Mapas de los ejemplos                                                     */
/* ------------------------------------------------------------------------- */
static void set_name(mw_map *m, const char *name)
{
    size_t k = 0;
    while (name[k] && k + 1 < MW_MAP_NAME_MAX) {
        m->name[k] = name[k];
        ++k;
    }
    m->name[k] = '\0';
}

static void add_start(mw_map *m, fx x, fx z, s32 yaw)
{
    int i = mw_map_add_ent(m, MW_ENT_START, x, z);
    if (i >= 0)
        m->ents[i].yaw = yaw & (MW_TURN - 1);
}

void mw_map_import_portal_demo(mw_map *m)
{
    mw_map_init(m);
    set_name(m, "Demo portales (escena 1)");
    mw_portal_world_build_demo(&m->pw);
    add_start(m, FX(-5), 0, 1024);
}

void mw_map_import_interior(mw_map *m, int kind)
{
    static mw_interior in;
    int i;

    mw_interior_build(&in, kind);
    mw_map_init(m);
    set_name(m, kind == 1 ? "Posada" : "Casa");
    m->pw = in.pw;
    add_start(m, in.exit_x, in.exit_z - FX(1.5), 2048);
    i = mw_map_add_ent(m, MW_ENT_EXIT, in.exit_x, in.exit_z);
    (void)i;
    mw_map_add_ent(m, MW_ENT_MERCHANT, in.merchant_x, in.merchant_z);
    mw_map_add_ent(m, MW_ENT_LIGHT, 0, 0);
}

void mw_map_import_dungeon(mw_map *m, u32 seed, int floor)
{
    static mw_dungeon d;
    int i, k;
    u32 s = seed ^ 0xD00D5EEDu;     /* misma formula que el juego */

    if (floor & 1)
        s ^= 0x9E3779B9u;
    mw_dungeon_build(&d, s);
    mw_map_init(m);
    set_name(m, floor ? "Mazmorra piso 2" : "Mazmorra piso 1");
    m->pw = d.pw;
    add_start(m, d.start_x, d.start_z, 0);
    mw_map_add_ent(m, MW_ENT_EXIT, d.exit_x, d.exit_z);
    for (i = 0; i < d.chest_count; ++i)
        mw_map_add_ent(m, MW_ENT_CHEST, d.chest_x[i], d.chest_z[i]);
    for (i = 0; i < d.enemy_count; ++i) {
        k = mw_map_add_ent(m, MW_ENT_ENEMY, d.enemies[i].x, d.enemies[i].z);
        if (k >= 0)
            m->ents[k].arg = d.enemies[i].type;
    }
    for (i = 0; i < d.door_count; ++i) {
        k = mw_map_add_ent(m, MW_ENT_DOOR, d.doors[i].x, d.doors[i].z);
        if (k >= 0)
            m->ents[k].arg = d.doors[i].axis;
    }
    for (i = 0; i < d.trap_count; ++i)
        mw_map_add_ent(m, MW_ENT_TRAP, d.traps[i].x, d.traps[i].z);
    for (i = 0; i < d.key_count; ++i)
        mw_map_add_ent(m, MW_ENT_KEY, d.keys[i].x, d.keys[i].z);
    if (d.boss.alive || d.boss.hp_max > 0)
        mw_map_add_ent(m, MW_ENT_BOSS, d.boss.x, d.boss.z);
    if (d.has_stair)
        mw_map_add_ent(m, MW_ENT_STAIR, d.stair_x, d.stair_z);
    /* Antorchas en el centro de cada sala para que el mapa se vea. */
    for (i = 0; i < d.pw.sector_count && i < 9; ++i) {
        const mw_sector *sc = &d.pw.sectors[i];
        if (sc->maxx - sc->minx >= FX(8) && sc->maxz - sc->minz >= FX(8)) {
            k = mw_map_add_ent(m, MW_ENT_LIGHT, (sc->minx + sc->maxx) / 2,
                               (sc->minz + sc->maxz) / 2);
            if (k >= 0)
                m->ents[k].arg = 9;
        }
    }
}
