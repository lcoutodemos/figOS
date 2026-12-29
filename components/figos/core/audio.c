#include "fig_os.h"
#include "audio.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board.h"
#include "console.h"
#include "esp_codec_dev.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_timer.h"
#include "pm.h"

static const char *TAG = "audio";
#define MAX_SECONDS 30
#define CHUNK 320                                      // 20 ms

static volatile float liveLevel = -1;                  // audio_level
static int16_t *rec;                                    // mono, PSRAM
static volatile size_t recN;
static volatile bool injectOn;                          // `mic inject`: every recording hears the clip below instead
// a phrase spoken by Kokoro-82M (Apache-2.0; voice af_heart) ("Call the plumber on Thursday at five.", 3.0 s, 16 kHz
// mono 16-bit): dictation's end-to-end measurement on a board on a desk, with nobody to speak into it
// (design/os/performance.md)
extern const uint8_t DICT_PCM[] asm("_binary_dictation_pcm_start");
extern const uint8_t DICT_PCM_END[] asm("_binary_dictation_pcm_end");
static volatile bool recOn;
static SemaphoreHandle_t recDone;
static SemaphoreHandle_t outLock;                       // the speaker has one writer at a time (speech or a sound)
static volatile bool chimeFirst;                        // audio_rec_start(true): the start sound, then the mics
static volatile bool speechOn;                          // audio_play … audio_play_end
static QueueHandle_t sfxQ;
#define FIG_SFX_TONE 0xFF                                  // on sfxQ: the speaker check (audio_tone), not a sound kind
static void tone_play(void);

// ----- short sounds. Each note: a sine with an 8 ms exponential
// attack and an exponential decay over its length, 30 ms between notes (the prototype's sfx()). -----
typedef struct { float f, d; } note_t;
static const note_t FIG_SFX_NOTES[][3] = {
    [FIG_SFX_CLICK] = { { 1400, 0.025f }, { 0, 0 } },
    [FIG_SFX_START] = { { 660, 0.05f }, { 990, 0.07f } },
    [FIG_SFX_SUCCESS] = { { 740, 0.06f }, { 1110, 0.10f } },
    [FIG_SFX_FAILURE] = { { 300, 0.09f }, { 220, 0.12f } },
    [FIG_SFX_ARMED] = { { 1800, 0.02f }, { 0, 0 } },
    [FIG_SFX_NOTIFY] = { { 880, 0.07f }, { 880, 0.07f } },
    [FIG_SFX_ALARM] = { { 1046, 0.08f }, { 1319, 0.08f }, { 1568, 0.16f } },
};

// ----- the codecs' power (pm.h): the speaker's (ES8311, and the amplifier) is opened by the first sound and closed
// 1.5 s after the last. The ES7210 or the shared ES8311 stays open while recording. Closed, a codec is suspended, the amplifier
// off and the I2S channel stopped (an I2S channel running holds the APB clock: no light sleep). With "pm" "off" both
// stay open, as before. -----
#define SPK_IDLE_US 1500000
static esp_codec_dev_sample_info_t FS = { .sample_rate = AUDIO_RATE, .channel = 2, .bits_per_sample = 16 };
static bool spkOpen, micOpen;
static int volume = 75;
static volatile int64_t lastOut;

#define FIG_SFX_WATCH (-1)                                  // on sfxQ: the speaker opened: the sound task starts its idle watch
static bool sharedCodec;               // StopWatch: one ES8311 for both directions, outLock protects its lifetime
static bool spk_open(void)              // outLock held
{
    if (spkOpen) return true;
    pm_busy(PM_SPEAKER, true);
    if (!board_audio_power(true) || esp_codec_dev_open(board_speaker(), &FS) != ESP_CODEC_DEV_OK) {
        ESP_LOGE(TAG, "speaker didn't open");
        esp_codec_dev_close(board_speaker());
        board_audio_power(false);
        pm_busy(PM_SPEAKER, false);
        return false;
    }
    esp_codec_dev_set_out_vol(board_speaker(), volume);
    spkOpen = true;
    lastOut = esp_timer_get_time();
    // (opened by speech or the recorder's chime on another task, the sound task may be blocked for good: wake it)
    if (sfxQ) { int w = FIG_SFX_WATCH; xQueueSend(sfxQ, &w, 0); }
    return true;
}

static void spk_close(void)             // outLock held
{
    if (!spkOpen || (sharedCodec && micOpen) || !pm_enabled()) return;
    board_amplifier(false);
    esp_codec_dev_close(board_speaker());
    board_audio_power(false);
    spkOpen = false;
    pm_busy(PM_SPEAKER, false);
}

static void mic_open(void)
{
    if (micOpen) return;
    // the speaker's side first: the two codecs share one full-duplex I2S port, and opening the input alone leaves the
    // output channel running untracked after it closes (esp_codec_dev's set_fs), holding the APB clock (no light
    // sleep). Open, the output closes properly 1.5 s after the recording ends
    xSemaphoreTake(outLock, portMAX_DELAY);
    if (spk_open() && (sharedCodec || esp_codec_dev_open(board_mic(), &FS) == ESP_CODEC_DEV_OK)) {
        if (sharedCodec) board_amplifier(false);
        esp_codec_dev_set_in_gain(board_mic(), 30.0f);
        pm_busy(PM_MIC, true);
        micOpen = true;
    } else ESP_LOGE(TAG, "mic didn't open");
    xSemaphoreGive(outLock);
}

static void mic_close(void)
{
    if (!micOpen || !pm_enabled()) return;
    xSemaphoreTake(outLock, portMAX_DELAY);
    if (!sharedCodec) esp_codec_dev_close(board_mic());
    micOpen = false;
    pm_busy(PM_MIC, false);
    xSemaphoreGive(outLock);
}

static void out_write(const int16_t *st, size_t frames)
{
    xSemaphoreTake(outLock, portMAX_DELAY);
    if (spk_open()) {
        board_amplifier(volume > 0);
        esp_codec_dev_write(board_speaker(), (void *)st, frames * 4);
    }
    lastOut = esp_timer_get_time();
    xSemaphoreGive(outLock);
}

/// Plays one sound on the calling task; stops early if recording starts (never while recording, except the start
/// sound the recorder plays itself before it opens the mics).
static int16_t *sfxBuf[2];                              // PSRAM: [0] the sound task's, [1] the recorder's start sound

static void play_sfx(int kind, bool forRec, float gain)
{
    int16_t *st = sfxBuf[forRec];
    if (!st) return;
    const float peak = 0.12f * 32767 * gain;
    for (int n = 0; n < 3; n++) {
        note_t nt = FIG_SFX_NOTES[kind][n];
        if (nt.f <= 0) break;
        int total = (int)((nt.d + 0.03f) * AUDIO_RATE), len = (int)(nt.d * AUDIO_RATE);
        for (int i0 = 0; i0 < total; i0 += CHUNK) {
            if (!forRec && recOn) return;
            int k = total - i0 < CHUNK ? total - i0 : CHUNK;
            for (int i = 0; i < k; i++) {
                int j = i0 + i;
                float v = 0;
                if (j < len) {
                    float t = (float)j / AUDIO_RATE;
                    float env = t < 0.008f ? expf(logf(0.0001f / 0.12f) * (1 - t / 0.008f))
                                           : expf(logf(0.0001f / 0.12f) * (t - 0.008f) / (nt.d - 0.008f));
                    v = sinf(2 * 3.14159265f * nt.f * t) * peak * env;
                }
                st[2 * i] = st[2 * i + 1] = (int16_t)v;
            }
            out_write(st, k);
        }
    }
}

static void sfx_task(void *arg)
{
    int kind;
    for (;;) {
        // while the speaker is open, a look every 0.5 s: closed once nothing has played for SPK_IDLE_US
        if (xQueueReceive(sfxQ, &kind, spkOpen ? pdMS_TO_TICKS(500) : portMAX_DELAY) != pdTRUE) {
            if (spkOpen && !speechOn && esp_timer_get_time() - lastOut > SPK_IDLE_US) {
                xSemaphoreTake(outLock, portMAX_DELAY);
                if (!speechOn && esp_timer_get_time() - lastOut > SPK_IDLE_US) spk_close();
                xSemaphoreGive(outLock);
            }
            continue;
        }
        if (kind == FIG_SFX_WATCH) continue;
        if (kind == FIG_SFX_TONE) tone_play();
        else if (!recOn && !speechOn) play_sfx(kind & 0xFF, false, (kind >> 8) / 100.0f);
    }
}

void fig_sfx_gain(fig_sfx_t kind, float gain)
{
    { extern void fig__leds_sfx(int kind); fig__leds_sfx(kind); }   // (an alarm's ring is also the lights')
    { extern void fig__vibrate_sfx(int kind); fig__vibrate_sfx(kind); }
    if (!sfxQ || recOn || speechOn || kind < 0 || kind >= FIG_SFX_COUNT) return;
    if (gain < 0.25f) gain = 0.25f;
    if (gain > 2.5f) gain = 2.5f;
    int k = kind | (int)(gain * 100 + 0.5f) << 8;     // the kind and the gain in hundredths, one queue item
    xQueueSend(sfxQ, &k, 0);
}
void fig_sfx(fig_sfx_t kind) { fig_sfx_gain(kind, 1); }

static float level(const int16_t *s, size_t n)
{
    float sum = 0;
    for (size_t i = 0; i < n; i++) sum += (float)s[i] * s[i];
    float rms = sqrtf(sum / (n ? n : 1)) / 32768.0f;
    // speech sits around −30 to −10 dBFS: that range is 0…1
    float db = 20 * log10f(rms + 1e-6f);
    float v = (db + 45) / 35;
    return v < 0 ? 0 : v > 1 ? 1 : v;
}

static int16_t *recBuf, *playBuf;                      // CHUNK × 2 each, PSRAM (internal RAM is Wi-Fi's)

static void rec_task(void *arg)
{
    int16_t *st = recBuf;
    float x1 = 0, y1 = 0;
    const float a = 1 / (1 + 2 * 3.14159f * 80 / AUDIO_RATE);   // one-pole high-pass at 80 Hz (Muse SDK)
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (chimeFirst) { chimeFirst = false; play_sfx(FIG_SFX_START, true, 1); }
        if (recOn) mic_open();
        // The StopWatch captures on the same full-duplex port as playback. Drain any queued samples
        // from before the recording and the ADC's power-on transient (four 20 ms blocks).
        int settling = sharedCodec ? 4 : 0;
        while (recOn && micOpen) {
            if (esp_codec_dev_read(board_mic(), st, CHUNK * 2 * sizeof(int16_t)) != ESP_CODEC_DEV_OK) { vTaskDelay(1); continue; }
            if (settling) { settling--; x1 = st[2 * (CHUNK - 1)]; y1 = 0; continue; }
            int16_t mono[CHUNK];
            for (int i = 0; i < CHUNK; i++) {
                float x = sharedCodec ? st[2 * i] : 0.5f * ((float)st[2 * i] + (float)st[2 * i + 1]);
                float y = a * (y1 + x - x1);
                x1 = x; y1 = y;
                mono[i] = y > 32767 ? 32767 : y < -32768 ? -32768 : (int16_t)y;
            }
            liveLevel = level(mono, CHUNK);
            if (rec && recN + CHUNK <= (size_t)AUDIO_RATE * MAX_SECONDS) { memcpy(rec + recN, mono, sizeof mono); recN += CHUNK; }
        }
        liveLevel = -1;
        mic_close();
        lastOut = esp_timer_get_time();                // the speaker side closes 1.5 s from now
        xSemaphoreGive(recDone);
    }
}

static TaskHandle_t recTask;
static void cmd_mic(const char *a, const char *b);

static bool noAudio;                                   // no speaker and no mics (the CrowPanel): every call returns at once
void audio_init(void)
{
    if (!board_speaker() && !board_mic()) {
        noAudio = true;
        ESP_LOGI(TAG, "no speaker or mics on this board: sounds are silent (the LEDs and the screen are the feedback)");
        return;
    }
    sharedCodec = board_speaker() == board_mic();
    rec = heap_caps_malloc(AUDIO_RATE * MAX_SECONDS * 2, MALLOC_CAP_SPIRAM);
    if (!rec) ESP_LOGE(TAG, "no memory for the recording buffer: recordings come back empty");
    recDone = xSemaphoreCreateBinary();
    outLock = xSemaphoreCreateMutex();
    for (int i = 0; i < 2; i++) sfxBuf[i] = heap_caps_malloc(CHUNK * 2 * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    recBuf = heap_caps_malloc(CHUNK * 2 * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    playBuf = heap_caps_malloc(CHUNK * 2 * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    sfxQ = xQueueCreate(4, sizeof(int));
    // both opened once (a codec that doesn't answer shows at boot); with "pm" on, the mics close again now and the
    // speaker after the start chime
    xSemaphoreTake(outLock, portMAX_DELAY);
    spk_open();
    lastOut = esp_timer_get_time();
    xSemaphoreGive(outLock);
    mic_open();
    mic_close();
    // both stacks in PSRAM (they read the mics and write the speaker, never with the cache off): 4 KB of internal RAM
    // each, which the network needs (Wi-Fi, a TLS handshake)
    xTaskCreatePinnedToCoreWithCaps(rec_task, "rec", 4096, NULL, 7, &recTask, 0, MALLOC_CAP_SPIRAM);
    xTaskCreatePinnedToCoreWithCaps(sfx_task, "sfx", 3072, NULL, 6, NULL, 0, MALLOC_CAP_SPIRAM);
    fig_console_add("mic", cmd_mic);
    ESP_LOGI(TAG, "audio ready, %d Hz", AUDIO_RATE);
}

// mic inject [off]: from now on every recording hears the built-in phrase (as `imu inject` stands in for the IMU)
// mic [S]: record S seconds (1 by default, at most 5; on the console's task) and print what came in: the recorder's
// check, as `tone` is the speaker's
static void cmd_mic(const char *a, const char *b)
{
    if (a && !strcmp(a, "inject")) {
        injectOn = !(b && !strcmp(b, "off"));
        printf("@OK mic inject %s (%u samples)\n", injectOn ? "on" : "off", (unsigned)((DICT_PCM_END - DICT_PCM) / 2));
        return;
    }
    if (recOn) { printf("@ERR mic: recording already\n"); return; }
    int s = a ? atoi(a) : 1;
    s = s < 1 ? 1 : s > 5 ? 5 : s;
    audio_rec_start(false);
    vTaskDelay(pdMS_TO_TICKS(1000 * s));
    size_t n;
    const int16_t *r = audio_rec_stop(&n);
    int peak = 0;
    for (size_t i = 0; i < n; i++) { int v = r[i] < 0 ? -r[i] : r[i]; if (v > peak) peak = v; }
    printf("@OK mic %u samples in %d s, peak %d\n", (unsigned)n, s, peak);
}

void audio_volume(int pct)
{
    volume = pct;
    if (!outLock) return;
    xSemaphoreTake(outLock, portMAX_DELAY);
    if (spkOpen) esp_codec_dev_set_out_vol(board_speaker(), pct);
    xSemaphoreGive(outLock);
}

void audio_rec_start(bool chime)
{
    if (recOn || noAudio) return;
    recN = 0; chimeFirst = chime; recOn = true;
    xTaskNotifyGive(recTask);
}

const int16_t *audio_rec_stop(size_t *n)
{
    if (recOn) { recOn = false; xSemaphoreTake(recDone, pdMS_TO_TICKS(500)); }
    if (injectOn) {
        size_t k = (size_t)(DICT_PCM_END - DICT_PCM) / 2;
        if (k > (size_t)AUDIO_RATE * MAX_SECONDS) k = (size_t)AUDIO_RATE * MAX_SECONDS;
        memcpy(rec, DICT_PCM, k * 2);
        recN = k;
        ESP_LOGI(TAG, "mic inject: the recording is the built-in phrase (%.1f s)", k / (float)AUDIO_RATE);
    }
    *n = recN;
    return rec;
}

bool audio_recording(void) { return recOn; }

void audio_play(const int16_t *s, size_t n)
{
    if (noAudio) return;
    int16_t *st = playBuf;
    if (!st) return;
    while (n) {
        size_t k = n < CHUNK ? n : CHUNK;
        for (size_t i = 0; i < k; i++) st[2 * i] = st[2 * i + 1] = s[i];
        liveLevel = level(s, k);
        speechOn = true;
        out_write(st, k);
        s += k; n -= k;
    }
}

void audio_play_end(void) { liveLevel = -1; speechOn = false; }

float audio_level(void) { return liveLevel; }
bool audio_speaking(void) { return speechOn; }

// A short two-note chime, to check the speaker (console "tone", and once at start), played by the sound task (its stack
// is in PSRAM): it used to be a task of its own with a 4 KB internal stack, made at boot while internal RAM is at its
// lowest, and that was the boot's lowest point
static void tone_play(void)
{
    int16_t *buf = heap_caps_malloc(AUDIO_RATE / 4 * sizeof(int16_t), MALLOC_CAP_SPIRAM);   // (8 KB: not internal RAM)
    if (!buf) return;
    const float f[2] = { 660, 880 };
    for (int k = 0; k < 2; k++) {
        for (int i = 0; i < AUDIO_RATE / 4; i++) {
            float t = (float)i / AUDIO_RATE, env = fminf(1, t * 50) * fminf(1, (0.25f - t) * 20);
            buf[i] = (int16_t)(sinf(2 * 3.14159f * f[k] * t) * 9000 * env);
        }
        audio_play(buf, AUDIO_RATE / 4);
    }
    audio_play_end();   // (the chime counts as speech: no sound plays over it)
    heap_caps_free(buf);
}

void audio_tone(void) { int k = FIG_SFX_TONE; if (sfxQ) xQueueSend(sfxQ, &k, 0); }
