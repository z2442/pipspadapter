#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../remotejoy-minus/pico2w/psp_host.c"
uint32_t mock_audio_us;
static bool reject_once,pops;
static unsigned submits,aborts,received;
static tuh_xfer_t active;
bool tuh_edpt_xfer(tuh_xfer_t *xfer)
{
    ++submits;
    if (reject_once) { reject_once = false; return false; }
    active = *xfer; return true;
}
bool tuh_edpt_abort_xfer(uint8_t address,uint8_t ep)
{ assert(address == 1 && (ep == 0x81 || ep == 2)); ++aborts; return true; }
uint32_t gw_audio_receive(const uint8_t *packet,unsigned size)
{ assert(pg_audio_packet_valid(packet,size)); ++received; return PG_AUDIO_ROUTE | PG_AUDIO_MUTE; }
void gw_usbnet_reset(void) { }
void gw_config_reset(void) { }
void gw_audio_usb_reset(void) { }
void rjm_controller_set_pops_context(bool value) { pops = value; }
static void advance(unsigned ms) { mock_audio_us += ms * 1000; hostfs_task(); }
static void probe(void)
{
    pg_w32(g_cmd_buf,PG_AUDIO_MAGIC); pg_w32(g_cmd_buf + 4,PG_AUDIO_COMMAND);
    pg_w32(g_cmd_buf + 8,0); pg_w32(g_cmd_buf + 12,0x80000000u);
    active.result = XFER_RESULT_SUCCESS; active.actual_len = 16;
    active.complete_cb(&active);
}
static void done(unsigned result,unsigned bytes)
{ active.result = result; active.actual_len = bytes; active.complete_cb(&active); }
int main(void)
{
    g_daddr = 1; g_eps.bulk_in = 0x81; g_eps.bulk_cmd = 2;
    g_handshake_complete = true; g_hostfs_phase = FS_READ_PENDING;
    reject_once = true; hostfs_task();
    assert(g_hostfs_phase == FS_READ_PENDING && submits == 1);
    advance(9); assert(submits == 1);
    advance(1); assert(g_hostfs_phase == FS_READING && active.buflen == 1024);
    probe(); assert(received == 1 && g_hostfs_phase == FS_REPLY_PENDING);
    assert(pg_u32(g_cmd_buf + 8) == (PG_AUDIO_ROUTE | PG_AUDIO_MUTE));
    reject_once = true; hostfs_task(); assert(g_hostfs_phase == FS_REPLY_PENDING);
    advance(10); assert(g_hostfs_phase == FS_REPLYING && active.buflen == 12);
    done(1,0); assert(g_hostfs_phase == FS_REPLY_PENDING);
    advance(10); assert(g_hostfs_phase == FS_REPLYING);
    done(0,12); hostfs_task(); assert(g_hostfs_phase == FS_READING);
    /* Idle/stuck reads rearm; stale callbacks cannot overwrite the pending phase. */
    advance(2000); assert(aborts == 1 && g_hostfs_phase == FS_READ_PENDING);
    done(0,16); assert(g_hostfs_phase == FS_READ_PENDING);
    advance(10); assert(g_hostfs_phase == FS_READING);
    /* Context and short probes share the same full-size read. */
    pg_w32(g_cmd_buf,RJM_HOSTFS_MAGIC); pg_w32(g_cmd_buf + 4,RJM_HOSTFS_CMD_CONTEXT);
    pg_w32(g_cmd_buf + 8,RJM_CONTEXT_POPS);
    done(0,12); assert(pops && g_hostfs_phase == FS_REPLY_PENDING);
    hostfs_task(); assert(g_hostfs_phase == FS_REPLYING);
    uint8_t reply[12]; memcpy(reply,g_cmd_buf,12);
    advance(250); assert(aborts == 2 && g_hostfs_phase == FS_REPLY_PENDING);
    advance(10); assert(g_hostfs_phase == FS_REPLYING && !memcmp(reply,g_cmd_buf,12));
    done(0,12); hostfs_task(); assert(g_hostfs_phase == FS_READING);
    done(1,0); assert(g_hostfs_phase == FS_READ_PENDING);
    advance(10); probe(); hostfs_task(); done(0,12); hostfs_task();
    assert(received == 2 && g_hostfs_phase == FS_READING);
    reset_host(); assert(g_hostfs_phase == FS_IDLE && !g_handshake_complete);
    done(0,16); assert(g_hostfs_phase == FS_IDLE);
    puts("RemoteJoy HostFS probe/reply submission, callback and timeout recovery tests passed");
}
