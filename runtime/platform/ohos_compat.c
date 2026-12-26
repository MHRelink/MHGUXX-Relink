// Link shims for prebuilt static libs on OHOS: OHOS's musl libc has no thread-cancellation
// API (SDL_systhread.o references pthread_setcanceltype) and no bionic-style __errno
// (ffmpeg's file.o). Both were resolved in previous builds; providing them here keeps the
// prebuilt archives untouched. pthread_cancel itself is never used, so a no-op shim is safe.
#include <errno.h>

int *__errno(void) { return __errno_location(); }

int pthread_setcanceltype(int type, int *oldstate);
int pthread_setcanceltype(int type, int *oldstate) {
    (void)type;
    if (oldstate) *oldstate = 0;  // PTHREAD_CANCEL_DEFERRED, and cancellation never happens
    return 0;
}
