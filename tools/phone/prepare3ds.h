/* Native preparation API for the 3DS phone compiler, including the test bench.
   The Android app uses the JNI wrapper around this same pipeline. */
#ifndef IE3_PREPARE_H
#define IE3_PREPARE_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *compiler; /* the existing pinned libie_compiler.so */
    const char *pack;     /* packs/ie3_eur from phone_kit.py */
    int fd;               /* a seekable, caller-owned cartridge descriptor */
    const char *work;     /* the app's private preparation directory */
    const char *kit_sha;  /* SHA-256 of the verified kit archive */
    int jobs;            /* one or two compilation workers */
    /* Called on the caller's thread, with phase 0..4 and progress 0..1000.
       Return zero to continue, non-zero to stop cooperatively. */
    int (*progress)(void *user, int phase, int done);
    void *user;
} Ie3PrepareRequest;

/* Same result codes as the DS preparation: 0 done, 1 failed, 2 stopped,
   3 unknown cartridge, 4 insufficient space, 6 local file required. */
int ie3_prepare_local(const Ie3PrepareRequest *req, char *message, size_t size);

/* Optional real compile-stage measurements. The original request/API is
   unchanged. attempt=1, reuse is structurally accepted rather than fully
   digest-verified (cache_verified=0). Source bytes are completed C unit
   lengths, not elapsed time or overall preparation. Return nonzero to stop. */
typedef int (*Ie3CompileProgress)(void *user, int attempt,
                                 uint64_t completed, uint64_t total, uint64_t reused,
                                 uint64_t source_bytes_done, uint64_t source_bytes_total,
                                 int cache_verified);
int ie3_prepare_local_measured(const Ie3PrepareRequest *req, Ie3CompileProgress measured,
                              char *message, size_t size);


#ifdef __cplusplus
}
#endif
#endif
