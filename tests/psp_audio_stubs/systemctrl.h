#include <stdint.h>
uintptr_t sctrlHENFindFunction(const char *module,const char *library,unsigned nid);
void sctrlHENPatchSyscall(void *original,void *replacement);
