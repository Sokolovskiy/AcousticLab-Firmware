#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "audio_service.h"
#include "audio_capture.h"
#include "audio_frontend.h"
#include "audio_diagnostics.h"

static int fail_alloc, allocations, fail_frontend_init, fail_capture_init, fail_start;
static int fail_read, fail_fft, fail_cleanup, fail_stop, overflow, overflow_fft, invalid_pcm;
static int running, owner, patches, position, live_allocs;
static int32_t expected[256 * 2000];

static int32_t signal_at(int i) { return (int32_t)(((uint32_t)i * 7919U) % 16000001U) - 8000000; }
void host_log(const char *tag, const char *format, ...) { (void)tag; (void)format; }
const char *esp_err_to_name(int e) { (void)e; return "mock"; }
void *heap_caps_malloc(size_t n, int caps)
{
    (void)caps;
    if (++allocations == fail_alloc) return NULL;
    void *p = malloc(n); assert(p); ++live_allocs; return p;
}
void heap_caps_free(void *p) { if (p) { --live_allocs; free(p); } }
bool heap_caps_check_integrity_all(bool b) { return b; }
int64_t esp_timer_get_time(void) { static int64_t t; return ++t; }
uint32_t esp_rom_crc32_le(uint32_t c, const uint8_t *p, size_t n) { (void)p; return c+(uint32_t)n; }
esp_err_t audio_capture_init(audio_capture_handle_t *h)
{
    assert(!*h);
    if (fail_capture_init) return ESP_FAIL;
    *h = (audio_capture_handle_t)(uintptr_t)1; return ESP_OK;
}
esp_err_t audio_capture_start(audio_capture_handle_t h)
{
    assert(h && !running);
    if (fail_start) return ESP_FAIL;
    running = 1; position = patches = 0; return ESP_OK;
}
esp_err_t audio_capture_stop(audio_capture_handle_t h)
{
    assert(h && running);
    if (fail_stop) return ESP_FAIL;
    running = 0; return ESP_OK;
}
esp_err_t audio_capture_deinit(audio_capture_handle_t *h)
{
    assert(*h && !running);
    if (fail_cleanup) return ESP_FAIL;
    *h = NULL; return ESP_OK;
}
audio_capture_stats_t audio_capture_stats(audio_capture_handle_t h)
{
    assert(h); return (audio_capture_stats_t){.dma_overflows=overflow, .read_errors=fail_read};
}
esp_err_t audio_capture_read(audio_capture_handle_t h, int32_t *p, size_t n)
{
    assert(h && running && n == 256);
    if (fail_read) return ESP_FAIL;
    for (size_t i=0; i<n; ++i) p[i] = signal_at(position++);
    if (invalid_pcm) p[n-1] = 8388608;
    return ESP_OK;
}
esp_err_t audio_frontend_create(audio_frontend_t **f)
{
    assert(!owner && !*f);
    if (fail_frontend_init) return ESP_FAIL;
    owner = 1; *f = (audio_frontend_t *)(uintptr_t)1; return ESP_OK;
}
void audio_frontend_destroy(audio_frontend_t **f) { if (*f) { owner = 0; *f = NULL; } }
esp_err_t audio_frontend_process_pcm24(audio_frontend_t *f, const int32_t *p, size_t n, float *out, size_t capacity)
{
    assert(f && owner && running && n == 15600 && capacity == 6144);
    if (fail_fft) return ESP_FAIL;
    assert(memcmp(p, expected + patches*8000, n*sizeof(int32_t)) == 0);
    memset(out, 0, capacity*sizeof(float)); ++patches;
    if (overflow_fft) overflow = 1;
    return ESP_OK;
}
void audio_diagnostics_reset(audio_diagnostics_t *d) { memset(d,0,sizeof(*d)); }
void audio_diagnostics_add(audio_diagnostics_t *d, const int32_t *r, const int32_t *p, size_t n, const audio_processing_stats_t *s)
{ (void)r; (void)p; (void)s; d->samples += n; }
void audio_diagnostics_log(const audio_diagnostics_t *d, audio_capture_stats_t s) { (void)d; (void)s; }
void audio_diagnostics_memory(const char *p) { (void)p; }

static void released(void)
{
    assert(audio_service_stop() == ESP_OK);
    assert(audio_service_stop() == ESP_OK);
    assert(audio_service_is_idle() && !running && !owner && live_allocs == 0);
    assert(audio_service_step() == ESP_ERR_INVALID_STATE);
}

int main(void)
{
    audio_processing_t proc; audio_processing_reset(&proc);
    for (int i=0; i<2000; ++i) {
        int32_t raw[256]; audio_processing_stats_t stats;
        for (int j=0; j<256; ++j) raw[j] = signal_at(i*256+j);
        assert(audio_processing_process(&proc, raw, expected+i*256, 256, &stats));
    }
    released();
    for (int cycle=0; cycle<3; ++cycle) {
        assert(audio_service_start() == ESP_OK);
        assert(audio_service_start() == ESP_ERR_INVALID_STATE);
        int allocation_count = allocations;
        for (int i=0; i<2000; ++i) assert(audio_service_step() == ESP_OK);
        assert(patches == 1+(512000-15600)/8000);
        assert(allocations == allocation_count);
        released();
    }
    puts("PASS: 3 restarts, 189 exact overlapping windows, continuous limiter, no step allocations");
    {
        float *spare = heap_caps_malloc(AUDIO_FRONTEND_OUTPUT_VALUES*sizeof(float), 0);
        uint64_t sequence = 0;
        int64_t timestamp = -1;
        assert(audio_service_start() == ESP_OK);
        assert(audio_service_exchange_patch(NULL, AUDIO_FRONTEND_OUTPUT_VALUES, &sequence, &timestamp) == ESP_ERR_INVALID_ARG);
        assert(audio_service_exchange_patch(&spare, AUDIO_FRONTEND_OUTPUT_VALUES, &sequence, &timestamp) == ESP_ERR_INVALID_STATE);
        for (int i=0; i<100; ++i) assert(audio_service_step() == ESP_OK);
        assert(audio_service_exchange_patch(&spare, AUDIO_FRONTEND_OUTPUT_VALUES, &sequence, &timestamp) == ESP_OK);
        assert(sequence == 2 && timestamp >= 0);
        assert(audio_service_exchange_patch(&spare, AUDIO_FRONTEND_OUTPUT_VALUES, &sequence, &timestamp) == ESP_ERR_INVALID_STATE);
        assert(audio_service_stop() == ESP_OK);
        heap_caps_free(spare);
        released();
    }
    puts("PASS: latest completed patch exchange, single consumption, stop ownership");
    for (int i=1; i<=2; ++i) {
        fail_alloc = allocations+i;
        assert(audio_service_start() == ESP_ERR_NO_MEM); released();
    }
    fail_alloc = 0;
    int *init_failures[] = {&fail_frontend_init, &fail_capture_init, &fail_start};
    for (size_t i=0; i<3; ++i) {
        *init_failures[i] = 1;
        assert(audio_service_start() == ESP_FAIL); released();
        *init_failures[i] = 0;
    }
    puts("PASS: allocation/frontend/capture/start failure unwinding");
    int *step_failures[] = {&fail_read, &overflow, &fail_fft, &overflow_fft, &invalid_pcm};
    for (size_t i=0; i<5; ++i) {
        assert(audio_service_start() == ESP_OK);
        *step_failures[i] = 1;
        int count = 0;
        while (audio_service_step() == ESP_OK) assert(++count < 70);
        assert(!audio_service_is_idle());
        assert(audio_service_step() == ESP_ERR_INVALID_STATE);
        *step_failures[i] = 0; overflow = 0;
        released();
    }
    puts("PASS: read/overflow/frontend/overflow-during-FFT/processing fault handling");
    int *cleanup_failures[] = {&fail_stop, &fail_cleanup};
    for (size_t i=0; i<2; ++i) {
        assert(audio_service_start() == ESP_OK);
        *cleanup_failures[i] = 1;
        assert(audio_service_stop() == ESP_FAIL);
        assert(!audio_service_is_idle() && owner && live_allocs == 2);
        assert(audio_service_start() == ESP_ERR_INVALID_STATE);
        *cleanup_failures[i] = 0; released();
    }
    puts("PASS: stop/deinit failure preserves ownership, retry releases resources");
    fail_start = fail_cleanup = 1;
    assert(audio_service_start() == ESP_FAIL);
    assert(!audio_service_is_idle() && owner && live_allocs == 2);
    assert(audio_service_start() == ESP_ERR_INVALID_STATE);
    fail_start = fail_cleanup = 0; released();
    puts("PASS: combined start/cleanup failure retains ownership until retry");
    return 0;
}
