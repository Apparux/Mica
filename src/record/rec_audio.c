/* WASAPI audio capture (system loopback & microphone) -> 48kHz stereo PCM16 ring
 * and timed Media Foundation audio sample pumping. */
#include "record/rec_av_internal.h"
#include <mmdeviceapi.h>
#include <math.h>

static const GUID k_clsid_mmdev = {0xbcde0395, 0xe52f, 0x467c, {0x8e, 0x3d, 0xc4, 0x57, 0x92, 0x91, 0x69, 0x2e}};
static const GUID k_iid_mmdev = {0xa95664d2, 0x9614, 0x4f35, {0xa7, 0x46, 0xde, 0x8d, 0xb6, 0x36, 0x17, 0xe6}};
static const GUID k_iid_ac = {0x1cb9ad4c, 0xdbfa, 0x4c32, {0xb1, 0x78, 0xc2, 0xf5, 0x68, 0xa7, 0x03, 0xb2}};
static const GUID k_iid_acc = {0xc8adbd64, 0xe71e, 0x48a0, {0xa4, 0xde, 0x18, 0x5c, 0x39, 0x5c, 0xd3, 0x17}};
static const GUID k_sub_float = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID k_sub_pcm = {0x00000001, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};

void rec_aud_src_close(RecAudSrc *s)
{
    if (s->client) {
        IAudioClient_Stop(s->client);
        IAudioClient_Release(s->client);
        s->client = NULL;
    }
    if (s->cap) {
        IAudioCaptureClient_Release(s->cap);
        s->cap = NULL;
    }
    mem_free(s->ring);
    s->ring = NULL;
    s->rd = s->wr = s->count = 0;
}

static bool rec_aud_src_open(Rec *r, RecAudSrc *s, IMMDeviceEnumerator *en, bool loopback)
{
    memset(s, 0, sizeof *s);
    IMMDevice *dev = NULL;
    HRESULT hr = IMMDeviceEnumerator_GetDefaultAudioEndpoint(en, loopback ? eRender : eCapture, eConsole, &dev);
    if (FAILED(hr) || !dev)
        return false;
    hr = IMMDevice_Activate(dev, &k_iid_ac, CLSCTX_ALL, NULL, (void **)&s->client);
    IMMDevice_Release(dev);
    if (FAILED(hr) || !s->client)
        return false;
    WAVEFORMATEX *wf = NULL;
    hr = IAudioClient_GetMixFormat(s->client, &wf);
    if (FAILED(hr) || !wf) {
        rec_aud_src_close(s);
        return false;
    }
    bool fmt_ok = false;
    if (wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT && wf->wBitsPerSample == 32) {
        s->is_float = true;
        fmt_ok = true;
    } else if (wf->wFormatTag == WAVE_FORMAT_PCM && wf->wBitsPerSample == 16) {
        s->is_float = false;
        fmt_ok = true;
    } else if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wf->cbSize >= 22) {
        WAVEFORMATEXTENSIBLE *ex = (WAVEFORMATEXTENSIBLE *)wf;
        if (!memcmp(&ex->SubFormat, &k_sub_float, sizeof(GUID)) && wf->wBitsPerSample == 32) {
            s->is_float = true;
            fmt_ok = true;
        } else if (!memcmp(&ex->SubFormat, &k_sub_pcm, sizeof(GUID)) && wf->wBitsPerSample == 16) {
            s->is_float = false;
            fmt_ok = true;
        }
    }
    s->rate = (int)wf->nSamplesPerSec;
    s->ch = (int)wf->nChannels;
    s->bits = (int)wf->wBitsPerSample;
    if (fmt_ok && s->rate >= 8000 && s->rate <= 192000 && s->ch >= 1) {
        DWORD flags = loopback ? AUDCLNT_STREAMFLAGS_LOOPBACK : 0;
        hr = IAudioClient_Initialize(s->client, AUDCLNT_SHAREMODE_SHARED, flags, 2000000, 0, wf, NULL);
    } else {
        hr = E_FAIL;
    }
    r->co_free(wf);
    if (FAILED(hr)) {
        rec_aud_src_close(s);
        return false;
    }
    hr = IAudioClient_GetService(s->client, &k_iid_acc, (void **)&s->cap);
    if (FAILED(hr) || !s->cap) {
        rec_aud_src_close(s);
        return false;
    }
    s->ring = mem_alloc((size_t)REC_AUD_RING * 2 * sizeof(int16_t));
    if (!s->ring || FAILED(IAudioClient_Start(s->client))) {
        rec_aud_src_close(s);
        return false;
    }
    return true;
}

static inline int16_t f32_to_i16(float v)
{
    int x = (int)lroundf(fmaxf(-1.f, fminf(1.f, v)) * 32767.f);
    return (int16_t)CLAMPI(x, -32768, 32767);
}

static void rec_aud_push(RecAudSrc *s, int16_t l, int16_t r)
{
    if (s->count >= REC_AUD_RING) {
        s->rd = (s->rd + 1) % REC_AUD_RING;
        s->count--;
    }
    s->ring[s->wr * 2] = l;
    s->ring[s->wr * 2 + 1] = r;
    s->wr = (s->wr + 1) % REC_AUD_RING;
    s->count++;
}

static void rec_aud_src_drain(RecAudSrc *s, bool discard)
{
    if (!s->cap)
        return;
    const double step = (double)s->rate / (double)REC_AUD_RATE;
    UINT32 pkt = 0;
    while (SUCCEEDED(IAudioCaptureClient_GetNextPacketSize(s->cap, &pkt)) && pkt > 0) {
        BYTE *data = NULL;
        UINT32 nf = 0;
        DWORD flags = 0;
        if (FAILED(IAudioCaptureClient_GetBuffer(s->cap, &data, &nf, &flags, NULL, NULL)))
            break;
        if (!discard && nf > 0) {
            bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 || !data;
            for (UINT32 i = 0; i < nf; i++) {
                float fl = 0.f, fr = 0.f;
                if (!silent) {
                    if (s->is_float) {
                        const float *p = (const float *)data + (size_t)i * (size_t)s->ch;
                        fl = p[0];
                        fr = s->ch > 1 ? p[1] : fl;
                    } else {
                        const int16_t *p = (const int16_t *)data + (size_t)i * (size_t)s->ch;
                        fl = (float)p[0] / 32768.f;
                        fr = s->ch > 1 ? (float)p[1] / 32768.f : fl;
                    }
                }
                while (s->frac < 1.0) {
                    float t = (float)s->frac;
                    float ol = s->prev_l + (fl - s->prev_l) * t;
                    float orv = s->prev_r + (fr - s->prev_r) * t;
                    rec_aud_push(s, f32_to_i16(ol), f32_to_i16(orv));
                    s->frac += step;
                }
                s->frac -= 1.0;
                s->prev_l = fl;
                s->prev_r = fr;
            }
            /* Cap buffered latency at 250ms. */
            if (s->count > REC_AUD_RATE / 4) {
                int drop = s->count - REC_AUD_RATE / 8;
                s->rd = (s->rd + drop) % REC_AUD_RING;
                s->count -= drop;
            }
        }
        IAudioCaptureClient_ReleaseBuffer(s->cap, nf);
    }
}

static bool rec_aud_pop(RecAudSrc *s, int16_t *l, int16_t *r)
{
    if (!s->cap || s->count <= 0)
        return false;
    *l = s->ring[s->rd * 2];
    *r = s->ring[s->rd * 2 + 1];
    s->rd = (s->rd + 1) % REC_AUD_RING;
    s->count--;
    return true;
}

bool rec_aud_open(Rec *r, int mode)
{
    if (mode == REC_AUD_OFF || !r->co_create || !r->co_free)
        return false;
    IMMDeviceEnumerator *en = NULL;
    if (FAILED(r->co_create(&k_clsid_mmdev, NULL, CLSCTX_ALL, &k_iid_mmdev, (void **)&en)) || !en)
        return false;
    bool ok = false;
    if (mode == REC_AUD_SYS || mode == REC_AUD_BOTH)
        ok |= rec_aud_src_open(r, &r->aud_sys, en, true);
    if (mode == REC_AUD_MIC || mode == REC_AUD_BOTH)
        ok |= rec_aud_src_open(r, &r->aud_mic, en, false);
    IMMDeviceEnumerator_Release(en);
    return ok;
}

void rec_audio_pump(Rec *r, double elapsed_ms, bool paused, bool muted)
{
    if (!r->audio_on)
        return;
    rec_aud_src_drain(&r->aud_sys, paused || muted);
    rec_aud_src_drain(&r->aud_mic, paused || muted);
    if (paused)
        return;
    while ((double)(r->aud_written + REC_AUD_CHUNK) * 1000.0 / (double)REC_AUD_RATE <= elapsed_ms) {
        int16_t mix[REC_AUD_CHUNK * 2];
        if (muted) {
            memset(mix, 0, sizeof mix);
        } else {
            for (int i = 0; i < REC_AUD_CHUNK; i++) {
                int16_t sl = 0, sr = 0, ml = 0, mr = 0;
                rec_aud_pop(&r->aud_sys, &sl, &sr);
                rec_aud_pop(&r->aud_mic, &ml, &mr);
                mix[i * 2] = (int16_t)CLAMPI((int)sl + (int)ml, -32768, 32767);
                mix[i * 2 + 1] = (int16_t)CLAMPI((int)sr + (int)mr, -32768, 32767);
            }
        }
        BYTE *p = NULL;
        DWORD max = 0, cur = 0;
        if (SUCCEEDED(IMFMediaBuffer_Lock(r->abuf, &p, &max, &cur))) {
            memcpy(p, mix, sizeof mix);
            IMFMediaBuffer_SetCurrentLength(r->abuf, sizeof mix);
            IMFMediaBuffer_Unlock(r->abuf);
            LONGLONG ts = r->aud_written * 10000000LL / REC_AUD_RATE;
            IMFSample_SetSampleTime(r->asample, ts);
            IMFSample_SetSampleDuration(r->asample, (LONGLONG)REC_AUD_CHUNK * 10000000LL / REC_AUD_RATE);
            IMFSinkWriter_WriteSample(r->writer, r->astream, r->asample);
        }
        r->aud_written += REC_AUD_CHUNK;
    }
}
