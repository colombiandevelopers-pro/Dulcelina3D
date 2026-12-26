/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * main_win32.c - Capa de plataforma para Windows (MinGW-w64).
 *
 * Responsabilidades (unica parte dependiente del sistema en escritorio):
 *   - Ventana Win32 y presentacion del framebuffer 8bpp escalado x3.
 *   - Teclado -> mw_keys[].
 *   - Reloj de alta resolucion -> dt en punto fijo.
 *
 * No hay OpenGL ni SDL: el objetivo es validar el rasterizador por software
 * y servir de referencia visual para los ports de consola.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>

#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#include "mw_app.h"
#include "mw_render.h"
#include "mw_input.h"
#include "mw_palette.h"
#include "mw_fixed.h"
#include "mw_gl.h"
#ifdef MW_ENABLE_VULKAN
#include "mw_vk.h"
#endif
#include "mw_audio.h"
#include "mw_pack.h"
#include "mw_map.h"

#define WIN_W (MW_SCREEN_W * MW_WIN_SCALE)
#define WIN_H (MW_SCREEN_H * MW_WIN_SCALE)

#ifndef MW_DEFAULT_SCENE
#define MW_DEFAULT_SCENE 0
#endif

#if MW_DEFAULT_SCENE == 2
#  define MW_WINDOW_TITLE "MOTOR3D - Mini Planetas"
#elif MW_DEFAULT_SCENE == 3
#  define MW_WINDOW_TITLE "MOTOR3D - Galeria de Modelos 3D"
#elif MW_DEFAULT_SCENE == 6
#  define MW_WINDOW_TITLE "MOTOR3D - Planeta Cubo-Esfera (6 Islas)"
#else
#  define MW_WINDOW_TITLE "MOTOR3D - Mundo Abierto"
#endif

static u8 g_keys[MW_KEY_COUNT];
static BITMAPINFO g_bmi;
static u32 g_pixels[WIN_W * WIN_H];
static int g_running = 1;
static int g_use_gl;
static int g_use_vk;
static int g_mouse_x = MW_SCREEN_W / 2;
static int g_mouse_y = MW_SCREEN_H / 2;
static u8 g_mouse_buttons;

/* Pack de assets opcional (--pack). El buffer es propiedad de la plataforma. */
#define MW_PACK_MEM_SIZE (512u * 1024u)
static u8 g_pack_mem[MW_PACK_MEM_SIZE];
static mw_pack g_pack;

/* Backend de audio del escritorio (sintesis + waveOut/winmm). */
void mw_audio_win32_init(void);
void mw_audio_win32_sink(int sfx);
void mw_audio_win32_tick(void);
void mw_audio_win32_shutdown(void);

static void set_key(int key, int down)
{
    if (key >= 0 && key < MW_KEY_COUNT)
        g_keys[key] = (u8)(down ? 1 : 0);
}

/* Coordenadas de raton en pixeles del framebuffer (320x200). */
static void set_mouse_pos(LPARAM lp)
{
    int x = (int)(short)LOWORD(lp) / MW_WIN_SCALE;
    int y = (int)(short)HIWORD(lp) / MW_WIN_SCALE;

    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x > MW_SCREEN_W - 1) x = MW_SCREEN_W - 1;
    if (y > MW_SCREEN_H - 1) y = MW_SCREEN_H - 1;
    g_mouse_x = x;
    g_mouse_y = y;
}

static int map_vk(WPARAM vk)
{
    switch (vk) {
    case 'W': return MW_KEY_W;
    case 'A': return MW_KEY_A;
    case 'S': return MW_KEY_S;
    case 'D': return MW_KEY_D;
    case 'Q': return MW_KEY_Q;
    case 'E': return MW_KEY_E;
    case VK_UP: return MW_KEY_UP;
    case VK_DOWN: return MW_KEY_DOWN;
    case VK_LEFT: return MW_KEY_LEFT;
    case VK_RIGHT: return MW_KEY_RIGHT;
    case VK_SPACE: return MW_KEY_SPACE;
    case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT: return MW_KEY_SHIFT;
    case VK_TAB: return MW_KEY_TAB;
    case VK_ESCAPE: return MW_KEY_ESC;
    case VK_F1: return MW_KEY_F1;
    case 'R': return MW_KEY_R;
    case 'F': return MW_KEY_F;
    case 'G': return MW_KEY_G;
    case 'M': return MW_KEY_M;
    case VK_F5: return MW_KEY_F5;
    case VK_F9: return MW_KEY_F9;
    case 'H': return MW_KEY_H;
    case 'T': return MW_KEY_T;
    case 'I': return MW_KEY_I;
    case 'U': return MW_KEY_U;
    case '1': return MW_KEY_1;
    case '2': return MW_KEY_2;
    case '3': return MW_KEY_3;
    case 'J': return MW_KEY_J;
    case 'N': return MW_KEY_N;
    default: return -1;
    }
}

static mw_map g_map;

static void map_render_cb(const mw_camera *cam, const void *user)
{
    mw_map_render((const mw_map *)user, cam, 0);
}

/* Busca "--nombre valor" o "--nombre=valor" en la linea de comandos. */
static const char *arg_value(const char *cmdline, const char *name)
{
    const char *p = cmdline;
    size_t n = strlen(name);

    while (p && *p) {
        p = strstr(p, name);
        if (!p)
            return MW_NULL;
        if ((p == cmdline || p[-1] == ' ' || p[-1] == '-' ||
             p[-1] == '/' || p[-1] == '=') &&
            (p[n] == ' ' || p[n] == '=' || p[n] == '\0')) {
            p += n;
            while (*p == ' ' || *p == '=')
                ++p;
            return p;
        }
        p += n;
    }
    return MW_NULL;
}

static int arg_int(const char *cmdline, const char *name, int def)
{
    const char *p = arg_value(cmdline, name);
    if (!p || (*p < '0' || *p > '9'))
        return def;
    return atoi(p);
}

/* Entero sin signo (semillas de 32 bits): acepta decimal o 0x... */
static u32 arg_uint(const char *cmdline, const char *name, u32 def)
{
    const char *p = arg_value(cmdline, name);
    char *end = NULL;
    unsigned long v;

    if (!p || (*p < '0' || *p > '9'))
        return def;
    v = strtoul(p, &end, 0);
    if (end == p)
        return def;
    return (u32)v;
}

static int arg_is(const char *cmdline, const char *name, const char *value)
{
    const char *p = arg_value(cmdline, name);
    size_t n = strlen(value);

    if (!p)
        return 0;
    return _strnicmp(p, value, n) == 0 &&
           (p[n] == '\0' || p[n] == ' ');
}

static void present(HWND hwnd)
{
    HDC hdc;
    int x, y;

    for (y = 0; y < WIN_H; ++y) {
        const u8 *src = &mw_fb[(y / MW_WIN_SCALE) * MW_SCREEN_W];
        u32 *dst = &g_pixels[y * WIN_W];
        for (x = 0; x < WIN_W; ++x)
            dst[x] = mw_pal_rgb[src[x / MW_WIN_SCALE]];
    }

    hdc = GetDC(hwnd);
    if (hdc) {
        SetDIBitsToDevice(hdc, 0, 0, WIN_W, WIN_H,
                          0, 0, 0, WIN_H, g_pixels, &g_bmi,
                          DIB_RGB_COLORS);
        ReleaseDC(hwnd, hdc);
    }
}

static int save_fb_ppm(const char *path)
{
    FILE *f = fopen(path, "wb");
    int i;

    if (!f)
        return 0;
    fprintf(f, "P6\n%d %d\n255\n", MW_SCREEN_W, MW_SCREEN_H);
    for (i = 0; i < MW_FB_PIXELS; ++i) {
        u32 c = mw_pal_rgb[mw_fb[i]];
        u8 rgb[3];
        rgb[0] = (u8)((c >> 16) & 0xFF);
        rgb[1] = (u8)((c >> 8) & 0xFF);
        rgb[2] = (u8)(c & 0xFF);
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
    return 1;
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CLOSE:
        g_running = 0;
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE:
#ifdef MW_ENABLE_VULKAN
        if (g_use_vk && mw_vk_ready())
            mw_vk_resize();
#endif
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd, &ps);
        if (g_use_vk) {
#ifdef MW_ENABLE_VULKAN
            if (mw_vk_ready()) mw_vk_redraw();
#endif
        } else if (g_use_gl && mw_gl_ready())
            mw_gl_redraw();
        else
            present(hwnd);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_KEYDOWN:
        set_key(map_vk(wp), 1);
        return 0;
    case WM_KEYUP:
        set_key(map_vk(wp), 0);
        return 0;
    case WM_MOUSEMOVE:
        set_mouse_pos(lp);
        return 0;
    case WM_LBUTTONDOWN:
        SetCapture(hwnd);
        set_mouse_pos(lp);
        g_mouse_buttons |= 1;
        return 0;
    case WM_LBUTTONUP:
        set_mouse_pos(lp);
        g_mouse_buttons &= (u8)~1;
        ReleaseCapture();
        return 0;
    case WM_RBUTTONDOWN:
        SetCapture(hwnd);
        set_mouse_pos(lp);
        g_mouse_buttons |= 2;
        return 0;
    case WM_RBUTTONUP:
        set_mouse_pos(lp);
        g_mouse_buttons &= (u8)~2;
        ReleaseCapture();
        return 0;
    case WM_KILLFOCUS:
        memset(g_keys, 0, sizeof(g_keys));
        g_mouse_buttons = 0;
        return 0;
    default:
        break;
    }
    return DefWindowProc(hwnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmdline, int show)
{
    WNDCLASSA wc;
    HWND hwnd;
    RECT rc;
    MSG msg;
    LARGE_INTEGER freq, last, now;
    u32 tick = 0;
    int scene;
    int renderer = 0;      /* 0 = auto, 1 = OpenGL, 2 = software */
    int vsync;
    int want_vulkan = 0;
    char title[256];
    char shot_path[260];
    int shot_frames;
    int frame_no = 0;
    /* --fixedstep: dt = 1/60 s y tick = frame*16 ms, igual que headless.
     * Hace reproducibles las capturas (pruebas de paridad SW/GL). */
    int fixed_step = strstr(cmdline, "--fixedstep") != MW_NULL;

    (void)prev;

    SetProcessDPIAware();

    if (!mw_app_init()) {
        MessageBoxA(MW_NULL, "Fallo al inicializar el motor.", "MOTOR3D",
                    MB_OK | MB_ICONERROR);
        return 1;
    }

    mw_audio_init(mw_audio_win32_sink);
    mw_audio_win32_init();
    if (strstr(cmdline, "--mute") || strstr(cmdline, "--silent"))
        mw_audio_set_muted(1);

    {
        const char *pack = arg_value(cmdline, "pack");
        if (pack && pack[0] &&
            mw_pack_load_file(&g_pack, pack, g_pack_mem,
                              (u32)sizeof(g_pack_mem)))
            mw_pack_set_global(&g_pack);
    }

    /* Semilla de proyecto antes de inicializar la escena (editor / .bat). */
    {
        const char *p = arg_value(cmdline, "seed");
        if (p && *p >= '0' && *p <= '9')
            mw_app_set_seed(arg_uint(cmdline, "seed", 0));
    }

    /* Escena: --scene N (el ejecutable del planeta compila con 2 y el de
     * modelos con 3). */
    scene = arg_int(cmdline, "scene", MW_DEFAULT_SCENE);
    /* Mapa del editor: --map archivo.mwmap (o "ruta con espacios"). */
    {
        const char *mp = arg_value(cmdline, "map");
        if (mp && *mp) {
            char path[MAX_PATH];
            char err[160];
            size_t k = 0;
            char stop = ' ';
            if (*mp == '"') { stop = '"'; ++mp; }
            while (mp[k] && mp[k] != stop && k + 1 < sizeof(path)) {
                path[k] = mp[k];
                ++k;
            }
            path[k] = '\0';
            if (mw_map_load_file(&g_map, path, err, sizeof(err))) {
                fx sx, sy, sz;
                s32 syaw;
                mw_map_start(&g_map, &sx, &sy, &sz, &syaw);
                mw_app_set_custom_map(&g_map.pw, map_render_cb, &g_map,
                                      sx, sy, sz, syaw);
                mw_app_set_light_override(g_map.ambient);
                scene = 1;
            } else {
                char msg[MAX_PATH + 200];
                snprintf(msg, sizeof(msg), "No pude cargar el mapa:\n%s\n\n%s",
                         path, err);
                MessageBoxA(NULL, msg, "MOTOR3D", MB_OK | MB_ICONERROR);
            }
        }
    }
    mw_app_set_scene(scene);
    if (scene == 5) {
        if (strstr(cmdline, "--dungeon"))
            mw_app_dungeon_enter();
        else if (strstr(cmdline, "--inside")) {
            /* 0 = casa, 1 = posada (edificio 0 del poblado). */
            int kind = arg_int(cmdline, "inside-kind", 1);
            mw_app_town_enter(kind == 0 ? 1 : 0);
        } else if (strstr(cmdline, "--town")) {
            fx tx, tz;
            s32 yaw = 0;
            if (mw_app_town_door_info(0, &tx, &tz, &yaw)) {
                fx cx = tx + fx_mul(fx_sin(yaw), FX(9));
                fx cz = tz + fx_mul(fx_cos(yaw), FX(9));
                fx gy = mw_app_stream_height_at(cx, cz);
                mw_app_teleport(cx, gy + FX(2), cz,
                                fx_angle_norm(yaw + MW_HALF_TURN), 0);
            }
        }
        if (strstr(cmdline, "--inv"))
            mw_app_rpg_inventory(1);
        else if (strstr(cmdline, "--talk"))
            mw_app_rpg_dialog(3);
        {
            const char *npc = arg_value(cmdline, "npcfocus");
            if (npc)
                (void)mw_app_town_focus(atoi(npc));
        }
        if (strstr(cmdline, "--journal"))
            mw_app_quest_log(1);
        if (strstr(cmdline, "--quest"))
            (void)mw_quest_accept(mw_app_quest(), 4242u);
        if (strstr(cmdline, "--pause"))
            mw_app_pause(1);
        {
            const char *focus = arg_value(cmdline, "focus");
            if (strstr(cmdline, "--dungeon"))
                (void)mw_app_dungeon_set_floor(
                    arg_int(cmdline, "floor", 0));
            if (focus) {
                if (strncmp(focus, "door", 4) == 0)
                    mw_app_dungeon_focus(0);
                else if (strncmp(focus, "key", 3) == 0)
                    mw_app_dungeon_focus(1);
                else if (strncmp(focus, "trap", 4) == 0)
                    mw_app_dungeon_focus(2);
                else if (strncmp(focus, "boss", 4) == 0)
                    mw_app_dungeon_focus(3);
                else if (strncmp(focus, "stairs", 6) == 0)
                    mw_app_dungeon_focus(4);
            }
        }
    }
    /* Camara/posicion inicial (capturas y pruebas de paridad SW/GL). */
    {
        const char *cmp = arg_value(cmdline, "cam");
        double dx, dy, dz;
        int yy, pp;
        if (cmp && sscanf(cmp, "%lf,%lf,%lf,%d,%d", &dx, &dy, &dz, &yy, &pp) == 5)
            mw_app_teleport((fx)(dx * 65536.0), (fx)(dy * 65536.0),
                            (fx)(dz * 65536.0), yy, pp);
    }
    if (scene == 6) {
        const char *ap = arg_value(cmdline, "archi");
        double au = 32.0, av = 32.0;
        int af = 0, ay = 1024, apitch = -40;
        if (ap && sscanf(ap, "%d,%lf,%lf,%d,%d", &af, &au, &av, &ay,
                         &apitch) >= 4)
            mw_app_archi_place(af, (fx)(au * 65536.0), (fx)(av * 65536.0),
                               ay, apitch);
    }
    /* Orientacion inicial de camara para proyectos del editor. */
    if (scene != 2) {
        const char *yw = arg_value(cmdline, "yaw");
        const char *pw = arg_value(cmdline, "pitch");
        if ((yw && *yw >= '0' && *yw <= '9') ||
            (pw && (*pw == '-' || (*pw >= '0' && *pw <= '9'))))
            mw_app_set_view(yw ? atoi(yw) : 0, pw ? atoi(pw) : 0);
    }

    {
        const char *uw = arg_value(cmdline, "underwater");
        if ((uw && (uw[0] == '\0' || uw[0] == '1')) ||
            strstr(cmdline, "--underwater")) {
            mw_app_teleport(FX(0), FX(-3), FX(-88), 220, 100);
        }
    }
    {
        const char *lw = arg_value(cmdline, "light");
        const char *tw = arg_value(cmdline, "torch");
        const char *ww = arg_value(cmdline, "weather");
        if (lw)
            mw_app_set_light_override(atoi(lw));
        if (tw)
            mw_app_set_torch(atoi(tw));
        if (ww) {
            if (!strncmp(ww, "rain", 4))
                mw_app_set_weather(1);
            else if (!strncmp(ww, "snow", 4))
                mw_app_set_weather(2);
            else if (!strncmp(ww, "clear", 5))
                mw_app_set_weather(0);
        }
    }

    /* Backend: --renderer gl|opengl|sw|software|auto. Vulkan se acepta como
     * alias de hardware y usa OpenGL (el unico backend HW compilado). */
    vsync = arg_int(cmdline, "vsync", 1);
    if (arg_is(cmdline, "renderer", "sw") ||
        arg_is(cmdline, "renderer", "software"))
        renderer = 2;
    else if (arg_is(cmdline, "renderer", "gl") ||
             arg_is(cmdline, "renderer", "opengl"))
        renderer = 1;
    else if (arg_is(cmdline, "renderer", "vulkan") ||
             arg_is(cmdline, "renderer", "vk")) {
        renderer = 1;
        want_vulkan = 1;
    }

    shot_path[0] = '\0';
    {
        const char *p = arg_value(cmdline, "shot");
        size_t n = 0;
        if (p) {
            while (p[n] && p[n] != ' ' && n + 1 < sizeof(shot_path)) {
                shot_path[n] = p[n];
                ++n;
            }
            shot_path[n] = '\0';
        }
    }
    shot_frames = arg_int(cmdline, "frames", 30);
    if (shot_frames < 1)
        shot_frames = 1;

    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(MW_NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = "MW3DWindow";
    RegisterClassA(&wc);

    rc.left = 0; rc.top = 0; rc.right = WIN_W; rc.bottom = WIN_H;
    AdjustWindowRect(&rc, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU |
                     WS_MINIMIZEBOX, FALSE);

    hwnd = CreateWindowA("MW3DWindow", MW_WINDOW_TITLE,
                         WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU |
                         WS_MINIMIZEBOX,
                         CW_USEDEFAULT, CW_USEDEFAULT,
                         rc.right - rc.left, rc.bottom - rc.top,
                         MW_NULL, MW_NULL, inst, MW_NULL);
    if (!hwnd) {
        MessageBoxA(MW_NULL, "No se pudo crear la ventana.", "MOTOR3D",
                    MB_OK | MB_ICONERROR);
        return 1;
    }

    memset(&g_bmi, 0, sizeof(g_bmi));
    g_bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    g_bmi.bmiHeader.biWidth = WIN_W;
    g_bmi.bmiHeader.biHeight = -WIN_H;   /* top-down */
    g_bmi.bmiHeader.biPlanes = 1;
    g_bmi.bmiHeader.biBitCount = 32;
    g_bmi.bmiHeader.biCompression = BI_RGB;

    if (want_vulkan) {
#ifdef MW_ENABLE_VULKAN
        g_use_vk = mw_vk_init(hwnd, vsync);
#endif
        if (!g_use_vk && renderer != 2)
            g_use_gl = mw_gl_init(hwnd, vsync);
    } else if (renderer != 2) {
        g_use_gl = mw_gl_init(hwnd, vsync);
        if (!g_use_gl && renderer == 1) {
            MessageBoxA(hwnd,
                        "No se pudo crear el contexto OpenGL.\n"
                        "Se usara el rasterizador por software.",
                        "MOTOR3D", MB_OK | MB_ICONWARNING);
        }
    }
    if (g_use_vk) {
#ifdef MW_ENABLE_VULKAN
        snprintf(title, sizeof(title), "%s | VULKAN %s", MW_WINDOW_TITLE,
                 mw_vk_renderer_name());
#endif
    } else if (g_use_gl) {
        snprintf(title, sizeof(title), "%s | OPENGL %s", MW_WINDOW_TITLE,
                 mw_gl_renderer_name());
    } else {
        snprintf(title, sizeof(title), "%s | SOFTWARE", MW_WINDOW_TITLE);
    }
    SetWindowTextA(hwnd, title);

    if (want_vulkan && !g_use_vk) {
        MessageBoxA(hwnd,
                    "No se pudo inicializar Vulkan en este equipo.\n"
                    "Se usa OpenGL por hardware (misma HAL de render).",
                    "MOTOR3D", MB_OK | MB_ICONINFORMATION);
    }

    ShowWindow(hwnd, show);
    UpdateWindow(hwnd);

    timeBeginPeriod(1);
    QueryPerformanceFrequency(&freq);
    last.QuadPart = 0;

    while (g_running) {
        mw_input in;
        fx dt;
        s64 us;

        while (PeekMessage(&msg, MW_NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                g_running = 0;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        if (!g_running)
            break;

        QueryPerformanceCounter(&now);
        us = (now.QuadPart - last.QuadPart) * 1000000 / freq.QuadPart;
        if (last.QuadPart == 0) {
            last = now;
            continue;
        }
        if (us < 16600) {
            Sleep(1);
            continue;
        }
        last = now;

        if (fixed_step) {
            dt = FX_ONE / 60;
            tick = (u32)frame_no * 16u;
        } else {
            dt = (fx)((us << 16) / 1000000);
            tick += (u32)(us / 1000);
        }

        mw_input_update_mouse(&in, g_keys, g_mouse_x, g_mouse_y,
                              g_mouse_buttons);
        mw_app_frame(&in, dt, tick);
        mw_audio_win32_tick();
        if (mw_app_wants_quit())
            g_running = 0;

        mw_app_render();

        ++frame_no;
        if (shot_path[0] && frame_no >= shot_frames) {
            if (g_use_vk) {
#ifdef MW_ENABLE_VULKAN
                mw_vk_screenshot(shot_path);
#endif
            } else if (g_use_gl)
                mw_gl_screenshot(shot_path);
            else
                save_fb_ppm(shot_path);
            g_running = 0;
            break;
        }

        if (g_use_vk) {
#ifdef MW_ENABLE_VULKAN
            mw_vk_present();
#endif
        } else if (g_use_gl)
            mw_gl_present();
        else
            present(hwnd);
    }

#ifdef MW_ENABLE_VULKAN
    if (g_use_vk)
        mw_vk_shutdown();
#endif
    mw_gl_shutdown();
    mw_audio_win32_shutdown();
    mw_audio_shutdown();
    timeEndPeriod(1);
    return 0;
}
