/* JIT M1 test on the phone: A32 words (as SpiderMonkey's ARM backend writes them) are
 * translated by A32ToT32.h, written to executable memory and run, and their result compared.
 * Build: .\scripts\build-smoke.ps1 -Source jit\thumb2\test\a32_exec_test.cpp
 * Run on the phone: rfx debug <dir>\a32_exec_test.exe */
#include <windows.h>
#include <stdio.h>
#include <string.h>

#include "../A32ToT32.h"

using namespace rfx::thumb2;

typedef int (*Fn)(int a, int b, int c, int* mem);

struct Case {
    const char* name;
    uint32_t a32[12];         // ends with BX LR (or 0 = untranslatable on purpose)
    int a, b, c;
    int expect;
    bool mustFail;            // the translator should refuse it
};

static const uint32_t BX_LR = 0xE12FFF1E;

static const Case kCases[] = {
    { "add r0, r0, r1",               { 0xE0800001, BX_LR }, 5, 7, 0, 12 },
    { "sub r0, r0, #1",               { 0xE2400001, BX_LR }, 10, 0, 0, 9 },
    { "movw/movt r0, #0xABCD1234",    { 0xE3010234, 0xE34A0BCD, BX_LR }, 0, 0, 0, int(0xABCD1234u) },
    { "mul r0, r0, r1",               { 0xE0000190, BX_LR }, 6, 7, 0, 42 },
    { "mla r0, r0, r1, r2",           { 0xE0202190, BX_LR }, 6, 7, 100, 142 },
    { "cmp; movgt #1; movle #0 (5>3)", { 0xE1500001, 0xC3A00001, 0xD3A00000, BX_LR }, 5, 3, 0, 1 },
    { "cmp; movgt #1; movle #0 (2>9)", { 0xE1500001, 0xC3A00001, 0xD3A00000, BX_LR }, 2, 9, 0, 0 },
    { "add r0, r0, r1, lsl #3",       { 0xE0800181, BX_LR }, 1, 2, 0, 17 },
    { "orr #0xFF000000; bic #0xFF",   { 0xE38004FF, 0xE3C000FF, BX_LR }, 0x1234, 0, 0, int(0xFF001200u) },
    { "str r1,[r3,#4]; ldr r0,[r3,#4]", { 0xE5831004, 0xE5930004, BX_LR }, 0, 77, 0, 77 },
    { "strb r1,[r3,#8]; ldrb r0,[r3,#8]", { 0xE5C31008, 0xE5D30008, BX_LR }, 0, 0x1FF, 0, 0xFF },
    { "ldr r0, [r3, #-4]",            { 0xE5130004, BX_LR }, 0, 0, 0, 0x5A5A },
    { "rsb r0, r0, #0; mvn r0, r0",   { 0xE2600000, 0xE1E00000, BX_LR }, 9, 0, 0, 8 },  // ~(-9) = 8
    { "tst #1; movne #7; moveq #9",   { 0xE3100001, 0x13A00007, 0x03A00009, BX_LR }, 3, 0, 0, 7 },
    { "rsc r0, r0, r1 (refused)",     { 0xE0E00001, BX_LR }, 0, 0, 0, 0, true },
    // push {r4} (str r4, [sp, #-4]!); mov r4, #33; add r0, r0, r4; pop {r4} (ldr r4, [sp], #4)
    { "str [sp,#-4]! / ldr [sp],#4",  { 0xE52D4004, 0xE3A04021, 0xE0800004, 0xE49D4004, BX_LR }, 9, 0, 0, 42 },
    // stmdb sp!, {r4, r5}; mov r4,#1; mov r5,#2; add r0, r4, r5; ldmia sp!, {r4, r5}
    { "stmdb/ldmia sp!, {r4, r5}",    { 0xE92D0030, 0xE3A04001, 0xE3A05002, 0xE0840005, 0xE8BD0030, BX_LR }, 0, 0, 0, 3 },
    // sdiv r0, r0, r1  (cond 0111 0001 Rd 1111 Rm 0001 Rn: Rd=r0, Rm=r1, Rn=r0)
    { "sdiv r0, r0, r1 (-42/5)",      { 0xE710F110, BX_LR }, -42, 5, 0, -8 },
    // udiv r0, r0, r1
    { "udiv r0, r0, r1",              { 0xE730F110, BX_LR }, 100, 7, 0, 14 },
    // clz r0, r0
    { "clz r0, r0",                   { 0xE16F0F10, BX_LR }, 0x00010000, 0, 0, 15 },
    // sxtb r0, r0 / uxth r0, r0
    { "sxtb r0, r0",                  { 0xE6AF0070, BX_LR }, 0x1FF, 0, 0, -1 },
    { "uxth r0, r0",                  { 0xE6FF0070, BX_LR }, -1, 0, 0, 0xFFFF },
    // mls r0, r0, r1, r2: r2 - r0*r1
    { "mls r0, r0, r1, r2",           { 0xE0602190, BX_LR }, 3, 4, 20, 8 },
    // smull r2, r3, r0, r1; mov r0, r3 (high word of -2 * 0x40000000 = -1)
    { "smull r2, r3, r0, r1 (hi)",    { 0xE0C32190, 0xE1A00003, BX_LR }, -2, 0x40000000, 0, -1 },
    // mov r0, r0, lsl r1
    { "mov r0, r0, lsl r1",           { 0xE1A00110, BX_LR }, 3, 4, 0, 48 },
    // strh r1, [r3, #2]; ldrsh r0, [r3, #2]
    { "strh/ldrsh [r3, #2]",          { 0xE1C310B2, 0xE1D300F2, BX_LR }, 0, 0x8001, 0, int(0xFFFF8001u) },
    // str r1, [r3, r2, lsl #2]; ldr r0, [r3, r2, lsl #2]
    { "str/ldr [r3, r2, lsl #2]",     { 0xE7831102, 0xE7930102, BX_LR }, 0, 99, 1, 99 },
    // ldrex/strex round trip: ldrex r0, [r3]; add r0, r0, #1; strex r1, r0, [r3]; ldr r0, [r3]
    { "ldrex/strex [r3]",             { 0xE1930F9F, 0xE2800001, 0xE1831F90, 0xE5930000, BX_LR }, 0, 0, 0, 1 },
    // mov r1, sp; add r0, sp, r2; sub r0, r0, r1 -> r2
    { "mov r1, sp; add r0, sp, r2",   { 0xE1A0100D, 0xE08D0002, 0xE0400001, BX_LR }, 0, 0, 77, 77 },
    // sub sp, sp, #8; str r0, [sp]; ldr r0, [sp]; add sp, sp, #8
    { "sub/add sp, sp, #8 + stack",   { 0xE24DD008, 0xE58D0000, 0xE59D0000, 0xE28DD008, BX_LR }, 31, 0, 0, 31 },
    // push {lr}; mov r0, #5; pop {pc}  (str lr, [sp, #-4]! ... ldr pc, [sp], #4)
    { "push {lr}; ...; pop {pc}",     { 0xE52DE004, 0xE3A00005, 0xE49DF004 }, 0, 0, 0, 5 },
    // push {r4,r5}; r4=1; r5=2; strd r4,r5,[sp,#-8]!; r4=r5=0; ldrd r4,r5,[sp],#8; r0=r4+r5; pop {r4,r5}
    { "strd [sp,#-8]! / ldrd [sp],#8", { 0xE92D0030, 0xE3A04001, 0xE3A05002, 0xE16D40F8, 0xE3A04000, 0xE3A05000, 0xE0CD40D8, 0xE0840005, 0xE8BD0030, BX_LR }, 0, 0, 0, 3 },
    // dmb sy
    { "dmb sy",                       { 0xF57FF05F, BX_LR }, 5, 0, 0, 5 },
    // mrs r1, apsr; cmp r0, r0 (Z=1); msr apsr_nzcvq, r1 (restore); moveq r0, #1; movne r0, #2 ->
    // with r0 = 0 before: cmp sets Z, msr restores the earlier flags; earlier flags unknown, so
    // test only mrs+msr round trip: mov r0,#0; cmp r0,#0; mrs r1,apsr; cmp r0,#1; msr apsr,r1; moveq r0,#7
    { "mrs/msr apsr round trip",      { 0xE3A00000, 0xE3500000, 0xE10F1000, 0xE3500001, 0xE128F001, 0x03A00007, BX_LR }, 0, 0, 0, 7 },
};

// Blocks with branches (TranslateA32Block): offsets are recomputed for the T32 layout
struct BlockCase {
    const char* name;
    uint32_t a32[10];
    int n;                    // words used
    int a;
    int expect;
};

static const BlockCase kBlocks[] = {
    // r1 = 0; loop: r1 += r0; subs r0, #1; bne loop; mov r0, r1; bx lr   -> sum 1..a
    { "loop: sum 1..10 (bne back)",
      { 0xE3A01000, 0xE0811000, 0xE2500001, 0x1AFFFFFC, 0xE1A00001, BX_LR }, 6, 10, 55 },
    // cmp r0, #5; bgt skip; mov r0, #0; skip: bx lr
    { "bgt forward (9 > 5 keeps 9)", { 0xE3500005, 0xCA000000, 0xE3A00000, BX_LR }, 4, 9, 9 },
    { "bgt forward (2 > 5 gives 0)", { 0xE3500005, 0xCA000000, 0xE3A00000, BX_LR }, 4, 2, 0 },
    // b skip; mov r0, #0; skip: bx lr
    { "b forward (skips the mov)", { 0xEA000000, 0xE3A00000, BX_LR }, 3, 7, 7 },
    // mov r12, lr; bl sub; bx r12; sub: add r0, r0, #100; bx lr
    { "bl to a subroutine and back", { 0xE1A0C00E, 0xEB000000, 0xE12FFF1C, 0xE2800064, BX_LR }, 5, 1, 101 },
};

int main()
{
    int pass = 0, fail = 0;
    unsigned char* code = (unsigned char*)VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE,
                                                       PAGE_EXECUTE_READWRITE);
    if (!code) {
        printf("VirtualAlloc failed (%lu)\n", GetLastError());
        return 2;
    }
    for (const Case& c : kCases) {
        Assembler masm;
        bool ok = true;
        for (int i = 0; i < 12 && c.a32[i]; i++) {
            if (!TranslateA32(c.a32[i], masm)) {
                ok = false;
                break;
            }
        }
        if (c.mustFail) {
            printf("%-36s %s\n", c.name, ok ? "FAIL (translated, should refuse)" : "ok (refused)");
            ok ? fail++ : pass++;
            continue;
        }
        if (!ok) {
            printf("%-36s FAIL (not translated)\n", c.name);
            fail++;
            continue;
        }
        if (masm.size() % 4) {
            printf("%-36s FAIL (size %u not a multiple of 4)\n", c.name, unsigned(masm.size()));
            fail++;
            continue;
        }
        memcpy(code, masm.code.data(), masm.size());
        FlushInstructionCache(GetCurrentProcess(), code, masm.size());
        int mem[8] = { 0, 0x5A5A, 0, 0, 0, 0, 0, 0 };
        Fn fn = (Fn)((uintptr_t)code | 1);
        int r = fn(c.a, c.b, c.c, mem + 2);   // mem[1] is at [r3, #-4]
        bool good = r == c.expect;
        printf("%-36s %s  (got 0x%08X, want 0x%08X, %u bytes)\n", c.name, good ? "ok" : "FAIL",
               unsigned(r), unsigned(c.expect), unsigned(masm.size()));
        good ? pass++ : fail++;
    }
    for (const BlockCase& b : kBlocks) {
        Assembler masm;
        if (!TranslateA32Block(b.a32, size_t(b.n), masm)) {
            printf("%-36s FAIL (block not translated)\n", b.name);
            fail++;
            continue;
        }
        memcpy(code, masm.code.data(), masm.size());
        FlushInstructionCache(GetCurrentProcess(), code, masm.size());
        Fn fn = (Fn)((uintptr_t)code | 1);
        int r = fn(b.a, 0, 0, nullptr);
        bool good = r == b.expect;
        printf("%-36s %s  (got %d, want %d, %u bytes)\n", b.name, good ? "ok" : "FAIL", r, b.expect,
               unsigned(masm.size()));
        good ? pass++ : fail++;
    }
    // ---- Slot mode (as the patched backend lays code out): each A32 word in an 8-byte slot
    // (word + A32 NOP), branches computed for that layout, then every slot translated in place.
    auto runSlots = [&](const char* name, const uint32_t* words, int n, const uint32_t* data, int ndata,
                        int a, int b, int c, int expect) {
        uint32_t buf[64];
        int nw = 0;
        for (int i = 0; i < n; i++) {
            uint32_t w = words[i];
            if (A32IsBranch(w)) {
                int32_t target = i + 2 + (int32_t(w << 8) >> 8);          // word index, unpadded
                int32_t imm = (target * 8 - (i * 8 + 8)) / 4;             // padded layout
                w = (w & 0xFF000000) | (uint32_t(imm) & 0x00FFFFFF);
            }
            buf[nw++] = w;
            buf[nw++] = kA32Nop;
        }
        for (int i = 0; i < ndata; i++) {
            buf[nw++] = data[i];
        }
        Assembler masm;
        for (int i = 0; i < n; i++) {
            if (!TranslateA32Slot(buf[i * 2], i * 8, masm)) {
                printf("%-36s FAIL (slot %d, 0x%08X not translated)\n", name, i, buf[i * 2]);
                fail++;
                return;
            }
        }
        if (masm.size() != size_t(n) * 8) {
            printf("%-36s FAIL (size %u, want %d)\n", name, unsigned(masm.size()), n * 8);
            fail++;
            return;
        }
        memcpy(code, masm.code.data(), masm.size());
        memcpy(code + n * 8, buf + n * 2, size_t(ndata) * 4);
        FlushInstructionCache(GetCurrentProcess(), code, size_t(n) * 8 + size_t(ndata) * 4);
        int mem[8] = { 0, 0x5A5A, 0, 0, 0, 0, 0, 0 };
        Fn fn = (Fn)((uintptr_t)code | 1);
        int r = fn(a, b, c, mem + 2);
        bool good = r == expect;
        printf("slots: %-29s %s  (got 0x%08X, want 0x%08X)\n", name, good ? "ok" : "FAIL",
               unsigned(r), unsigned(expect));
        good ? pass++ : fail++;
    };
    for (const Case& c : kCases) {
        if (c.mustFail) continue;
        int n = 0;
        while (n < 12 && c.a32[n]) n++;
        runSlots(c.name, c.a32, n, nullptr, 0, c.a, c.b, c.c, c.expect);
    }
    for (const BlockCase& b : kBlocks) {
        runSlots(b.name, b.a32, b.n, nullptr, 0, b.a, 0, 0, b.expect);
    }
    {
        // ldr r0, [pc, #8]; bx lr; data: 0xC0FFEE  (at=0: pc+8 = 8, +8 = 16 = the data word)
        static const uint32_t w[] = { 0xE59F0008, BX_LR };
        static const uint32_t d[] = { 0x00C0FFEE };
        runSlots("ldr r0, [pc, #8] (literal pool)", w, 2, d, 1, 0, 0, 0, 0x00C0FFEE);
        // add r0, pc, #8 gives the address of slot 2; ldr r0, [r0]; bx lr; data word at 24
        static const uint32_t w2[] = { 0xE28F0010, 0xE5900000, BX_LR };
        static const uint32_t d2[] = { 0x0000BEEF };
        runSlots("add r0, pc, #16; ldr r0, [r0]", w2, 3, d2, 1, 0, 0, 0, 0xBEEF);
    }
    printf("%d passed, %d failed\n", pass, fail);
    return fail ? 1 : 0;
}
