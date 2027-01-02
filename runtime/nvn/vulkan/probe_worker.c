// One coalescing, cancellable CPU job. Only the renderer owns GPU resources.
// No disk access, decompression, tracing or joins inside the mailbox lock.
#include "probe_bake.h"
#include "../../romfs.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#endif

static struct {
    pthread_mutex_t mutex;
    pthread_cond_t changed;
    pthread_t worker;
    atomic_uint generation;
    unsigned revision;
    LrArea requested;
    LrVolume *pending;
    int status;
    bool started, closing;
} jobs={.mutex=PTHREAD_MUTEX_INITIALIZER,.changed=PTHREAD_COND_INITIALIZER};

static bool obsolete(void *ctx) {
    return atomic_load_explicit(&jobs.generation,memory_order_relaxed)!=*(unsigned*)ctx;
}

static void publish(unsigned gen, int state, LrVolume *data) {
    pthread_mutex_lock(&jobs.mutex);
    if (!obsolete(&gen)) {
        LrVolume *stale=jobs.pending;
        jobs.pending=data;
        data=stale;
        jobs.status=state;
    }
    pthread_mutex_unlock(&jobs.mutex);
    free(data);
}

static void first_pass(void *ctx,const LrVolume *v) {
    if (obsolete(ctx)) return;
    LrVolume *copy=malloc(sizeof *copy);
    if (copy) {
        memcpy(copy,v,sizeof *copy);
        publish(*(unsigned*)ctx,LR_NEAR,copy);
    }
}

static void *worker(void *unused) {
    (void)unused;
#ifdef _WIN32
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
    _mkdir("cache");
#else
    mkdir("cache",0755);
#endif
    unsigned seen=0;
    for (;;) {
        pthread_mutex_lock(&jobs.mutex);
        while (!jobs.closing && !obsolete(&seen)) pthread_cond_wait(&jobs.changed,&jobs.mutex);
        if (jobs.closing) { pthread_mutex_unlock(&jobs.mutex); break; }
        seen=atomic_load(&jobs.generation);
        LrArea area=jobs.requested;
        pthread_mutex_unlock(&jobs.mutex);
        if (!area.kind) continue;
        char relative[128];
        if (!lr_area_path(&area,relative)) { publish(seen,LR_NO_MAP,NULL); continue; }
        // Honor the mounted overlay hierarchy, never scan unrelated folders.
        const char *file=romfs_host_path(relative);
        LrVolume *out=file ? malloc(sizeof *out) : NULL;
        int result=!file ? LR_NO_MAP : !out ? LR_FAILED :
            lr_bake(&area,file,"cache/light-reconstruction",out,obsolete,first_pass,&seen);
        if (result<0) { free(out); out=NULL; }
        publish(seen,result,out);
    }
    return NULL;
}

LrVolume *lr_poll(const LrArea *a,unsigned revision,int *state) {
    LrVolume *data=NULL;
    pthread_mutex_lock(&jobs.mutex);
    if (jobs.closing) {
        *state=0;
        pthread_mutex_unlock(&jobs.mutex);
        return NULL;
    }
    if (!jobs.started && a->kind)
        jobs.started=pthread_create(&jobs.worker,NULL,worker,NULL)==0;
    bool reset=jobs.revision!=revision;
    if (reset || jobs.requested.kind!=a->kind || jobs.requested.map!=a->map ||
        jobs.requested.area!=a->area || jobs.requested.night!=a->night) {
        data=jobs.pending;
        jobs.pending=NULL;
        jobs.requested=*a;
        jobs.requested.refresh=reset;
        jobs.revision=revision;
        jobs.status=a->kind ? LR_BUSY : 0;
        atomic_fetch_add(&jobs.generation,1);
        pthread_cond_signal(&jobs.changed);
        *state=jobs.status;
        pthread_mutex_unlock(&jobs.mutex);
        free(data);
        return NULL;
    }
    *state=jobs.started ? jobs.status : (a->kind ? LR_FAILED : 0);
    data=jobs.pending;
    jobs.pending=NULL;
    pthread_mutex_unlock(&jobs.mutex);
    return data;
}

void lr_shutdown(void) {
    pthread_mutex_lock(&jobs.mutex);
    if (jobs.closing) { pthread_mutex_unlock(&jobs.mutex); return; }
    jobs.closing=true;
    bool started=jobs.started;
    atomic_fetch_add(&jobs.generation,1);
    pthread_cond_signal(&jobs.changed);
    pthread_mutex_unlock(&jobs.mutex);
    if (started && !pthread_equal(pthread_self(),jobs.worker)) pthread_join(jobs.worker,NULL);
    free(jobs.pending);
    jobs.pending=NULL;
}
