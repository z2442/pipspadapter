#ifndef TEST_LWIP_CC_H
#define TEST_LWIP_CC_H
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#define LWIP_RAND() ((uint32_t)rand())
typedef uint32_t sys_prot_t;
#include <stdio.h>
#define LWIP_PLATFORM_DIAG(x) do { printf x; } while (0)
#define LWIP_PLATFORM_ASSERT(message) do { (void)(message); assert(0); } while (0)
#endif
