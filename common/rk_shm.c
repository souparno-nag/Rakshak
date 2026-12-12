#include "rk_shm.h"
#include <errno.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

int64_t rk_mono_ns(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0;
    }
    return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

void rk_sleep_ms(int ms)
{
    struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L };
    while (nanosleep(&ts, &ts) == -1 && errno == EINTR) {
    }
}

int rk_shm_create(rk_shm_t *s, const char *name, size_t size)
{
    if (s == NULL || name == NULL || size == 0) {
        return EINVAL;
    }
    s->p = NULL;
    s->size = 0;
    s->fd = shm_open(name, O_CREAT | O_RDWR, 0644);
    if (s->fd == -1) {
        return errno;
    }
    struct stat st;
    if (fstat(s->fd, &st) == -1) {
        int e = errno;
        close(s->fd);
        return e;
    }
    if ((size_t)st.st_size < size && ftruncate(s->fd, (off_t)size) == -1) {   /* zero-filled growth only */
        int e = errno;
        close(s->fd);
        return e;
    }
    (void)fchmod(s->fd, 0644);   /* umask must not hide the object from readers; best effort */
    void *p = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, s->fd, 0);
    if (p == MAP_FAILED) {
        int e = errno;
        close(s->fd);
        return e;
    }
    s->p = p;
    s->size = size;
    return 0;
}

int rk_shm_open_ro(rk_shm_t *s, const char *name, size_t size, int timeout_ms)
{
    if (s == NULL || name == NULL || size == 0) {
        return EINVAL;
    }
    s->p = NULL;
    s->size = 0;
    int waited = 0;
    for (;;) {
        int err = 0;
        int fd = shm_open(name, O_RDONLY, 0);
        if (fd == -1) {
            err = errno;
        } else {
            struct stat st;
            if (fstat(fd, &st) == -1) {
                err = errno;
                close(fd);
            } else if ((size_t)st.st_size < size) {   /* writer has not sized it yet */
                err = ENOENT;
                close(fd);
            } else {
                void *p = mmap(NULL, size, PROT_READ, MAP_SHARED, fd, 0);
                if (p == MAP_FAILED) {
                    err = errno;
                    close(fd);
                } else {
                    s->p = p;
                    s->size = size;
                    s->fd = fd;
                    return 0;
                }
            }
        }
        if (err != ENOENT && err != EACCES) {   /* EACCES: writer created it but fchmod has not run yet */
            return err;
        }
        if (timeout_ms == 0) {
            return err;
        }
        if (timeout_ms > 0 && waited >= timeout_ms) {
            return ETIMEDOUT;
        }
        rk_sleep_ms(50);
        waited += 50;
    }
}

void rk_shm_close(rk_shm_t *s)
{
    if (s != NULL && s->p != NULL) {
        munmap(s->p, s->size);
        close(s->fd);
        s->p = NULL;
    }
}

int rk_shm_unlink(const char *name)
{
    return shm_unlink(name) == 0 ? 0 : errno;
}
