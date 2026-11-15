/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

/* retrofox: translate one A32 (ARM-mode) instruction word into Thumb-2, for the JIT port
 * (notes/jit-thumb2-plan.md, "M1 design: keep 4-byte units").
 *
 * SpiderMonkey's ARM backend builds A32 words. Translating each word as it is written keeps the
 * backend's code generation as it is; only the encoding changes. Every result is a whole number
 * of 4-byte units:
 *   - unconditional: the 32-bit T32 instruction (4 bytes)
 *   - conditional:   IT<cond> T ; NOP16 (one unit), then the instruction (8 bytes in all); the
 *                    NOP is the first, harmless slot of an ITT block
 *   - BX Rm:         BX Rm ; NOP16 (the NOP never runs)
 * Returns false (and emits nothing) for what isn't translated yet; the caller can then stop
 * compiling with Baseline for that script instead of running wrong code.
 *
 * Covered so far: data processing with an immediate or an immediate-shifted register (not RSC,
 * not register-shifted registers, not Rd/Rn = PC), MOVW/MOVT, MUL/MLA (no S), LDR/STR/LDRB/STRB
 * with an immediate offset (no writeback), BX. Branches, pools and the rest come next. */

#ifndef rfx_A32ToT32_h
#define rfx_A32ToT32_h

#include "Thumb2Assembler.h"

namespace rfx {
namespace thumb2 {

// Size in bytes of the T32 code TranslateA32 emits for this word (0 if not translated): the
// backend's offsets and patching need it before emitting.
static inline bool A32IsConditional(uint32_t a32) { return (a32 >> 28) != 0xE; }

static inline bool TranslateA32(uint32_t a32, Assembler& out)
{
    const uint32_t cond = a32 >> 28;
    if (cond == 0xF) {
        // DSB/DMB/ISB: A32 0xF57FF04x/5x/6x; T32 0xF3BF8F4x/5x/6x (same low byte)
        if ((a32 & 0xFFFFFFC0) == 0xF57FF040 && ((a32 >> 4) & 0xF) >= 4 && ((a32 >> 4) & 0xF) <= 6) {
            out.Emit32(0xF3BF, uint16_t(0x8F00 | (a32 & 0xFF)));
            return true;
        }
        return false;                  // other unconditional-space instructions: not yet
    }
    const size_t start = out.size();

    // Emits the condition prefix unit (IT + NOP16) when needed
    auto prefix = [&]() {
        if (cond != 0xE) {
            out.it(Cond(cond), "T");   // ITT: the NOP and the instruction
            out.nop16();
        }
    };
    auto undo = [&]() {
        while (out.size() > start) {
            out.code.pop_back();
        }
    };

    // ---- BX Rm: cond 0001 0010 1111 1111 1111 0001 Rm ----
    if ((a32 & 0x0FFFFFF0) == 0x012FFF10) {
        Reg rm = Reg(a32 & 0xF);
        prefix();
        out.bx(rm);
        out.nop16();
        return true;
    }

    // ---- BKPT #imm16 (unconditional): T32 BKPT #imm8 + NOP16 ----
    if ((a32 & 0x0FF000F0) == 0x01200070) {
        if (cond != 0xE) {
            return false;
        }
        out.bkpt(uint8_t(((a32 >> 4) & 0xFF0) | (a32 & 0xF)));
        out.nop16();
        return true;
    }

    // ---- MRS Rd, APSR / MSR APSR_nzcvq, Rn ----
    if ((a32 & 0x0FFF0FFF) == 0x010F0000) {
        Reg rd = Reg((a32 >> 12) & 0xF);
        prefix();
        out.Emit32(0xF3EF, uint16_t(0x8000 | rd << 8));
        return true;
    }
    if ((a32 & 0x0FFFFFF0) == 0x0128F000) {
        Reg rn = Reg(a32 & 0xF);
        prefix();
        out.Emit32(uint16_t(0xF380 | rn), 0x8800);
        return true;
    }

    // ---- CLZ Rd, Rm: cond 0001 0110 1111 Rd 1111 0001 Rm ----
    if ((a32 & 0x0FFF0FF0) == 0x016F0F10) {
        prefix();
        out.clz(Reg((a32 >> 12) & 0xF), Reg(a32 & 0xF));
        return true;
    }

    // ---- SXTB/SXTH/UXTB/UXTH Rd, Rm (no rotation): cond 0110 1op 1111 Rd 00 00 0111 Rm ----
    if ((a32 & 0x0F8F0FF0) == 0x068F0070 && ((a32 >> 20) & 0x7) >= 2) {
        Reg rd = Reg((a32 >> 12) & 0xF), rm = Reg(a32 & 0xF);
        uint32_t op = (a32 >> 20) & 0x7;   // 2 SXTB, 3 SXTH, 6 UXTB, 7 UXTH
        if (op != 2 && op != 3 && op != 6 && op != 7) {
            return false;
        }
        prefix();
        if (op == 2) out.sxtb(rd, rm);
        else if (op == 3) out.sxth(rd, rm);
        else if (op == 6) out.uxtb(rd, rm);
        else out.uxth(rd, rm);
        return true;
    }

    // ---- SDIV/UDIV Rd, Rn, Rm: cond 0111 0001/0011 Rd 1111 Rm 0001 Rn ----
    if ((a32 & 0x0FD0F0F0) == 0x0710F010) {
        Reg rd = Reg((a32 >> 16) & 0xF), rm = Reg((a32 >> 8) & 0xF), rn = Reg(a32 & 0xF);
        prefix();
        if (a32 & 0x00200000) out.udiv(rd, rn, rm); else out.sdiv(rd, rn, rm);
        return true;
    }

    // ---- SMULL/UMULL RdLo, RdHi, Rn, Rm (no S): cond 0000 1U00 RdHi RdLo Rm 1001 Rn ----
    if ((a32 & 0x0FB000F0) == 0x00800090 || (a32 & 0x0FB000F0) == 0x00C00090) {
        if (a32 & 0x00100000) {
            return false;
        }
        Reg hi = Reg((a32 >> 16) & 0xF), lo = Reg((a32 >> 12) & 0xF);
        Reg rm = Reg((a32 >> 8) & 0xF), rn = Reg(a32 & 0xF);
        prefix();
        if (a32 & 0x00400000) out.smull(lo, hi, rn, rm); else out.umull(lo, hi, rn, rm);
        return true;
    }

    // ---- MLS Rd, Rn, Rm, Ra: cond 0000 0110 Rd Ra Rm 1001 Rn ----
    if ((a32 & 0x0FF000F0) == 0x00600090) {
        Reg rd = Reg((a32 >> 16) & 0xF), ra = Reg((a32 >> 12) & 0xF);
        Reg rm = Reg((a32 >> 8) & 0xF), rn = Reg(a32 & 0xF);
        prefix();
        out.mls(rd, rn, rm, ra);
        return true;
    }

    // ---- LDREX Rt, [Rn] / STREX Rd, Rt, [Rn] (word) ----
    if ((a32 & 0x0FF00FFF) == 0x01900F9F) {
        prefix();
        out.ldrex(Reg((a32 >> 12) & 0xF), Reg((a32 >> 16) & 0xF));
        return true;
    }
    if ((a32 & 0x0FF00FF0) == 0x01800F90) {
        prefix();
        out.strex(Reg((a32 >> 12) & 0xF), Reg(a32 & 0xF), Reg((a32 >> 16) & 0xF));
        return true;
    }

    // ---- MOV Rd, Rm, <shift> Rs (register-shifted, MOV/MOVS only): T32 LSL/LSR/ASR/ROR.W ----
    if ((a32 & 0x0FE00090) == 0x01A00010) {  // bit 25 (I) must be clear
        Reg rd = Reg((a32 >> 12) & 0xF), rs = Reg((a32 >> 8) & 0xF), rm = Reg(a32 & 0xF);
        if (rd == pc || rs == pc || rm == pc || rd == sp || rm == sp || rs == sp) {
            return false;
        }
        prefix();
        out.ShiftReg(ShiftType((a32 >> 5) & 3), rd, rm, rs, ((a32 >> 20) & 1) ? SetFlags : LeaveCC);
        return true;
    }

    // ---- Extra loads/stores: LDRH/STRH/LDRSB/LDRSH/LDRD/STRD ----
    // cond 000 P U I W L Rn Rt imm4H 1 S H 1 imm4L (I=1) or Rm (I=0); SH != 00
    if ((a32 & 0x0E000090) == 0x00000090 && ((a32 >> 5) & 3) != 0) {
        const bool p = (a32 >> 24) & 1, u = (a32 >> 23) & 1, i = (a32 >> 22) & 1;
        const bool w = (a32 >> 21) & 1, l = (a32 >> 20) & 1;
        const uint32_t sh = (a32 >> 5) & 3;
        Reg rn = Reg((a32 >> 16) & 0xF), rt = Reg((a32 >> 12) & 0xF);
        if ((!p && w) || rn == pc || rt == pc) {
            return false;              // the unprivileged (T) forms aren't used by the JIT
        }
        const IndexMode mode = !p ? PostIndex : (w ? PreIndex : Offset);
        if (!l && sh != 1) {           // LDRD (L=0, SH=10) / STRD (L=0, SH=11)
            if ((rt & 1) || rt == lr) {
                return false;
            }
            if (!i) {
                // Register offset (T32 has none): ADD ip, rn, +-rm; LDRD/STRD rt, rt2, [ip]. One
                // 8-byte slot, so unconditional only; ip is the backend's scratch register.
                Reg rm = Reg(a32 & 0xF);
                if (cond != 0xE || mode != Offset || rt == ip || rt + 1 == ip || rm == pc || rm == sp) {
                    return false;
                }
                if (u) {
                    out.DataReg(OpADD, ip, rn, rm);
                } else {
                    out.DataReg(OpSUB, ip, rn, rm);
                }
                if (!out.MemDual(sh == 2, rt, Reg(rt + 1), ip, 0, Offset)) {
                    undo();
                    return false;
                }
                return true;
            }
            int32_t off = int32_t(((a32 >> 4) & 0xF0) | (a32 & 0xF));
            if (!u) off = -off;
            if (off & 3) {
                return false;
            }
            prefix();
            if (!out.MemDual(sh == 2, rt, Reg(rt + 1), rn, off, mode)) {
                undo();
                return false;
            }
            return true;
        }
        Assembler::MemOp op = l ? (sh == 1 ? Assembler::LDRH_ : sh == 2 ? Assembler::LDRSB_ : Assembler::LDRSH_)
                                : Assembler::STRH_;
        if (i) {
            int32_t off = int32_t(((a32 >> 4) & 0xF0) | (a32 & 0xF));
            if (!u) off = -off;
            prefix();
            if (!out.Mem(op, rt, rn, off, mode)) {
                undo();
                return false;
            }
        } else {
            if (!u || mode != Offset) {
                return false;
            }
            prefix();
            out.MemReg(op, rt, rn, Reg(a32 & 0xF), 0);
        }
        return true;
    }

    // ---- LDM/STM (IA, DB), no S bit ----
    if ((a32 & 0x0E400000) == 0x08000000) {
        const bool p = (a32 >> 24) & 1, u = (a32 >> 23) & 1, w = (a32 >> 21) & 1, l = (a32 >> 20) & 1;
        Reg rn = Reg((a32 >> 16) & 0xF);
        uint16_t list = uint16_t(a32 & 0xFFFF);
        if (rn == pc || p == u || !list) {
            return false;              // only IA (P=0,U=1) and DB (P=1,U=0)
        }
        Reg single;
        if (Assembler::SingleReg(list, &single)) {
            // T32 LDM/STM need two or more registers: one register is an LDR/STR
            prefix();
            bool ok;
            if (u) {   // IA: [rn], post-increment if writeback
                ok = l ? out.Mem(Assembler::LDR_, single, rn, w ? 4 : 0, w ? PostIndex : Offset)
                       : out.Mem(Assembler::STR_, single, rn, w ? 4 : 0, w ? PostIndex : Offset);
            } else {   // DB: [rn, #-4], pre-decrement if writeback
                ok = l ? out.Mem(Assembler::LDR_, single, rn, -4, w ? PreIndex : Offset)
                       : out.Mem(Assembler::STR_, single, rn, -4, w ? PreIndex : Offset);
            }
            if (!ok) {
                undo();
                return false;
            }
            return true;
        }
        if (list & (1 << sp)) {
            return false;
        }
        if (!l && (list & (1 << pc))) {
            return false;
        }
        if (l && (list & (1 << pc)) && (list & (1 << lr))) {
            return false;
        }
        if (w && (list & (1 << rn))) {
            return false;
        }
        prefix();
        if (u) {
            if (l) out.ldmia(rn, list, w); else out.stmia(rn, list, w);
        } else {
            if (l) out.ldmdb(rn, list, w); else out.stmdb(rn, list, w);
        }
        return true;
    }

    // ---- MOVW / MOVT: cond 0011 0x00 imm4 Rd imm12 ----
    if ((a32 & 0x0FB00000) == 0x03000000 || (a32 & 0x0FB00000) == 0x03400000) {
        Reg rd = Reg((a32 >> 12) & 0xF);
        if (rd == pc) {
            return false;
        }
        uint32_t imm16 = ((a32 >> 4) & 0xF000) | (a32 & 0xFFF);
        prefix();
        if (a32 & 0x00400000) {
            out.movt(rd, imm16);
        } else {
            out.movw(rd, imm16);
        }
        return true;
    }

    // ---- MUL / MLA: cond 0000 00AS Rd Rn Rs 1001 Rm ----
    if ((a32 & 0x0FC000F0) == 0x00000090) {
        if (a32 & 0x00100000) {
            return false;              // MULS/MLAS: flags from a multiply, not yet
        }
        Reg rd = Reg((a32 >> 16) & 0xF), ra = Reg((a32 >> 12) & 0xF);
        Reg rs = Reg((a32 >> 8) & 0xF), rm = Reg(a32 & 0xF);
        if (rd == pc || rs == pc || rm == pc) {
            return false;
        }
        prefix();
        if (a32 & 0x00200000) {
            out.mla(rd, rm, rs, ra);
        } else {
            out.mul(rd, rm, rs);
        }
        return true;
    }

    // ---- Data processing: cond 00 I opcode S Rn Rd operand2 ----
    if ((a32 & 0x0C000000) == 0x00000000) {
        const bool imm = (a32 >> 25) & 1;
        const uint32_t opcode = (a32 >> 21) & 0xF;
        const SetCC sc = ((a32 >> 20) & 1) ? SetFlags : LeaveCC;
        Reg rn = Reg((a32 >> 16) & 0xF), rd = Reg((a32 >> 12) & 0xF);
        if (!imm && (a32 & 0x10)) {
            return false;              // register-shifted register: needs a second instruction
        }
        // Compares only set flags (S=1 in A32); with S=0 these encodings are other instructions
        const bool compare = opcode >= 8 && opcode <= 11;
        if (compare && sc != SetFlags) {
            return false;
        }
        const bool noRn = opcode == 13 || opcode == 15;          // MOV, MVN
        if ((!compare && rd == pc) || (!noRn && rn == pc)) {
            return false;
        }
        DPOp op;
        Reg trd = rd, trn = rn;
        switch (opcode) {
          case 0: op = OpAND; break;
          case 1: op = OpEOR; break;
          case 2: op = OpSUB; break;
          case 3: op = OpRSB; break;
          case 4: op = OpADD; break;
          case 5: op = OpADC; break;
          case 6: op = OpSBC; break;
          case 7: return false;                                  // RSC: no T32 instruction
          case 8: op = OpAND; trd = pc; break;                   // TST
          case 9: op = OpEOR; trd = pc; break;                   // TEQ
          case 10: op = OpSUB; trd = pc; break;                  // CMP
          case 11: op = OpADD; trd = pc; break;                  // CMN
          case 12: op = OpORR; break;
          case 13: op = OpORR; trn = pc; break;                  // MOV
          case 14: op = OpBIC; break;
          default: op = OpORN; trn = pc; break;                  // MVN
        }
        // SP: T32 allows it in ADD/SUB (immediate, or register with LSL #0-3) and in a plain
        // MOV Rd, SP / MOV SP, Rm (no shift, no flags); other ops can't use it
        const bool usesSp = trd == sp || trn == sp || (!imm && Reg(a32 & 0xF) == sp);
        if (usesSp) {
            const bool addSub = op == OpADD || op == OpSUB;
            const uint32_t shiftBits = (a32 >> 4) & 0xFF;               // imm5:type:0
            const bool lslSmall = ((shiftBits >> 1) & 3) == 0 && (shiftBits >> 3) <= 3;
            const bool plainMov = opcode == 13 && !imm && shiftBits == 0 && sc == LeaveCC &&
                                  !(trd == sp && Reg(a32 & 0xF) == sp);
            bool ok = plainMov ||
                      (addSub && !compare && (imm || (Reg(a32 & 0xF) != sp && lslSmall)));
            if (!ok) {
                return false;
            }
        }
        prefix();
        if (imm) {
            uint32_t rot = ((a32 >> 8) & 0xF) * 2, imm8 = a32 & 0xFF;
            uint32_t value = rot ? ((imm8 >> rot) | (imm8 << (32 - rot))) : imm8;
            if (!out.DataImm(op, trd, trn, value, sc)) {
                undo();
                return false;
            }
        } else {
            Reg rm = Reg(a32 & 0xF);
            if (rm == pc || (rm == sp && opcode != 13)) {
                undo();
                return false;
            }
            ShiftType st = ShiftType((a32 >> 5) & 3);
            uint32_t amount = (a32 >> 7) & 0x1F;
            if (st == ROR && amount == 0) {
                undo();
                return false;          // RRX: not yet
            }
            out.DataReg(op, trd, trn, rm, st, amount, sc);
        }
        return true;
    }

    // ---- LDR/STR/LDRB/STRB register offset: cond 011 1 1 B 0 L Rn Rt imm5 00 0 Rm (LSL 0-3) ----
    if ((a32 & 0x0FA00070) == 0x07800000) {
        const bool b = (a32 >> 22) & 1, l = (a32 >> 20) & 1;
        Reg rn = Reg((a32 >> 16) & 0xF), rt = Reg((a32 >> 12) & 0xF), rm = Reg(a32 & 0xF);
        uint32_t shift = (a32 >> 7) & 0x1F;
        if (shift > 3 || rn == pc || rt == pc || rm == pc || rm == sp) {
            return false;
        }
        Assembler::MemOp op = l ? (b ? Assembler::LDRB_ : Assembler::LDR_)
                                : (b ? Assembler::STRB_ : Assembler::STR_);
        prefix();
        out.MemReg(op, rt, rn, rm, shift);
        return true;
    }

    // ---- LDR/STR/LDRB/STRB immediate: cond 010 P U B W L Rn Rt imm12 ----
    if ((a32 & 0x0E000000) == 0x04000000) {
        const bool p = (a32 >> 24) & 1, u = (a32 >> 23) & 1, b = (a32 >> 22) & 1;
        const bool w = (a32 >> 21) & 1, l = (a32 >> 20) & 1;
        if (!p && w) {
            return false;              // LDRT/STRT: not used by the JIT
        }
        Reg rn = Reg((a32 >> 16) & 0xF), rt = Reg((a32 >> 12) & 0xF);
        if (rn == pc || (rt == pc && (b || !l))) {   // LDR PC (a return, a jump) interworks
            return false;              // literal loads are handled per slot
        }
        int32_t offset = int32_t(a32 & 0xFFF);
        if (!u) {
            offset = -offset;
        }
        IndexMode mode = !p ? PostIndex : (w ? PreIndex : Offset);
        Assembler::MemOp op = l ? (b ? Assembler::LDRB_ : Assembler::LDR_)
                                : (b ? Assembler::STRB_ : Assembler::STR_);
        prefix();
        if (!out.Mem(op, rt, rn, offset, mode)) {
            undo();
            // T32 only has imm8 for negative offsets and for pre/post-indexing: do the address
            // arithmetic with ADDW/SUBW (imm12), then the access at offset 0. 4 + 4 bytes, so
            // unconditional only.
            if (cond != 0xE || offset == 0) {
                return false;
            }
            const uint32_t mag = uint32_t(offset < 0 ? -offset : offset);
            auto addr = [&](Reg d) { if (offset < 0) out.subw(d, rn, mag); else out.addw(d, rn, mag); };
            if (mode == Offset) {
                if (!l && rt == ip) {
                    return false;            // the store's value would be clobbered
                }
                addr(ip);
                if (!out.Mem(op, rt, ip, 0, Offset)) { undo(); return false; }
                return true;
            }
            if (rt == rn) {
                return false;
            }
            if (mode == PreIndex) {          // rn += off; access [rn]
                if (offset < 0) out.subw(rn, rn, mag); else out.addw(rn, rn, mag);
                if (!out.Mem(op, rt, rn, 0, Offset)) { undo(); return false; }
                return true;
            }
            if (!out.Mem(op, rt, rn, 0, Offset)) { undo(); return false; }   // access, then rn += off
            if (offset < 0) out.subw(rn, rn, mag); else out.addw(rn, rn, mag);
            return true;
        }
        return true;
    }

    return false;
}

// ---- One 8-byte slot of finished code (notes/jit-thumb2-plan.md, "8-byte slots") ----
// The backend writes each A32 instruction followed by an A32 NOP; when the code is finished,
// TranslateA32Slot turns the word at |at| (a code offset) into exactly 8 bytes of T32 in |out|.
// Positions don't move, so PC-relative things are recomputed from the slot's own offset: A32
// reads PC as at+8, T32 as Align(at+4, 4) = at+4 (or at+8 for the instruction after an IT unit).
// Returns false for words it can't translate; the caller reports them.

static const uint32_t kA32Nop = 0xE320F000;

// B or BL (cond 101 L imm24)
static inline bool A32IsBranch(uint32_t a32) { return (a32 & 0x0E000000) == 0x0A000000 && (a32 >> 28) != 0xF; }

// Pads a 4-byte translation to the slot's 8 bytes
static inline void PadSlot(Assembler& out, size_t start)
{
    while (out.size() - start < 8) {
        out.nop();                     // NOP.W
    }
}

static inline bool TranslateA32Slot(uint32_t a32, int32_t at, Assembler& out)
{
    const size_t start = out.size();
    const uint32_t cond = a32 >> 28;
    const bool conditional = cond != 0xE;

    if (a32 == kA32Nop) {
        out.nop();
        out.nop();
        return true;
    }

    // B / BL: A32 target = at + 8 + imm24*4
    if (A32IsBranch(a32)) {
        int32_t target = at + 8 + ((int32_t(a32 << 8) >> 8) * 4);
        if (conditional) {
            out.it(Cond(cond), "T");
            out.nop16();
        }
        const bool link = (a32 & 0x01000000) != 0;
        if (link && !conditional) {
            out.nop();   // BL last in the slot: it returns to the next slot, as in A32
        }
        int32_t here = at + int32_t(out.size() - start);
        uint32_t enc = link ? Assembler::EncodeBL(target - (here + 4))
                            : Assembler::EncodeB(target - (here + 4));
        out.Emit32(uint16_t(enc >> 16), uint16_t(enc));
        PadSlot(out, start);
        return true;
    }

    // BX Rm / BLX Rm: set the Thumb bit first (JIT code addresses are even), then branch.
    // ORR.W (4) + NOP16 (2) + BX/BLX (2): a call returns to the next slot, as in A32, so
    // return offsets recorded at slot boundaries (IC entries, safepoints) match lr - 1.
    // MOV PC, Rm (an A32 return or jump) is a BX in T32
    if ((a32 & 0x0FFFFFF0) == 0x01A0F000) {
        a32 = (a32 & 0xF000000F) | 0x012FFF10;
    }
    if ((a32 & 0x0FFFFFD0) == 0x012FFF10) {
        if (conditional) {
            return false;
        }
        Reg rm = Reg(a32 & 0xF);
        if (rm == pc || rm == sp) {
            return false;
        }
        out.DataImm(OpORR, rm, rm, 1);
        out.nop16();
        if (a32 & 0x20) {
            out.blx(rm);
        } else {
            out.bx(rm);
        }
        return true;
    }

    // LDR Rt, [PC, #+-imm12] (literal): target = at + 8 +- imm12; T32 literal base = at + 4
    if ((a32 & 0x0F7F0000) == 0x051F0000) {
        if (conditional) {
            return false;
        }
        int32_t imm = int32_t(a32 & 0xFFF);
        int32_t target = at + 8 + ((a32 & 0x00800000) ? imm : -imm);
        int32_t off = target - (at + 4);
        if (off < -4095 || off > 4095) {
            return false;
        }
        out.ldr_literal(Reg((a32 >> 12) & 0xF), off);
        PadSlot(out, start);
        return true;
    }

    // MOV Rd, PC: the A32 value at + 8 (the next slot); T32 ADR base is Align(at+4, 4) = at + 4
    if ((a32 & 0x0FFF0FFF) == 0x01A0000F) {
        if (conditional) {
            return false;
        }
        out.addw(Reg((a32 >> 12) & 0xF), pc, 4);
        PadSlot(out, start);
        return true;
    }

    // ADD/SUB Rd, PC, #imm (an address in the code): value = at + 8 +- imm
    if ((a32 & 0x0FFF0000) == 0x028F0000 || (a32 & 0x0FFF0000) == 0x024F0000) {   // ADD/SUB Rd, PC, #imm
        if (conditional || (a32 & 0x00100000)) {
            return false;
        }
        uint32_t rot = ((a32 >> 8) & 0xF) * 2, imm8 = a32 & 0xFF;
        int32_t imm = int32_t(rot ? ((imm8 >> rot) | (imm8 << (32 - rot))) : imm8);
        bool add = ((a32 >> 21) & 0xF) == 4;
        int32_t value = at + 8 + (add ? imm : -imm);
        int32_t diff = value - (at + 4);           // ADR base: Align(at+4, 4)
        Reg rd = Reg((a32 >> 12) & 0xF);
        if (diff >= 0 && diff <= 4095) {
            out.addw(rd, pc, uint32_t(diff));
        } else if (diff < 0 && diff >= -4095) {
            out.subw(rd, pc, uint32_t(-diff));
        } else {
            return false;
        }
        PadSlot(out, start);
        return true;
    }

    // VFP (coprocessor 10/11): the encodings are the same in T32, as two halfwords. Loads and
    // stores relative to PC are re-based (word offsets, T32 base Align(at+4,4)).
    if (((a32 >> 25) & 7) >= 6 && ((a32 >> 9) & 7) == 5) {
        uint32_t w = a32;
        if ((a32 & 0x0F000000) == 0x0D000000 && ((a32 >> 16) & 0xF) == 0xF) {   // VLDR/VSTR [pc]
            if (conditional) {
                return false;
            }
            int32_t imm = int32_t(a32 & 0xFF) * 4;
            int32_t target = at + 8 + ((a32 & 0x00800000) ? imm : -imm);
            int32_t off = target - (at + 4);
            if ((off & 3) || off < -1020 || off > 1020) {
                return false;
            }
            w = (a32 & ~0x008000FFu) | (off >= 0 ? 0x00800000u : 0u) | uint32_t((off >= 0 ? off : -off) / 4);
        }
        if (conditional) {
            out.it(Cond(cond), "T");
            out.nop16();
        }
        out.EmitA32VFP(w);
        PadSlot(out, start);
        return true;
    }

    if (!TranslateA32(a32, out)) {
        return false;
    }
    PadSlot(out, start);
    return out.size() - start == 8;
}

// ---- Blocks with branches ----
// An A32 branch (cond 101 L imm24) targets i + 2 + imm24 (PC+8, in words). In T32 the target
// moves, because conditional instructions take two units: the block is laid out first, then
// emitted, with B/BL as B.W/BL (T4, +-16 MB, offset from the branch + 4) and conditional ones
// behind the same IT+NOP16 unit as other instructions.

// Bytes TranslateA32 emits for |a32| (0 if it can't), or the branch size
static inline size_t A32ToT32Size(uint32_t a32)
{
    if (A32IsBranch(a32)) {
        return A32IsConditional(a32) ? 8 : 4;
    }
    Assembler scratch;
    return TranslateA32(a32, scratch) ? scratch.size() : 0;
}

// Translates |n| A32 words whose branches all target words inside the block (or its end).
static inline bool TranslateA32Block(const uint32_t* a32, size_t n, Assembler& out)
{
    Vec<int32_t> pos;                  // T32 offset of each A32 word, then of the block's end
    int32_t at = int32_t(out.size());
    for (size_t i = 0; i < n; i++) {
        size_t size = A32ToT32Size(a32[i]);
        if (!size) {
            return false;
        }
        pos.push_back(at);
        at += int32_t(size);
    }
    pos.push_back(at);
    for (size_t i = 0; i < n; i++) {
        uint32_t w = a32[i];
        if (!A32IsBranch(w)) {
            if (!TranslateA32(w, out)) {
                return false;
            }
            continue;
        }
        int32_t imm24 = int32_t(w << 8) >> 8;               // sign-extend
        int64_t target = int64_t(i) + 2 + imm24;
        if (target < 0 || target > int64_t(n)) {
            return false;                                      // leaves the block: not here
        }
        if (A32IsConditional(w)) {
            out.it(Cond(w >> 28), "T");
            out.nop16();
        }
        int32_t here = int32_t(out.size());
        int32_t off = pos[size_t(target)] - (here + 4);
        uint32_t enc = (w & 0x01000000) ? Assembler::EncodeBL(off) : Assembler::EncodeB(off);
        out.Emit32(uint16_t(enc >> 16), uint16_t(enc));
    }
    return true;
}

} // namespace thumb2
} // namespace rfx

#endif
