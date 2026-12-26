/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_audio_win32.c - Sink de audio para Windows.
 *
 * Sintetiza efectos PCM 8 bits mono al arrancar y los mezcla en un pequeño
 * anillo de buffers reproducido con waveOut. La musica es un arpegio
 * procedural de baja volumen que comparte la misma mezcla, de modo que los
 * efectos no cortan la melodia y no hacen falta hilos ni archivos externos.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>

#include <string.h>

#include "mw_audio.h"

#define MW_AUDIO_RATE   11025
#define MW_AUDIO_MAX    4096
#define MW_AUDIO_HDR    44

#define MW_MIX_BUFS     3
#define MW_MIX_SAMPLES  512
#define MW_VOICES       8

static u8  g_wav[MW_SFX_COUNT][MW_AUDIO_HDR + MW_AUDIO_MAX];
static u32 g_len[MW_SFX_COUNT];
static u32 g_rng;

typedef struct {
    const u8 *data;
    u32 len;
    u32 pos;
    int gain;
} mw_voice;

static HWAVEOUT g_dev;
static WAVEHDR  g_hdr[MW_MIX_BUFS];
static u8       g_mix[MW_MIX_BUFS][MW_MIX_SAMPLES];
static int      g_dev_ok;
static int      g_primed;
static mw_voice g_voices[MW_VOICES];
static u32      g_music_sample;
static u32      g_music_phase;
static u32      g_bass_phase;

static void put16(u8 *p, u32 v)
{
    p[0] = (u8)(v & 0xFF);
    p[1] = (u8)((v >> 8) & 0xFF);
}

static void put32(u8 *p, u32 v)
{
    p[0] = (u8)(v & 0xFF);
    p[1] = (u8)((v >> 8) & 0xFF);
    p[2] = (u8)((v >> 16) & 0xFF);
    p[3] = (u8)((v >> 24) & 0xFF);
}

static void wav_header(u8 *b, u32 samples)
{
    memcpy(b + 0, "RIFF", 4);
    put32(b + 4, 36 + samples);
    memcpy(b + 8, "WAVEfmt ", 8);
    put32(b + 16, 16);
    put16(b + 20, 1);               /* PCM */
    put16(b + 22, 1);               /* mono */
    put32(b + 24, MW_AUDIO_RATE);
    put32(b + 28, MW_AUDIO_RATE);   /* byte rate */
    put16(b + 32, 1);               /* block align */
    put16(b + 34, 8);               /* bits */
    memcpy(b + 36, "data", 4);
    put32(b + 40, samples);
}

static int noise(void)
{
    g_rng = g_rng * 1103515245u + 12345u;
    return (int)((g_rng >> 16) & 0xFF) - 128;
}

static u32 osc_step(u32 freq)
{
    return (freq << 16) / MW_AUDIO_RATE;
}

static int square(u32 phase)
{
    return (phase & 0x8000u) ? 1 : -1;
}

static int triangle(u32 phase)
{
    return ((int)(phase & 0xFFFFu) - 32768) / 256;
}

/* Genera un WAV PCM para el efecto indicado. */
static void synth(int id)
{
    u32 n;
    u32 i;
    u32 phase = 0;
    u32 phase2 = 0;
    int kind = 0;
    int ms = 120;
    int vol = 18;
    int sweep0 = 0, sweep1 = 0;
    u8 *body = g_wav[id] + MW_AUDIO_HDR;

    g_rng = 0x1234u + (u32)id * 977u;

    switch (id) {
    case MW_SFX_STEP:   ms = 55;  vol = 13; kind = 0; break;
    case MW_SFX_ATTACK: ms = 120; vol = 20; kind = 1; sweep0 = 760;
                        sweep1 = 280; break;
    case MW_SFX_HIT:    ms = 130; vol = 26; kind = 2; break;
    case MW_SFX_HURT:   ms = 190; vol = 27; kind = 1; sweep0 = 220;
                        sweep1 = 90; break;
    case MW_SFX_LOOT:   ms = 170; vol = 18; kind = 3; break;
    case MW_SFX_POTION: ms = 230; vol = 16; kind = 4; sweep0 = 480;
                        sweep1 = 980; break;
    case MW_SFX_DOOR:   ms = 210; vol = 20; kind = 5; break;
    case MW_SFX_LEVEL:  ms = 300; vol = 19; kind = 6; break;
    case MW_SFX_MAGIC:  ms = 270; vol = 18; kind = 1; sweep0 = 300;
                        sweep1 = 1150; break;
    default:            ms = 80;  vol = 12; kind = 0; break;
    }

    n = (u32)ms * MW_AUDIO_RATE / 1000u;
    if (n > MW_AUDIO_MAX)
        n = MW_AUDIO_MAX;

    for (i = 0; i < n; ++i) {
        int s = 0;
        int env;
        int atk = (int)(n / 10u);
        int rel = (int)(n / 3u);

        if (atk < 1) atk = 1;
        if (rel < 1) rel = 1;
        env = 256;
        if ((int)i < atk)
            env = (int)(256u * i / (u32)atk);
        else if ((int)i > (int)n - rel)
            env = (int)(256u * (n - i) / (u32)rel);
        if (env < 0) env = 0;

        switch (kind) {
        case 0: /* paso: ruido seco */
            s = noise();
            break;
        case 1: { /* barrido tonal + algo de ruido */
            u32 f = (u32)(sweep0 + ((sweep1 - sweep0) * (int)i) / (int)n);
            phase += osc_step(f);
            s = square(phase) * 110 + noise() / 5;
            break;
        }
        case 2: /* golpe: ruido y cuerpo grave */
            phase2 += osc_step(150);
            s = noise() * 3 / 4 + square(phase2) * 36;
            break;
        case 3: { /* botin: dos notas */
            u32 f = (i < n / 2) ? 880u : 1320u;
            phase += osc_step(f);
            s = square(phase) * 100;
            break;
        }
        case 4: { /* pocion: tono ascendente */
            u32 f = (u32)(sweep0 + ((sweep1 - sweep0) * (int)i) / (int)n);
            phase += osc_step(f);
            s = triangle(phase) * 120;
            break;
        }
        case 5: /* puerta: golpe grave y ruido */
            phase2 += osc_step(78);
            s = square(phase2) * 85 + noise() / 3;
            break;
        case 6: { /* subida de nivel: arpegio */
            static const u32 notes[4] = { 523, 659, 784, 1046 };
            u32 idx = (i * 4u) / n;
            if (idx > 3) idx = 3;
            phase += osc_step(notes[idx]);
            s = square(phase) * 95;
            break;
        }
        default:
            s = noise();
            break;
        }

        s = s * vol * env / (256 * 64);
        if (s > 127) s = 127;
        if (s < -127) s = -127;
        body[i] = (u8)(128 + s);
    }

    for (i = n; i < MW_AUDIO_MAX; ++i)
        body[i] = 128;

    wav_header(g_wav[id], n);
    g_len[id] = MW_AUDIO_HDR + n;
}

/* Melodia de fondo: escala menor, 16 pasos, con bajo cada cuatro pasos. */
static int music_render(void)
{
    static const u32 notes[16] = {
        220, 262, 330, 440, 392, 330, 262, 220,
        196, 247, 294, 392, 330, 294, 247, 196
    };
    u32 step;
    u32 t;
    int s, env;

    ++g_music_sample;
    step = (g_music_sample / 2600u) & 15u;
    t = g_music_sample % 2600u;

    g_music_phase += osc_step(notes[step]);
    s = square(g_music_phase) * 14;

    /* Envolvente por nota. */
    if (t < 180u)
        s = s * (int)t / 180;
    else if (t > 2420u)
        s = s * (int)(2600u - t) / 180;

    g_bass_phase += osc_step(notes[(step / 4u) * 4u] / 2u);
    s += triangle(g_bass_phase) * 9;
    env = 1;
    return s * env;
}

static void voices_reset(void)
{
    memset(g_voices, 0, sizeof(g_voices));
}

static void mix_fill(u8 *dst, int samples)
{
    int i, v;
    int muted = mw_audio_muted();

    for (i = 0; i < samples; ++i) {
        int acc = muted ? 0 : music_render();

        for (v = 0; v < MW_VOICES; ++v) {
            mw_voice *vc = &g_voices[v];
            if (!vc->data || vc->pos >= vc->len)
                continue;
            if (!muted)
                acc += ((int)vc->data[vc->pos] - 128) * vc->gain / 64;
            ++vc->pos;
        }
        if (acc > 127) acc = 127;
        if (acc < -127) acc = -127;
        dst[i] = (u8)(128 + acc);
    }
}

static void audio_open(void)
{
    WAVEFORMATEX wf;
    int i;

    memset(&wf, 0, sizeof(wf));
    wf.wFormatTag = WAVE_FORMAT_PCM;
    wf.nChannels = 1;
    wf.nSamplesPerSec = MW_AUDIO_RATE;
    wf.wBitsPerSample = 8;
    wf.nBlockAlign = 1;
    wf.nAvgBytesPerSec = MW_AUDIO_RATE;
    wf.cbSize = 0;

    if (waveOutOpen(&g_dev, WAVE_MAPPER, &wf, 0, 0,
                    CALLBACK_NULL) != MMSYSERR_NOERROR) {
        g_dev = MW_NULL;
        g_dev_ok = 0;
        return;
    }

    for (i = 0; i < MW_MIX_BUFS; ++i) {
        memset(&g_hdr[i], 0, sizeof(g_hdr[i]));
        g_hdr[i].lpData = (LPSTR)g_mix[i];
        g_hdr[i].dwBufferLength = MW_MIX_SAMPLES;
        if (waveOutPrepareHeader(g_dev, &g_hdr[i], sizeof(WAVEHDR)) !=
            MMSYSERR_NOERROR) {
            g_dev_ok = 0;
            return;
        }
    }
    g_dev_ok = 1;
}

void mw_audio_win32_init(void)
{
    int i;

    for (i = 0; i < MW_SFX_COUNT; ++i)
        synth(i);

    voices_reset();
    g_music_sample = 0;
    g_music_phase = 0;
    g_bass_phase = 0;
    g_dev = MW_NULL;
    g_dev_ok = 0;
    g_primed = 0;
    audio_open();
}

/* Rellena y reencola los buffers que el dispositivo ya consumio. */
void mw_audio_win32_tick(void)
{
    int i;

    if (!g_dev_ok || !g_dev)
        return;

    for (i = 0; i < MW_MIX_BUFS; ++i) {
        if (!g_primed) {
            mix_fill(g_mix[i], MW_MIX_SAMPLES);
            (void)waveOutWrite(g_dev, &g_hdr[i], sizeof(WAVEHDR));
            continue;
        }
        if (g_hdr[i].dwFlags & WHDR_DONE) {
            mix_fill(g_mix[i], MW_MIX_SAMPLES);
            (void)waveOutWrite(g_dev, &g_hdr[i], sizeof(WAVEHDR));
        }
    }
    g_primed = 1;
}

void mw_audio_win32_sink(int sfx)
{
    static u32 next_voice;
    mw_voice *vc;
    u32 body_len;

    if (sfx < 0 || sfx >= MW_SFX_COUNT)
        return;
    if (g_len[sfx] <= MW_AUDIO_HDR)
        return;
    if (!g_dev_ok)
        return;

    body_len = g_len[sfx] - MW_AUDIO_HDR;
    vc = &g_voices[next_voice++ % MW_VOICES];
    vc->data = g_wav[sfx] + MW_AUDIO_HDR;
    vc->len = body_len;
    vc->pos = 0;
    vc->gain = 68;
}

void mw_audio_win32_shutdown(void)
{
    int i;

    if (!g_dev_ok || !g_dev)
        return;
    waveOutReset(g_dev);
    for (i = 0; i < MW_MIX_BUFS; ++i)
        waveOutUnprepareHeader(g_dev, &g_hdr[i], sizeof(WAVEHDR));
    waveOutClose(g_dev);
    g_dev = MW_NULL;
    g_dev_ok = 0;
}
