#ifndef HOSTFS_TEST_TUSB_H
#define HOSTFS_TEST_TUSB_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define TU_ATTR_ALIGNED(n) __attribute__((aligned(n)))
#define XFER_RESULT_SUCCESS 0
#define TUSB_DESC_INTERFACE 4
#define TUSB_DESC_ENDPOINT 5
typedef struct __attribute__((packed)) {
    uint8_t bLength,bDescriptorType,bEndpointAddress,bmAttributes;
    uint16_t wMaxPacketSize;
    uint8_t bInterval;
} tusb_desc_endpoint_t;
typedef struct tuh_xfer tuh_xfer_t;
typedef void (*tuh_xfer_cb_t)(tuh_xfer_t *);
struct tuh_xfer {
    uint8_t daddr,ep_addr;
    uint8_t *buffer;
    uint16_t buflen;
    tuh_xfer_cb_t complete_cb;
    unsigned result,actual_len;
};
bool tuh_edpt_xfer(tuh_xfer_t *xfer);
bool tuh_edpt_abort_xfer(uint8_t address,uint8_t ep);
bool tuh_edpt_open(uint8_t address,const tusb_desc_endpoint_t *ep);
bool tuh_descriptor_get_configuration(uint8_t address,uint8_t index,void *buffer,uint16_t size,tuh_xfer_cb_t cb,uintptr_t data);
bool tuh_descriptor_get_device(uint8_t address,void *buffer,uint16_t size,tuh_xfer_cb_t cb,uintptr_t data);
void tuh_task(void);
void tusb_init(void);
#endif
