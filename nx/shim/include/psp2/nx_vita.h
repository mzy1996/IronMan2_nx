// Vita SDK surface used by the Iron Man 2 runtime (src/source/*.c), re-implemented on top of the
// nx_syscalls ABI.  Layouts match the Vita SDK where the runtime interprets the fields.
#pragma once

#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>



#include "../include/nx_syscalls.h"

typedef int SceUID;
typedef unsigned int SceMode;
typedef unsigned int SceSize;
typedef unsigned int SceUInt;
typedef int64_t SceOff;
typedef uint32_t SceSize2;

typedef struct SceDateTime {
    uint16_t year, month, day, hour, minute, second;
    uint32_t microsecond;
} SceDateTime;

typedef struct SceIoStat {
    SceMode st_mode;
    unsigned int st_attr;
    SceOff st_size;
    SceDateTime st_ctime_, st_atime_, st_mtime_; // trailing _ avoids newlib stat macros
    unsigned int st_private[6];
} SceIoStat;

typedef struct SceIoDirent {
    SceIoStat d_stat;
    char d_name[256];
    void *d_private;
    int dummy;
} SceIoDirent;

typedef struct SceCtrlData {
    uint32_t timeStamp;
    uint32_t buttons;
    uint8_t lx, ly, rx, ry;
    uint8_t lt, rt;
    uint8_t reserved[4];
} SceCtrlData;

typedef struct SceTouchReport {
    uint8_t id;
    uint8_t force;
    int16_t x, y;
    int16_t reserved;
} SceTouchReport;

typedef struct SceTouchData {
    uint64_t timeStamp;
    unsigned int status;
    unsigned int reportNum;
    SceTouchReport report[8];
} SceTouchData;

typedef struct SceAudioOutPortType {
    int type;
} SceAudioOutPortType;

typedef int (*SceKernelThreadEntry)(SceSize args, void *argp);

typedef struct SceKernelThreadOptParam {
    SceSize size;
} SceKernelThreadOptParam;

typedef struct SceKernelSemaOptParam {
    SceSize size;
} SceKernelSemaOptParam;

typedef struct SceKernelMutexOptParam {
    SceSize size;
} SceKernelMutexOptParam;

typedef struct SceAppUtilInitParam {
    int size;
    int systemParam;
    int pad;
} SceAppUtilInitParam;

typedef struct SceAppUtilBootParam {
    int size;
    int appData;
    int pad;
} SceAppUtilBootParam;

typedef struct SceCommonDialogConfigParam {
    int language;
    int enterButtonAssign;
    int pad[3];
} SceCommonDialogConfigParam;

typedef struct SceImeDialogParam {
    int size;
    int type;
    int option;
    unsigned int supportedLanguages;
    unsigned char languagesForced;
    unsigned char textBoxMode;
    const uint16_t *title;
    uint32_t maxTextLength;
    const uint16_t *initialText;
    uint16_t *inputTextBuffer;
    void *arg;
} SceImeDialogParam;

typedef struct SceImeDialogResult {
    int size;
    int result;
    int button;
} SceImeDialogResult;

enum {
    SCE_CTRL_START = 0x00000800,
    SCE_CTRL_SELECT = 0x00010000,
    SCE_CTRL_UP = 0x00000010,
    SCE_CTRL_RIGHT = 0x00000020,
    SCE_CTRL_DOWN = 0x00000040,
    SCE_CTRL_LEFT = 0x00000080,
    SCE_CTRL_LTRIGGER = 0x00000100,
    SCE_CTRL_RTRIGGER = 0x00000200,
    SCE_CTRL_TRIANGLE = 0x00001000,
    SCE_CTRL_CIRCLE = 0x00002000,
    SCE_CTRL_CROSS = 0x00004000,
    SCE_CTRL_SQUARE = 0x00008000,
};

enum { SCE_CTRL_MODE_DIGITAL = 1, SCE_CTRL_MODE_ANALOG = 2 };
enum { SCE_TOUCH_PORT_FRONT = 0, SCE_TOUCH_PORT_BACK = 1 };
enum { SCE_TOUCH_SAMPLING_STATE_START = 0, SCE_TOUCH_SAMPLING_STATE_STOP = 1 };
enum { SCE_SYSTEM_PARAM_ID_LANG = 1, SCE_SYSTEM_PARAM_ID_ENTER_BUTTON = 2 };
enum { SCE_SYSMODULE_SQLITE = 0x1F };
enum { SCE_AUDIO_OUT_PORT_TYPE_MAIN = 0 };
enum { SCE_AUDIO_OUT_MODE_MONO = 0, SCE_AUDIO_OUT_MODE_STEREO = 1 };
enum { SCE_FALSE = 0, SCE_TRUE = 1 };
enum { SCE_IME_TYPE_DEFAULT = 0 };
enum { SCE_IME_DIALOG_TEXTBOX_MODE_DEFAULT = 0, SCE_IME_DIALOG_TEXTBOX_MODE_PASSWORD = 1 };
enum { SCE_IME_DIALOG_BUTTON_NONE = -1, SCE_IME_DIALOG_BUTTON_ENTER = 0, SCE_IME_DIALOG_BUTTON_CLOSE = 1 };
enum { SCE_COMMON_DIALOG_STATUS_NONE = 0, SCE_COMMON_DIALOG_STATUS_RUNNING = 1, SCE_COMMON_DIALOG_STATUS_FINISHED = 2 };

#ifndef SCE_IO_O_RDONLY
#define SCE_IO_O_RDONLY 0x0001
#define SCE_IO_O_WRONLY 0x0002
#define SCE_IO_O_RDWR 0x0003
#define SCE_IO_O_CREAT 0x0100
#define SCE_IO_O_TRUNC 0x0400
#define SCE_IO_O_APPEND 0x0800
#define SCE_O_RDONLY SCE_IO_O_RDONLY
#define SCE_O_WRONLY SCE_IO_O_WRONLY
#define SCE_O_RDWR SCE_IO_O_RDWR
#define SCE_O_CREAT SCE_IO_O_CREAT
#define SCE_O_TRUNC SCE_IO_O_TRUNC
#define SCE_O_APPEND SCE_IO_O_APPEND
#define SCE_SEEK_SET SCE_IO_SEEK_SET
#define SCE_SEEK_CUR SCE_IO_SEEK_CUR
#define SCE_SEEK_END SCE_IO_SEEK_END
#define SCE_IO_SEEK_SET 0
#define SCE_IO_SEEK_CUR 1
#define SCE_IO_SEEK_END 2
#endif

#define SCE_KERNEL_CPU_MASK_USER_2 0x0004
#define SCE_KERNEL_MEMBLOCK_TYPE_USER_RW 0x0C20D060
#define SCE_KERNEL_MEMBLOCK_TYPE_USER_RX 0x0C20D050

int sceKernelGetMemBlockBase(int id, void **base);
int sceKernelGetProcessTimeWide(void);
uint64_t sceKernelGetProcessTimeWide64(void);
void sceKernelDelayThread(SceUInt usec);
void sceKernelExitProcess(int code);
SceUID sceKernelGetThreadId(void);

SceUID sceKernelCreateThread(const char *name, SceKernelThreadEntry entry, int priority, int stackSize, int attr,
                             int cpuAffinityMask, const SceKernelThreadOptParam *opt);
int sceKernelStartThread(SceUID thid, SceSize arglen, void *argp);
int sceKernelWaitThreadEnd(SceUID thid, int *status, SceUInt *timeout);
int sceKernelDeleteThread(SceUID thid);
int sceKernelWaitThreadEndCB(SceUID thid, int *status, SceUInt *timeout);

SceUID sceKernelCreateSema(const char *name, unsigned int attr, int init, int max, const SceKernelSemaOptParam *opt);
int sceKernelWaitSema(SceUID semaid, int signal, SceUInt *timeout);
int sceKernelSignalSema(SceUID semaid, int signal);
int sceKernelDeleteSema(SceUID semaid);
int sceKernelPollSema(SceUID semaid, int signal);

SceUID sceKernelCreateMutex(const char *name, unsigned int attr, int init, const SceKernelMutexOptParam *opt);
int sceKernelLockMutex(SceUID mutexid, int count, SceUInt *timeout);
int sceKernelUnlockMutex(SceUID mutexid, int count);
int sceKernelDeleteMutex(SceUID mutexid);

SceUID sceIoOpen(const char *file, int flags, SceMode mode);
int sceIoClose(SceUID fd);
int sceIoRead(SceUID fd, void *data, SceSize size);
int sceIoWrite(SceUID fd, const void *data, SceSize size);
SceOff sceIoLseek(SceUID fd, SceOff offset, int whence);
int sceIoMkdir(const char *dir, SceMode mode);
int sceIoRmdir(const char *dir);
int sceIoGetstat(const char *file, SceIoStat *stat);
SceUID sceIoDopen(const char *dirname);
int sceIoDread(SceUID fd, SceIoDirent *dir);
int sceIoDclose(SceUID fd);

int scePowerSetArmClockFrequency(int freq);
int scePowerSetBusClockFrequency(int freq);
int scePowerSetGpuClockFrequency(int freq);
int scePowerSetGpuXbarClockFrequency(int freq);
int sceSysmoduleLoadModule(int id);
int sceSysmoduleUnloadModule(int id);

int sceAppUtilInit(SceAppUtilInitParam *init, SceAppUtilBootParam *boot);
int sceAppUtilSystemParamGetInt(int id, int *value);
int sceCommonDialogConfigParamInit(SceCommonDialogConfigParam *cfg);
int sceCommonDialogSetConfigParam(const SceCommonDialogConfigParam *cfg);

int sceCtrlSetSamplingMode(int mode);
int sceCtrlPeekBufferPositive(int port, SceCtrlData *pad, int count);
int sceTouchSetSamplingState(int port, int state);
int sceTouchPeek(int port, SceTouchData *data, int count);

int sceAudioOutOpenPort(int type, int len, int freq, int mode);
int sceAudioOutOutput(int port, const void *buf);
int sceAudioOutReleasePort(int port);
int sceAudioOutSetVolume(int port, int flag, int *vol);

int sceImeDialogParamInit(SceImeDialogParam *p);
int sceImeDialogInit(const SceImeDialogParam *p);
int sceImeDialogGetStatus(void);
int sceImeDialogGetResult(SceImeDialogResult *r);
int sceImeDialogTerm(void);

void sceClibPrintf(const char *fmt, ...);
int sceClibSnprintf(char *s, size_t n, const char *fmt, ...);
