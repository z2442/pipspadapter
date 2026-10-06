/* Exercise the actual backported controller and buffer code against RAM MMIO.
   Hardware alias-write/IRQ timing is not simulated; transitions are explicit. */
#include "tusb_option.h"
#include "pico.h"
#include "hardware/structs/usb.h"
static usb_hw_t registers;
static usb_host_dpram_t dpram __attribute__((aligned(4096)));
#undef usb_hw
#undef usb_dpram
#undef usbh_dpram
#define usb_hw (&registers)
#define usb_dpram ((usb_device_dpram_t *)&dpram)
#define usbh_dpram (&dpram)
#undef USBCTRL_DPRAM_BASE
#define USBCTRL_DPRAM_BASE ((uintptr_t)&dpram)
#include "../third_party/tinyusb-rp2/rp2040_usb.c"
#include "../third_party/tinyusb-rp2/hcd_rp2040.c"
void rp2_test_poll(void) { registers.sie_ctrl &= ~USB_SIE_CTRL_STOP_TRANS_BITS; }
static unsigned completed;
static uint8_t completed_ep;
static unsigned completed_bytes;
static bool expect_failure;
tusb_speed_t tuh_speed_get(uint8_t daddr) { (void)daddr; return TUSB_SPEED_FULL; }
void hcd_event_handler(hcd_event_t const *event, bool in_isr)
{
    (void)in_isr;
    if (event->event_id == HCD_EVENT_XFER_COMPLETE)
    {
        assert(event->xfer_complete.result ==
               (expect_failure ? XFER_RESULT_FAILED : XFER_RESULT_SUCCESS));
        completed++;
        completed_ep = event->xfer_complete.ep_addr;
        completed_bytes = event->xfer_complete.len;
    }
}
static void open_bulk(uint8_t address)
{
    tusb_desc_endpoint_t desc = {.bLength = 7, .bDescriptorType = TUSB_DESC_ENDPOINT,
                                .bEndpointAddress = address, .wMaxPacketSize = 64};
    desc.bmAttributes.xfer = TUSB_XFER_BULK;
    assert(hcd_edpt_open(0, 1, &desc));
    assert(edpt_find(1, address)->interrupt_num == 0);
}
static void finish_out_packet(unsigned id)
{
    io_rw_16 *bc = (io_rw_16 *)&dpram.epx_buf_ctrl;
    bc[id] &= ~(USB_BUF_CTRL_AVAIL | USB_BUF_CTRL_FULL);
    if (rp2usb_xfer_continue(epx, &dpram.epx_ctrl, &dpram.epx_buf_ctrl, id, false))
        xfer_complete_isr(epx, XFER_RESULT_SUCCESS, true);
}
int main(void)
{
    assert(hcd_init(0, NULL));
    registers.sie_status = SIE_CTRL_SPEED_FULL << USB_SIE_STATUS_SPEED_LSB;
    registers.sie_ctrl |= USB_SIE_CTRL_SOF_EN_BITS;
    open_bulk(0x85); open_bulk(0x04); open_bulk(0x02);
    uint8_t receive_buffer[512], network[512], controller[20];
    memset(network, 0xa5, sizeof(network)); memset(controller, 0x5a, sizeof(controller));
    /* An idle USBNet IN must yield to a controller write when it NAKs. */
    assert(hcd_edpt_xfer(0, 1, 0x85, receive_buffer, sizeof(receive_buffer)));
    assert(!(dpram.epx_ctrl & EP_CTRL_DOUBLE_BUFFERED_BITS));
    assert(hcd_edpt_xfer(0, 1, 0x02, controller, sizeof(controller)));
    assert(edpt_find(1, 0x02)->state == EPSTATE_PENDING);
    unsigned pid = epx->next_pid;
    epx_save_context(epx); /* hardware has stopped on NAK */
    assert(epx->remaining_len == sizeof(receive_buffer) && epx->next_pid == (pid ^ 1));
    epx_switch_ep(edpt_find(1, 0x02));
    assert(!memcmp(dpram.epx_data, controller, sizeof(controller)));
    finish_out_packet(0);
    assert(completed == 1 && completed_ep == 0x02 && completed_bytes == 20);
    assert(epx->ep_addr == 0x85); /* IN remains pending and resumes */
    /* Yield again, then transfer 8 bulk packets without advancing SOF_RD. */
    assert(hcd_edpt_xfer(0, 1, 0x04, network, sizeof(network)));
    epx_save_context(epx); epx_switch_ep(edpt_find(1, 0x04));
    assert(dpram.epx_ctrl & EP_CTRL_DOUBLE_BUFFERED_BITS);
    unsigned frame = registers.sof_rd;
    for (unsigned i = 0; i < 8; ++i)
    {
        assert(!memcmp(dpram.epx_data + (i % 2) * 64, network + i * 64, 64));
        finish_out_packet(i % 2);
    }
    assert(registers.sof_rd == frame);
    assert(completed == 2 && completed_ep == 0x04 && completed_bytes == sizeof(network));
    assert(epx->ep_addr == 0x85);
    /* Single-buffer RX handles a short batch without consuming the next one. */
    memcpy(dpram.epx_data, "short", 5);
    dpram.epx_buf_ctrl = 5 | USB_BUF_CTRL_FULL;
    assert(rp2usb_xfer_continue(epx, &dpram.epx_ctrl, &dpram.epx_buf_ctrl, 0, true));
    xfer_complete_isr(epx, XFER_RESULT_SUCCESS, true);
    assert(completed == 3 && completed_bytes == 5 && !memcmp(receive_buffer, "short", 5));
    hcd_device_close(0, 1);
    assert(!edpt_find(1, 0x85) && !edpt_find(1, 0x04));
    /* Abort both pending and active transfers without completion callbacks;
       cancelled buffers must be reusable without a cable/power cycle. */
    open_bulk(0x85); open_bulk(0x04); open_bulk(0x02);
    assert(hcd_edpt_xfer(0, 1, 0x85, receive_buffer, sizeof(receive_buffer)));
    assert(hcd_edpt_xfer(0, 1, 0x04, network, sizeof(network)));
    assert(hcd_edpt_xfer(0, 1, 0x02, controller, sizeof(controller)));
    assert(hcd_edpt_abort_xfer(0, 1, 0x04));
    assert(edpt_find(1, 0x04)->state == EPSTATE_IDLE);
    assert(hcd_edpt_abort_xfer(0, 1, 0x85));
    assert(epx->ep_addr == 0x02 && epx->state == EPSTATE_ACTIVE);
    assert(completed == 3);
    finish_out_packet(0);
    assert(completed == 4 && completed_ep == 0x02);
    assert(hcd_edpt_xfer(0, 1, 0x04, network, sizeof(network)));
    assert(hcd_edpt_abort_xfer(0, 1, 0x04));
    assert(epx->state == EPSTATE_IDLE && completed == 4);
    assert(hcd_edpt_xfer(0, 1, 0x04, network, sizeof(network)));
    for (unsigned i = 0; i < 8; ++i) finish_out_packet(i % 2);
    assert(completed == 5 && completed_bytes == sizeof(network));
    hcd_device_close(0, 1);
    /* Enumeration/RemoteJoy control stages must retain the USB DATA1 rule,
       including an OUT data stage with the same direction as SETUP. */
    tusb_desc_endpoint_t control = {.bLength = 7, .bDescriptorType = TUSB_DESC_ENDPOINT,
                                   .bEndpointAddress = 0, .wMaxPacketSize = 64};
    assert(hcd_edpt_open(0, 1, &control));
    const uint8_t setup[8] = {0x40, 0x12, 0, 0, 0, 0, 20, 0};
    assert(hcd_setup_send(0, 1, setup));
    for (unsigned i = 0; i < sizeof(setup); ++i) assert(dpram.setup_packet[i] == setup[i]);
    registers.ints = USB_INTS_TRANS_COMPLETE_BITS;
    hcd_rp2040_irq();
    registers.ints = 0;
    assert(completed == 6 && completed_ep == 0 && completed_bytes == 8);
    assert(hcd_edpt_xfer(0, 1, 0, controller, sizeof(controller)));
    assert(dpram.epx_buf_ctrl & USB_BUF_CTRL_DATA1_PID);
    finish_out_packet(0);
    assert(completed == 7 && completed_bytes == 20);
    assert(hcd_edpt_xfer(0, 1, 0x80, receive_buffer, 0));
    assert(dpram.epx_buf_ctrl & USB_BUF_CTRL_DATA1_PID);
    dpram.epx_buf_ctrl = USB_BUF_CTRL_FULL | USB_BUF_CTRL_LAST;
    assert(rp2usb_xfer_continue(epx, &dpram.epx_ctrl, &dpram.epx_buf_ctrl, 0, true));
    xfer_complete_isr(epx, XFER_RESULT_SUCCESS, true);
    assert(completed == 8 && completed_ep == 0x80 && completed_bytes == 0);
    hcd_device_close(0, 1);
    open_bulk(0x85); open_bulk(0x02);
    assert(hcd_edpt_xfer(0, 1, 0x85, receive_buffer, sizeof(receive_buffer)));
    assert(hcd_edpt_xfer(0, 1, 0x02, controller, sizeof(controller)));
    /* A hardware receive timeout must not strand the controller/config/DHCP
       transfers waiting behind the failed endpoint until Pico reboot. */
    expect_failure = true;
    registers.ints = USB_INTS_ERROR_RX_TIMEOUT_BITS;
    hcd_rp2040_irq();
    registers.ints = 0;
    expect_failure = false;
    assert(completed == 9 && completed_ep == 0x85);
    assert(epx->ep_addr == 0x02 && epx->state == EPSTATE_ACTIVE);
    finish_out_packet(0);
    assert(completed == 10 && completed_ep == 0x02);
    assert(hcd_edpt_xfer(0, 1, 0x85, receive_buffer, sizeof(receive_buffer)));
    hcd_device_close(0, 1); /* close an active transfer */
    assert(dpram.epx_buf_ctrl == 0 && !edpt_find(1, 0x85));
    for (unsigned cycle = 0; cycle < 2000; ++cycle)
    {
        open_bulk(0x85); open_bulk(0x02);
        assert(hcd_edpt_xfer(0, 1, 0x85, receive_buffer, sizeof(receive_buffer)));
        assert(hcd_edpt_xfer(0, 1, 0x02, controller, sizeof(controller)));
        unsigned before = completed;
        assert(hcd_edpt_abort_xfer(0, 1, 0x85));
        assert(epx->ep_addr == 0x02);
        finish_out_packet(0);
        assert(completed == before + 1 && completed_bytes == sizeof(controller));
        hcd_device_close(0, 1);
        assert(!edpt_find(1, 0x85) && !edpt_find(1, 0x02));
    }
    puts("RP2350 bulk/control, cancellation, timeout recovery and short RX tests passed");
}
