/* Relocate a PSP MIPS entry without changing registers or its delay slot.
 * Unsupported control transfers leave the entry intact for syscall fallback. */
#ifndef AUDIO_TRAMPOLINE_H
#define AUDIO_TRAMPOLINE_H
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#define AUDIO_TRAMPOLINE_WORDS 8
static unsigned audio_control(uint32_t ins)
{
    unsigned op = ins >> 26;
    if (op == 2) return 1; /* j */
    if (op == 0 && (ins & 63) == 8) return 2; /* jr */
    if ((op >= 4 && op <= 7) || (op >= 20 && op <= 23) ||
        (op == 1 && (((ins >> 16) & 31) <= 3))) return 3;
    /* Linking branches, jal/jalr and coprocessor branches need more relocation. */
    if (op == 1 || op == 3 || (op == 0 && (ins & 63) == 9) ||
        (op >= 16 && op <= 18 && ((ins >> 21) & 31) == 8)) return 4;
    return 0;
}
static uint32_t audio_jump(uint32_t address)
{ return 0x08000000u | ((address & 0x0fffffffu) >> 2); }
static bool audio_trampoline(uint32_t out[AUDIO_TRAMPOLINE_WORDS], uint32_t at,
                             uint32_t pc, const uint32_t in[3])
{
    if ((pc ^ at) & 0xf0000000u) return false;
    memset(out, 0, AUDIO_TRAMPOLINE_WORDS * sizeof(*out));
    unsigned first = audio_control(in[0]), second = audio_control(in[1]);
    if (!first && !second) {
        out[0] = in[0]; out[1] = in[1]; out[2] = audio_jump(pc + 8);
        return true;
    }
    unsigned index = first ? 0 : 1, type = first ? first : second;
    uint32_t ins = in[index], branch_pc = pc + index * 4;
    if (type == 4 || audio_control(in[index + 1])) return false;
    if (index) out[0] = in[0];
    out[index + 1] = in[index + 1]; /* Original delay slot, including branch-likely annul. */
    if (type == 2) { out[index] = ins; return true; }
    uint32_t dest = type == 1 ? ((branch_pc + 4) & 0xf0000000u) |
        ((ins & 0x03ffffffu) << 2) : branch_pc + 4 + (int16_t)ins * 4;
    /* A branch back into overwritten instructions cannot use the old entry. */
    if (dest >= pc && dest < pc + 8) return false;
    if (type == 1) { out[index] = audio_jump(dest); return true; }
    if ((dest ^ at) & 0xf0000000u) return false;
    out[index] = (ins & 0xffff0000u) | 3; /* Taken path at index + 4. */
    out[index + 2] = audio_jump(branch_pc + 8);
    out[index + 4] = audio_jump(dest);
    return true;
}
static bool audio_patch_entry(uint32_t entry[3], uint32_t saved[2],
                              uint32_t trampoline[AUDIO_TRAMPOLINE_WORDS],
                              uint32_t pc, uint32_t at, uint32_t replacement)
{
    if (((pc ^ replacement) & 0xf0000000u) ||
        !audio_trampoline(trampoline,at,pc,entry)) return false;
    memcpy(saved,entry,8);
    entry[0] = audio_jump(replacement); entry[1] = 0;
    return true;
}
#endif
