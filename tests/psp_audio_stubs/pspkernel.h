#ifndef MOCK_PSP_KERNEL_H
#define MOCK_PSP_KERNEL_H
#include <stdint.h>
#include <stddef.h>
typedef int SceUID;
typedef unsigned SceSize;
typedef unsigned SceUInt;
uint64_t sceKernelGetSystemTimeWide(void);
unsigned sceKernelGetSystemTimeLow(void);
int sceKernelGetModel(void);
SceUID sceKernelGetThreadId(void);
int sceKernelPollSema(SceUID id,int count);
int sceKernelWaitSema(SceUID id,int count,SceUInt *timeout);
int sceKernelSignalSema(SceUID id,int count);
SceUID sceKernelCreateSema(const char *name,int attr,int initial,int max,void *option);
int sceKernelDeleteSema(SceUID id);
int sceKernelDelayThread(unsigned delay);
SceUID sceKernelCreateThread(const char *name,int (*entry)(SceSize,void *),int priority,int size,int attr,void *option);
int sceKernelStartThread(SceUID id,unsigned size,void *arg);
int sceKernelWaitThreadEnd(SceUID id,SceUInt *timeout);
int sceKernelDeleteThread(SceUID id);
void sceKernelDcacheWritebackInvalidateAll(void);
void sceKernelIcacheInvalidateAll(void);
#endif
