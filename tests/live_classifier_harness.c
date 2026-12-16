#include <windows.h>
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "live_classifier.h"
#include "audio_service.h"
#include "audio_frontend.h"
#include "classifier_backend_espdl.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

const unsigned char stage24_model[16] = {0};
__asm__(".global stage24_model_end\n.set stage24_model_end, stage24_model+16");
static volatile LONG allocations, steps, calls, in_inference, overlap, fail_task, fail_alloc, fail_process, fail_backend;
static float *features;
static uint64_t patches;
static unsigned last;
static float classified_sequence;
static bool idle = true;
struct audio_classifier { int unused; };
static struct audio_classifier classifier;
const char *esp_err_to_name(int e) { return e ? "error" : "ok"; }
int64_t esp_timer_get_time(void) { return (int64_t)GetTickCount64()*1000; }
void *heap_caps_malloc(size_t n,int caps) {
    (void)caps;
    if (InterlockedCompareExchange(&fail_alloc,0,0) && InterlockedDecrement(&fail_alloc)==0) return NULL;
    void *p=malloc(n); if(p) InterlockedIncrement(&allocations); return p;
}
void heap_caps_free(void *p) { if(p) { InterlockedDecrement(&allocations); free(p); } }
size_t heap_caps_get_free_size(int caps) { (void)caps; return 1000; }
typedef struct { HANDLE handle; bool mutex; } Sem;
void *xSemaphoreCreateMutex(void) { Sem *s=malloc(sizeof(*s)); s->mutex=true; s->handle=CreateMutex(NULL,FALSE,NULL); return s; }
void *xSemaphoreCreateBinary(void) { Sem *s=malloc(sizeof(*s)); s->mutex=false; s->handle=CreateSemaphore(NULL,0,1,NULL); return s; }
void xSemaphoreTake(void *p,unsigned timeout) { Sem *s=p; assert(WaitForSingleObject(s->handle,timeout)==WAIT_OBJECT_0); }
void xSemaphoreGive(void *p) { Sem *s=p; if(s->mutex) ReleaseMutex(s->handle); else ReleaseSemaphore(s->handle,1,NULL); }
void vSemaphoreDelete(void *p) { Sem *s=p; CloseHandle(s->handle); free(s); }
typedef struct { void (*fn)(void*); void *arg; } Task;
static DWORD WINAPI entry(void *p) { Task t=*(Task*)p; free(p); t.fn(t.arg); return 0; }
int xTaskCreatePinnedToCore(void (*fn)(void*),const char *name,unsigned stack,void *arg,unsigned priority,void **out,int core) {
    (void)name; (void)stack; (void)priority; (void)core;
    if (InterlockedCompareExchange(&fail_task,0,0) && InterlockedDecrement(&fail_task)==0) return 0;
    Task *t=malloc(sizeof(*t)); t->fn=fn; t->arg=arg;
    HANDLE h=CreateThread(NULL,0,entry,t,0,NULL); assert(h); *out=(void*)1; CloseHandle(h); return 1;
}
void vTaskDelay(unsigned ms) { Sleep(ms); }
void vTaskDelete(void *p) { (void)p; ExitThread(0); }
unsigned uxTaskGetStackHighWaterMark(void *p) { (void)p; return 1000; }
bool audio_service_is_idle(void) { return idle; }
esp_err_t audio_service_start(void) { assert(idle); features=heap_caps_malloc(6144*sizeof(float),0); if(!features) return ESP_ERR_NO_MEM; idle=false; patches=last=0; return ESP_OK; }
esp_err_t audio_service_step(void) {
    assert(!idle); Sleep(2); LONG n=InterlockedIncrement(&steps);
    if(InterlockedCompareExchange(&in_inference,0,0)) InterlockedIncrement(&overlap);
    if(n%5==0) { ++patches; for(int i=0;i<6144;++i) features[i]=(float)patches; }
    return ESP_OK;
}
esp_err_t audio_service_exchange_patch(float **p,size_t cap,uint64_t *seq,int64_t *timestamp) {
    assert(cap==6144); if(patches==last) return ESP_ERR_INVALID_STATE;
    float *old=features; features=*p; *p=old; *seq=patches; *timestamp=esp_timer_get_time(); last=(unsigned)patches; return ESP_OK;
}
esp_err_t audio_service_stop(void) { heap_caps_free(features); features=NULL; idle=true; return ESP_OK; }
void audio_service_log(void) {}
const audio_classifier_backend_t *classifier_backend_espdl(void) { return NULL; }
audio_classifier_status_t audio_classifier_create(const audio_classifier_config_t *c,const audio_classifier_backend_t *b,void *a,audio_classifier_t **out) {
    (void)c;(void)b;(void)a;
    if(fail_backend) return AUDIO_CLASSIFIER_BACKEND_ERROR;
    *out=&classifier;return AUDIO_CLASSIFIER_OK;
}
audio_classifier_status_t audio_classifier_process(audio_classifier_t *c,const float *p,size_t n) {
    (void)c;assert(n==6144);float value=p[0];InterlockedExchange(&in_inference,1);Sleep(160);
    for(size_t i=0;i<n;++i) assert(p[i]==value);
    classified_sequence=value;
    InterlockedExchange(&in_inference,0);InterlockedIncrement(&calls);
    return fail_process ? AUDIO_CLASSIFIER_BACKEND_ERROR : AUDIO_CLASSIFIER_OK;
}
audio_classifier_status_t audio_classifier_get_result(const audio_classifier_t *c,float *p,size_t n,size_t *written) {
    (void)c;assert(n==522);for(size_t i=0;i<n;++i)p[i]=classified_sequence;*written=n;return AUDIO_CLASSIFIER_OK;
}
void audio_classifier_destroy(audio_classifier_t **p) { assert(!in_inference);*p=NULL; }
int main(void) {
    for(int cycle=0;cycle<3;++cycle) {
        assert(live_classifier_start()==ESP_OK);assert(live_classifier_start()==ESP_ERR_INVALID_STATE);
        Sleep(1200);live_classifier_status();live_classifier_poll();live_classifier_stop();live_classifier_stop();
        assert(!live_classifier_active() && idle && allocations==0);
    }
    assert(calls>3 && overlap>20 && steps>100);
    for(int failure=1;failure<=3;++failure) { fail_alloc=failure;assert(live_classifier_start()==ESP_ERR_NO_MEM);assert(idle && allocations==0); }
    fail_backend=1;assert(live_classifier_start()==ESP_FAIL);fail_backend=0;assert(idle && allocations==0);
    for(int failure=1;failure<=2;++failure) { fail_task=failure;assert(live_classifier_start()==ESP_ERR_NO_MEM);assert(idle && allocations==0); }
    assert(live_classifier_start()==ESP_OK);fail_process=1;Sleep(400);live_classifier_poll();fail_process=0;
    assert(!live_classifier_active() && idle && allocations==0);
    puts("PASS live: immutable processing buffer, concurrent capture, 3 restart cycles, allocation/task failure cleanup");
    return 0;
}
