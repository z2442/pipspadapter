/* Compare original and relocated MIPS execution, including delay-slot effects. */
#include <assert.h>
#include <stdio.h>
#include "../remotejoy-minus/audio_trampoline.h"
#define PC 0x88010000u
#define TP 0x88020000u
struct Cpu { uint32_t r[32], pc; };
static void plain(struct Cpu *c, uint32_t ins)
{
    if (!ins) return;
    assert(ins >> 26 == 9); /* addiu; wrapping arithmetic matches MIPS */
    unsigned rs = (ins >> 21) & 31, rt = (ins >> 16) & 31;
    if (rt) c->r[rt] = c->r[rs] + (int16_t)ins;
}
static struct Cpu run(const uint32_t *code, unsigned n, uint32_t base, int condition)
{
    struct Cpu c = {{0},base}; c.r[8] = condition; c.r[31] = 0x88030000u;
    unsigned steps = 0;
    while (c.pc >= base && c.pc < base + n * 4) {
        assert(++steps < 12);
        unsigned index = (c.pc - base) / 4;
        uint32_t ins = code[index], op = ins >> 26;
        if (!audio_control(ins)) { plain(&c,ins); c.pc += 4; continue; }
        assert(index + 1 < n);
        unsigned rs = (ins >> 21) & 31, rt = (ins >> 16) & 31;
        bool taken = true, likely = op >= 20 && op <= 23;
        uint32_t dest;
        if (op == 2) dest = ((c.pc + 4) & 0xf0000000u) | ((ins & 0x03ffffffu) << 2);
        else if (!op) dest = c.r[rs];
        else {
            unsigned normal = likely ? op - 16 : op;
            if (normal == 4) taken = c.r[rs] == c.r[rt];
            else if (normal == 5) taken = c.r[rs] != c.r[rt];
            else if (normal == 6) taken = (int32_t)c.r[rs] <= 0;
            else if (normal == 7) taken = (int32_t)c.r[rs] > 0;
            else { assert(normal == 1 && rt <= 3); likely = rt >= 2;
                taken = rt & 1 ? (int32_t)c.r[rs] >= 0 : (int32_t)c.r[rs] < 0; }
            dest = c.pc + 4 + (int16_t)ins * 4;
        }
        if (taken || !likely) plain(&c,code[index + 1]);
        c.pc = taken ? dest : c.pc + 8;
    }
    return c;
}
static void compare(uint32_t first, uint32_t second, uint32_t third)
{
    uint32_t original[3] = {first,second,third}, relocated[AUDIO_TRAMPOLINE_WORDS];
    assert(audio_trampoline(relocated,TP,PC,original));
    unsigned n = audio_control(second) && !audio_control(first) ? 3 : 2;
    for (int condition = -1; condition <= 1; ++condition) {
        struct Cpu before = run(original,n,PC,condition);
        struct Cpu after = run(relocated,AUDIO_TRAMPOLINE_WORDS,TP,condition);
        assert(before.pc == after.pc && !memcmp(before.r,after.r,sizeof(before.r)));
    }
}
int main(void)
{
    const uint32_t increment = 0x25290001; /* addiu t1,t1,1 */
    compare(increment,increment,0);
    const unsigned ops[] = {4,5,6,7,20,21,22,23};
    for (unsigned i = 0; i < sizeof(ops)/sizeof(*ops); ++i) {
        uint32_t branch = (ops[i] << 26) | (8 << 21) | 8;
        compare(branch,increment,0);
        compare(increment,branch,increment);
    }
    for (unsigned rt = 0; rt < 4; ++rt) {
        uint32_t branch = (1u << 26) | (8 << 21) | (rt << 16) | 8;
        compare(branch,increment,0); compare(increment,branch,increment);
    }
    compare(audio_jump(PC + 64),increment,0);
    compare(increment,audio_jump(PC + 64),increment);
    compare(0x03e00008,increment,0); compare(increment,0x03e00008,increment);
    uint32_t out[AUDIO_TRAMPOLINE_WORDS];
    uint32_t unsupported[][3] = {
        {0x0c000000,increment,0}, /* jal */
        {0x03e0f809,increment,0}, /* jalr */
        {0x05100008,increment,0}, /* bltzal */
        {0x45010008,increment,0}, /* coprocessor branch */
        {0x1100ffff,increment,0}, /* branch into patched entry */
        {0x11000008,0x03e00008,0}, /* control transfer in delay slot */
        {increment,0x11000008,0x03e00008}
    };
    for (unsigned i = 0; i < sizeof(unsupported)/sizeof(*unsupported); ++i)
        assert(!audio_trampoline(out,TP,PC,unsupported[i]));
    uint32_t normal[3] = {increment,increment,0};
    assert(!audio_trampoline(out,0x98020000,PC,normal));
    uint32_t saved[2], entry[3];
    memcpy(entry,normal,sizeof(entry));
    assert(audio_patch_entry(entry,saved,out,PC,TP,0x88030000));
    struct Cpu intercepted = run(entry,2,PC,0);
    assert(intercepted.pc == 0x88030000 && intercepted.r[9] == 0);
    memcpy(entry,saved,8);
    assert(!memcmp(entry,normal,sizeof(entry))); /* Full stop restores driver instructions. */
    for (unsigned i = 0; i < sizeof(unsupported)/sizeof(*unsupported); ++i) {
        memcpy(entry,unsupported[i],sizeof(entry));
        assert(!audio_patch_entry(entry,saved,out,PC,TP,0x88030000));
        assert(!memcmp(entry,unsupported[i],sizeof(entry))); /* Syscall fallback leaves driver safe. */
    }
    puts("MIPS audio trampolines preserve registers, branch paths and delay slots; unsafe entries fall back");
}
