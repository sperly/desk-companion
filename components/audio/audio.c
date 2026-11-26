/*
 * Audio output: I2S -> ES8311 DAC -> power amplifier.
 *
 * Notification sounds are synthesised at play time (sum of decaying sine
 * partials), so no sound files are needed. A single task owns the codec; callers
 * only queue requests.
 */

#include "audio.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "sdkconfig.h"
#include "driver/i2s_std.h"
#include "esp_check.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "es8311_codec.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

static const char *TAG = "audio";

#define SAMPLE_RATE  CONFIG_DESK_AUDIO_SAMPLE_RATE
#define PEAK_AMP     0.60f          /* synthesis peak, leaves headroom */
#define MAX_PARTIALS 4

typedef struct {
    float freq_hz;   /* 0 = silence */
    int   ms;
} note_t;

typedef struct {
    int   partial_count;
    float partial_ratio[MAX_PARTIALS];
    float partial_amp[MAX_PARTIALS];
    float decay_ms;          /* amplitude time constant, 0 = flat with short fade */
    const note_t *notes;
    int   note_count;
} sound_def_t;

static const note_t N_CHIME[]    = { {1319, 160}, {1047, 520} };
static const note_t N_DINGDONG[] = { {880, 380}, {659, 700} };
static const note_t N_BEEP[]     = { {1000, 120}, {0, 80}, {1000, 120} };
static const note_t N_ARPEGGIO[] = { {523, 110}, {659, 110}, {784, 110}, {1047, 420} };
static const note_t N_BELL[]     = { {1047, 1100} };

static const sound_def_t s_sounds[SOUND_COUNT] = {
    [SOUND_CHIME]     = { 2, {1.0f, 2.0f}, {1.0f, 0.25f}, 160, N_CHIME, 2 },
    [SOUND_DING_DONG] = { 2, {1.0f, 2.0f}, {1.0f, 0.2f}, 200, N_DINGDONG, 2 },
    [SOUND_BEEP]      = { 1, {1.0f}, {1.0f}, 0, N_BEEP, 3 },
    [SOUND_ARPEGGIO]  = { 2, {1.0f, 3.0f}, {1.0f, 0.1f}, 140, N_ARPEGGIO, 4 },
    [SOUND_BELL]      = { 4, {1.0f, 2.76f, 5.4f, 8.93f}, {1.0f, 0.5f, 0.25f, 0.12f}, 350, N_BELL, 1 },
};

typedef struct {
    uint8_t sound;
    uint8_t volume;
} play_req_t;

static QueueHandle_t s_queue;
static esp_codec_dev_handle_t s_dev;
static bool s_ready;

const char *audio_sound_name(sound_id_t id)
{
    return settings_sound_name(id);
}

bool audio_available(void)
{
    return s_ready;
}

/* ------------------------------------------------------------ Synthesis --- */

static size_t sound_samples(const sound_def_t *s)
{
    size_t n = 0;
    for (int i = 0; i < s->note_count; i++) {
        n += (size_t)s->notes[i].ms * SAMPLE_RATE / 1000;
    }
    return n;
}

/* Renders mono 16-bit PCM. Returns heap buffer (caller frees) and sample count. */
static int16_t *render(const sound_def_t *s, size_t *out_samples)
{
    const size_t total = sound_samples(s);
    int16_t *buf = heap_caps_calloc(total + 1, sizeof(int16_t), MALLOC_CAP_DEFAULT);
    if (!buf) {
        return NULL;
    }
    float norm = 0;
    for (int p = 0; p < s->partial_count; p++) {
        norm += s->partial_amp[p];
    }

    size_t pos = 0;
    for (int i = 0; i < s->note_count; i++) {
        const note_t *n = &s->notes[i];
        const size_t len = (size_t)n->ms * SAMPLE_RATE / 1000;
        const size_t fade = SAMPLE_RATE / 200;     /* 5 ms attack/release */
        for (size_t k = 0; k < len; k++, pos++) {
            if (n->freq_hz <= 0) {
                continue;
            }
            const float t = (float)k / SAMPLE_RATE;
            float v = 0;
            for (int p = 0; p < s->partial_count; p++) {
                const float f = n->freq_hz * s->partial_ratio[p];
                if (f < SAMPLE_RATE / 2.0f) {
                    v += s->partial_amp[p] * sinf(2.0f * (float)M_PI * f * t);
                }
            }
            v /= norm;
            float env = s->decay_ms > 0 ? expf(-t * 1000.0f / s->decay_ms) : 1.0f;
            if (k < fade) {
                env *= (float)k / fade;
            }
            if (len - k < fade) {
                env *= (float)(len - k) / fade;
            }
            buf[pos] = (int16_t)(v * env * PEAK_AMP * 32767.0f);
        }
    }
    *out_samples = total;
    return buf;
}

/* Map 0-100 % to the codec volume scale (0-100 ~ -96..0 dB). 1 % ~ -57 dB, 100 % = 0 dB. */
static int volume_to_codec(uint8_t pct)
{
    return pct == 0 ? 0 : 40 + (int)pct * 60 / 100;
}

/* ----------------------------------------------------------------- Task --- */

static void play_now(const play_req_t *r)
{
    if (r->volume == 0 || r->sound >= SOUND_COUNT) {
        return;
    }
    size_t samples = 0;
    int16_t *pcm = render(&s_sounds[r->sound], &samples);
    if (!pcm) {
        ESP_LOGE(TAG, "out of memory rendering sound");
        return;
    }

    const esp_codec_dev_sample_info_t fs = {
        .sample_rate = SAMPLE_RATE,
        .channel = 1,
        .bits_per_sample = 16,
    };
    if (esp_codec_dev_open(s_dev, (esp_codec_dev_sample_info_t *)&fs) != ESP_CODEC_DEV_OK) {
        ESP_LOGE(TAG, "codec open failed");
        free(pcm);
        return;
    }
    esp_codec_dev_set_out_vol(s_dev, volume_to_codec(r->volume));
    ESP_LOGI(TAG, "playing '%s' at %u%%", settings_sound_name((sound_id_t)r->sound), r->volume);
    esp_codec_dev_write(s_dev, pcm, samples * sizeof(int16_t));

    /* Trailing silence so the DAC tail is flushed before the PA is cut. */
    static int16_t silence[SAMPLE_RATE / 10];
    esp_codec_dev_write(s_dev, silence, sizeof(silence));
    esp_codec_dev_close(s_dev);
    free(pcm);
}

static void audio_task(void *arg)
{
    play_req_t req;
    for (;;) {
        if (xQueueReceive(s_queue, &req, portMAX_DELAY) == pdTRUE) {
            play_now(&req);
        }
    }
}

/* ------------------------------------------------------------------ API --- */

esp_err_t audio_init(i2c_master_bus_handle_t i2c_bus)
{
    ESP_RETURN_ON_FALSE(i2c_bus, ESP_ERR_INVALID_ARG, TAG, "no I2C bus");
    ESP_RETURN_ON_FALSE(!s_ready, ESP_ERR_INVALID_STATE, TAG, "already initialised");

    if (i2c_master_probe(i2c_bus, ES8311_CODEC_DEFAULT_ADDR >> 1, 100) != ESP_OK) {
        ESP_LOGW(TAG, "ES8311 not found at 0x%02x, audio disabled", ES8311_CODEC_DEFAULT_ADDR >> 1);
        return ESP_ERR_NOT_FOUND;
    }

    /* I2S TX channel; MCLK is required by the ES8311 (256 x fs). */
    i2s_chan_handle_t tx = NULL;
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan_cfg.auto_clear = true;
    ESP_RETURN_ON_ERROR(i2s_new_channel(&chan_cfg, &tx, NULL), TAG, "i2s_new_channel");

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = CONFIG_DESK_AUDIO_I2S_MCLK_GPIO,
            .bclk = CONFIG_DESK_AUDIO_I2S_SCLK_GPIO,
            .ws = CONFIG_DESK_AUDIO_I2S_LRCK_GPIO,
            .dout = CONFIG_DESK_AUDIO_I2S_DOUT_GPIO,
            .din = CONFIG_DESK_AUDIO_I2S_DIN_GPIO < 0 ? I2S_GPIO_UNUSED : CONFIG_DESK_AUDIO_I2S_DIN_GPIO,
        },
    };
    std_cfg.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(tx, &std_cfg), TAG, "i2s std init");

    audio_codec_i2s_cfg_t i2s_cfg = { .port = I2S_NUM_0, .tx_handle = tx };
    const audio_codec_data_if_t *data_if = audio_codec_new_i2s_data(&i2s_cfg);
    ESP_RETURN_ON_FALSE(data_if, ESP_FAIL, TAG, "codec data if");

    audio_codec_i2c_cfg_t i2c_cfg = {
        .port = I2C_NUM_1,
        .addr = ES8311_CODEC_DEFAULT_ADDR,
        .bus_handle = i2c_bus,
    };
    const audio_codec_ctrl_if_t *ctrl_if = audio_codec_new_i2c_ctrl(&i2c_cfg);
    ESP_RETURN_ON_FALSE(ctrl_if, ESP_FAIL, TAG, "codec ctrl if");

    const audio_codec_gpio_if_t *gpio_if = audio_codec_new_gpio();
    es8311_codec_cfg_t es_cfg = {
        .ctrl_if = ctrl_if,
        .gpio_if = gpio_if,
        .codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC,
        .pa_pin = CONFIG_DESK_AUDIO_PA_GPIO,
        .pa_reverted = false,
        .master_mode = false,
        .use_mclk = true,
        .digital_mic = false,
        .invert_mclk = false,
        .invert_sclk = false,
        .hw_gain = { .pa_voltage = 5.0f, .codec_dac_voltage = 3.3f },
    };
    const audio_codec_if_t *codec_if = es8311_codec_new(&es_cfg);
    ESP_RETURN_ON_FALSE(codec_if, ESP_FAIL, TAG, "es8311 new");

    esp_codec_dev_cfg_t dev_cfg = {
        .dev_type = ESP_CODEC_DEV_TYPE_OUT,
        .codec_if = codec_if,
        .data_if = data_if,
    };
    s_dev = esp_codec_dev_new(&dev_cfg);
    ESP_RETURN_ON_FALSE(s_dev, ESP_FAIL, TAG, "codec dev new");

    s_queue = xQueueCreate(4, sizeof(play_req_t));
    ESP_RETURN_ON_FALSE(s_queue, ESP_ERR_NO_MEM, TAG, "queue");
    ESP_RETURN_ON_FALSE(xTaskCreate(audio_task, "audio", 6144, NULL, 4, NULL) == pdPASS, ESP_ERR_NO_MEM, TAG,
                        "task");
    s_ready = true;
    ESP_LOGI(TAG, "ES8311 ready: %d Hz, PA GPIO%d", SAMPLE_RATE, CONFIG_DESK_AUDIO_PA_GPIO);
    return ESP_OK;
}

esp_err_t audio_play(sound_id_t id, uint8_t volume_pct)
{
    ESP_RETURN_ON_FALSE(s_ready, ESP_ERR_INVALID_STATE, TAG, "audio not available");
    ESP_RETURN_ON_FALSE(id < SOUND_COUNT && volume_pct <= 100, ESP_ERR_INVALID_ARG, TAG, "bad args");
    const play_req_t req = { .sound = id, .volume = volume_pct };
    return xQueueSend(s_queue, &req, 0) == pdTRUE ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t audio_notify_mail(void)
{
    settings_t cfg;
    settings_get(&cfg);
    if (!cfg.mail_sound_enabled) {
        return ESP_OK;
    }
    return audio_play((sound_id_t)cfg.mail_sound_id, cfg.mail_sound_volume);
}
