// newlib devoptab for the guest runtime: arm-none-eabi libgloss routes stdio through its devoptab,
// which has no device for the runtime's "ironman2/..." paths (fopen/mkdir crashed or failed).
// Registering this table as the default device sends every stdio call straight to the nx syscalls.
#include <errno.h>
#include <string.h>
#include <sys/iosupport.h>
#include <sys/stat.h>

#include "nx_syscalls.h"
#include "psp2/nx_vita.h"

typedef struct {
    int fd;
} nx_file;

typedef struct {
    int handle;
} nx_dir;

static int conv_flags(int flags) {
    int f = 0;
    int acc = flags & 3;
    if (acc == 0) f |= 1;      // O_RDONLY
    else if (acc == 1) f |= 2; // O_WRONLY
    else f |= 3;               // O_RDWR
    if (flags & 0x200) f |= 4; // O_CREAT
    if (flags & 0x400) f |= 8; // O_TRUNC
    if (flags & 0x8) f |= 16;  // O_APPEND
    return f;
}

static int dev_open(struct _reent *r, void *fs, const char *path, int flags, int mode) {
    (void)mode;
    int fd = (int)nx_sys3(NX_SYS_OPEN, (uint32_t)path, (uint32_t)conv_flags(flags), 0);
    if (fd < 0) {
        r->_errno = ENOENT;
        return -1;
    }
    ((nx_file *)fs)->fd = fd;
    return 0;
}

static int dev_close(struct _reent *r, void *fs) {
    (void)r;
    return (int)nx_sys1(NX_SYS_CLOSE, (uint32_t)((nx_file *)fs)->fd);
}

static ssize_t dev_write(struct _reent *r, void *fs, const char *p, size_t n) {
    (void)r;
    return (ssize_t)nx_sys3(NX_SYS_WRITE, (uint32_t)((nx_file *)fs)->fd, (uint32_t)p, (uint32_t)n);
}

static ssize_t dev_read(struct _reent *r, void *fs, char *p, size_t n) {
    (void)r;
    return (ssize_t)nx_sys3(NX_SYS_READ, (uint32_t)((nx_file *)fs)->fd, (uint32_t)p, (uint32_t)n);
}

static off_t dev_seek(struct _reent *r, void *fs, off_t pos, int dir) {
    (void)r;
    return (off_t)(int32_t)nx_sys3(NX_SYS_LSEEK, (uint32_t)((nx_file *)fs)->fd, (uint32_t)pos, (uint32_t)dir);
}

static int dev_fstat(struct _reent *r, void *fs, struct stat *st) {
    (void)r;
    (void)fs;
    if (!st) return -1;
    memset(st, 0, sizeof(*st));
    st->st_mode = S_IFREG | 0644;
    return 0;
}

static int dev_stat(struct _reent *r, const char *path, struct stat *st) {
    (void)r;
    if (!st) return -1;
    SceIoStat s;
    memset(&s, 0, sizeof(s));
    if ((int)nx_sys2(NX_SYS_STAT, (uint32_t)path, (uint32_t)&s) < 0) return -1;
    memset(st, 0, sizeof(*st));
    st->st_size = (off_t)s.st_size;
    st->st_mode = (s.st_mode & 0040000) ? (S_IFDIR | 0755) : (S_IFREG | 0644);
    return 0;
}

static int dev_unlink(struct _reent *r, const char *path) {
    (void)r;
    return (int)nx_sys1(NX_SYS_UNLINK, (uint32_t)path);
}

static int dev_mkdir(struct _reent *r, const char *path, int mode) {
    (void)r;
    (void)mode;
    return (int)nx_sys2(NX_SYS_MKDIR, (uint32_t)path, 0777);
}

static DIR_ITER *dev_diropen(struct _reent *r, DIR_ITER *it, const char *path) {
    (void)r;
    int h = (int)nx_sys1(NX_SYS_OPENDIR, (uint32_t)path);
    if (h <= 0) return NULL;
    ((nx_dir *)it->dirStruct)->handle = h;
    return it;
}

static int dev_dirnext(struct _reent *r, DIR_ITER *it, char *name, struct stat *st) {
    (void)r;
    SceIoDirent e;
    memset(&e, 0, sizeof(e));
    if ((int)nx_sys2(NX_SYS_READDIR, (uint32_t)((nx_dir *)it->dirStruct)->handle, (uint32_t)&e) != 1) return -1;
    strcpy(name, e.d_name);
    if (st) {
        memset(st, 0, sizeof(*st));
        st->st_size = (off_t)e.d_stat.st_size;
        st->st_mode = (e.d_stat.st_mode & 0040000) ? (S_IFDIR | 0755) : (S_IFREG | 0644);
    }
    return 0;
}

static int dev_dirclose(struct _reent *r, DIR_ITER *it) {
    (void)r;
    return (int)nx_sys1(NX_SYS_CLOSEDIR, (uint32_t)((nx_dir *)it->dirStruct)->handle);
}

static const devoptab_t nx_devoptab = {
    "ironman2",   // device name (also installed as the default device)
    sizeof(nx_file),
    dev_open,
    dev_close,
    dev_write,
    dev_read,
    dev_seek,
    dev_fstat,
    dev_stat,
    NULL,         // link_r
    dev_unlink,
    NULL,         // chdir_r
    NULL,         // rename_r
    dev_mkdir,
    sizeof(nx_dir),
    dev_diropen,
    NULL,         // dirreset_r
    dev_dirnext,
    dev_dirclose,
};

void nx_devoptab_install(void) {
    int dev = AddDevice(&nx_devoptab);
    if (dev >= 0) setDefaultDevice(dev);
}
