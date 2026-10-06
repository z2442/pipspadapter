#ifndef RJM_PSP_SDK_COMPAT_H
#define RJM_PSP_SDK_COMPAT_H
#include <pspinit.h>
#include <pspctrl_kernel.h>
/* Older SDK names for the same firmware exports and mask values. */
#ifdef sceKernelInitKeyConfig
#define sceKernelApplicationType sceKernelInitKeyConfig
#endif
#ifdef sceCtrlSetButtonMasks
#define SCE_CTRL_MASK_APPLY_BUTTONS 2
#define SCE_CTRL_MASK_NO_MASK 0
#define sceCtrlSetButtonIntercept sceCtrlSetButtonMasks
#endif
#endif
