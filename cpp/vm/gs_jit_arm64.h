#pragma once

#include "gs_regir.h"
#include <cstdint>
#include <cstring>
#include <cerrno>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <stdexcept>
#include <sstream>
#include <memory>

#if defined(__unix__) || defined(__APPLE__)
#include <sys/mman.h>
#include <unistd.h>
#define GS_JIT_HAVE_MMAP 1
#endif

namespace gsjit_arm64 {

using std::string;
using std::vector;
using std::unordered_map;
using std::unordered_set;

class JitBuffer {
public:
    ~JitBuffer() {
#ifdef GS_JIT_HAVE_MMAP
        if (mem_) munmap(mem_, cap_);
#endif
    }
    bool alloc(size_t bytes) {
#ifdef GS_JIT_HAVE_MMAP
        size_t pageSz = (size_t)sysconf(_SC_PAGESIZE);
        cap_ = ((bytes + pageSz - 1) / pageSz) * pageSz;
        if (cap_ == 0) cap_ = pageSz;
#if defined(__APPLE__)
        mem_ = mmap(nullptr, cap_, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_JIT, -1, 0);
#else
        mem_ = mmap(nullptr, cap_, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
#endif
        if (mem_ == MAP_FAILED) { mem_ = nullptr; lastError_ = string("mmap failed: ") + strerror(errno); return false; }
        return true;
#else
        (void)bytes;
        lastError_ = "no mmap on this platform (GS_JIT_HAVE_MMAP unset)";
        return false;
#endif
    }
    void append32(uint32_t word) {
        size_t off = words_.size() * 4;
        words_.push_back(word);
        (void)off;
    }
    void patch32(size_t wordIndex, uint32_t word) { words_[wordIndex] = word; }
    uint32_t wordAt(size_t wordIndex) const { return words_[wordIndex]; }
    size_t wordCount() const { return words_.size(); }
    const string& lastError() const { return lastError_; }

    using CompiledFn = int64_t(*)(int64_t*);
    CompiledFn finalize() {
#ifdef GS_JIT_HAVE_MMAP
        if (!mem_ || words_.size() * 4 > cap_) { lastError_ = "buffer too small or alloc() never succeeded"; return nullptr; }
        std::memcpy(mem_, words_.data(), words_.size() * 4);
        if (mprotect(mem_, cap_, PROT_READ | PROT_EXEC) != 0) {
            lastError_ = string("mprotect(PROT_READ|PROT_EXEC) failed: ") + strerror(errno)
                       + " (on Android/Termux this can mean the SELinux domain denies execmem for"
                       + " anonymous mmap — see this class's doc comment)";
            return nullptr;
        }
#if defined(__aarch64__)
        __builtin___clear_cache((char*)mem_, (char*)mem_ + words_.size() * 4);
#endif
        finalized_ = true;
        return reinterpret_cast<CompiledFn>(mem_);
#else
        return nullptr;
#endif
    }
    bool ok() const {
#ifdef GS_JIT_HAVE_MMAP
        return mem_ != nullptr;
#else
        return false;
#endif
    }

private:
    void* mem_ = nullptr;
    size_t cap_ = 0;
    bool finalized_ = false;
    vector<uint32_t> words_;
    string lastError_;
};

enum class Cond : uint8_t {
    EQ = 0x0, NE = 0x1, CS = 0x2, CC = 0x3, MI = 0x4, PL = 0x5, VS = 0x6, VC = 0x7,
    HI = 0x8, LS = 0x9, GE = 0xA, LT = 0xB, GT = 0xC, LE = 0xD, AL = 0xE, NV = 0xF
};
inline uint8_t invertCond(Cond c) { return (uint8_t)c ^ 1; }

class Asm {
public:
    explicit Asm(JitBuffer& buf) : buf_(buf) {}

    void ldrImm(int rt, int rn, uint16_t byteOffset) {
        uint32_t imm12 = byteOffset / 8;
        buf_.append32(0xF9400000u | (imm12 << 10) | ((uint32_t)rn << 5) | (uint32_t)rt);
    }
    void ldrwImm(int rt, int rn, uint16_t byteOffset) {
        uint32_t imm12 = byteOffset / 4;
        buf_.append32(0xB9400000u | (imm12 << 10) | ((uint32_t)rn << 5) | (uint32_t)rt);
    }
    void ldrbImm(int rt, int rn, uint16_t byteOffset) {
        buf_.append32(0x39400000u | ((uint32_t)byteOffset << 10) | ((uint32_t)rn << 5) | (uint32_t)rt);
    }
    void strImm(int rt, int rn, uint16_t byteOffset) {
        uint32_t imm12 = byteOffset / 8;
        buf_.append32(0xF9000000u | (imm12 << 10) | ((uint32_t)rn << 5) | (uint32_t)rt);
    }
    void movz(int rd, uint16_t imm16, int shift ) {
        buf_.append32(0xD2800000u | ((uint32_t)shift << 21) | ((uint32_t)imm16 << 5) | (uint32_t)rd);
    }
    void movk(int rd, uint16_t imm16, int shift ) {
        buf_.append32(0xF2800000u | ((uint32_t)shift << 21) | ((uint32_t)imm16 << 5) | (uint32_t)rd);
    }
    void movImm64(int rd, int64_t value) {
        uint64_t v = (uint64_t)value;
        uint16_t chunks[4] = {
            (uint16_t)(v & 0xFFFF), (uint16_t)((v >> 16) & 0xFFFF),
            (uint16_t)((v >> 32) & 0xFFFF), (uint16_t)((v >> 48) & 0xFFFF)
        };
        bool anyEmitted = false;
        for (int i = 0; i < 4; ++i) {
            if (chunks[i] == 0) continue;
            if (!anyEmitted) { movz(rd, chunks[i], i); anyEmitted = true; }
            else             { movk(rd, chunks[i], i); }
        }
        if (!anyEmitted) movz(rd, 0, 0);
    }
    void movReg(int rd, int rm) {
        buf_.append32(0xAA0003E0u | ((uint32_t)rm << 16) | (uint32_t)rd);
    }
    void addReg(int rd, int rn, int rm) {
        buf_.append32(0x8B000000u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rd);
    }
    void subReg(int rd, int rn, int rm) {
        buf_.append32(0xCB000000u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rd);
    }
    void mulReg(int rd, int rn, int rm) {
        buf_.append32(0x9B000000u | ((uint32_t)rm << 16) | (31u << 10) | ((uint32_t)rn << 5) | (uint32_t)rd);
    }
    void andReg(int rd, int rn, int rm) {
        buf_.append32(0x8A000000u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rd);
    }
    void orrReg(int rd, int rn, int rm) {
        buf_.append32(0xAA000000u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rd);
    }
    void eorReg(int rd, int rn, int rm) {
        buf_.append32(0xCA000000u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rd);
    }
    void lslReg(int rd, int rn, int rm) {
        buf_.append32(0x9AC02000u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rd);
    }
    void asrReg(int rd, int rn, int rm) {
        buf_.append32(0x9AC02800u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rd);
    }
    void lsrReg(int rd, int rn, int rm) {
        buf_.append32(0x9AC02400u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rd);
    }
    void addImm(int rd, int rn, uint16_t imm12) {
        buf_.append32(0x91000000u | ((uint32_t)imm12 << 10) | ((uint32_t)rn << 5) | (uint32_t)rd);
    }
    void subImm(int rd, int rn, uint16_t imm12) {
        buf_.append32(0xD1000000u | ((uint32_t)imm12 << 10) | ((uint32_t)rn << 5) | (uint32_t)rd);
    }
    void cmpReg(int rn, int rm) {
        buf_.append32(0xEB000000u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | 31u);
    }
    void cset(int rd, Cond cond) {
        uint32_t ic = invertCond(cond);
        buf_.append32(0x9A9F07E0u | (ic << 12) | (uint32_t)rd);
    }
    void ret() { buf_.append32(0xD65F03C0u); }
    void blr(int rn) {
        buf_.append32(0xD63F0000u | ((uint32_t)rn << 5));
    }
    void sxtw(int rd, int rn) {
        buf_.append32(0x93407C00u | ((uint32_t)rn << 5) | (uint32_t)rd);
    }

    size_t bUncond() { size_t idx = buf_.wordCount(); buf_.append32(0x14000000u); return idx; }
    size_t bCond(Cond cond) { size_t idx = buf_.wordCount(); buf_.append32(0x54000000u | (uint32_t)cond); return idx; }
    size_t cbz(int rt) { size_t idx = buf_.wordCount(); buf_.append32(0xB4000000u | (uint32_t)rt); return idx; }
    size_t cbnz(int rt) { size_t idx = buf_.wordCount(); buf_.append32(0xB5000000u | (uint32_t)rt); return idx; }

    void patchBranch(size_t at, size_t target, bool isCb, bool isCond) {
        int64_t deltaWords = (int64_t)target - (int64_t)at;
        uint32_t existing = buf_.wordAt(at);
        if (isCb) {
            uint32_t imm19 = (uint32_t)(deltaWords & 0x7FFFF);
            uint32_t opBits = existing & 0xFF000000u;
            uint32_t rt = existing & 0x1Fu;
            buf_.patch32(at, opBits | (imm19 << 5) | rt);
        } else if (isCond) {
            uint32_t imm19 = (uint32_t)(deltaWords & 0x7FFFF);
            uint32_t cond = existing & 0xFu;
            buf_.patch32(at, 0x54000000u | (imm19 << 5) | cond);
        } else {
            uint32_t imm26 = (uint32_t)(deltaWords & 0x3FFFFFF);
            buf_.patch32(at, 0x14000000u | imm26);
        }
    }

private:
    JitBuffer& buf_;
};

inline string disassembleOne(uint32_t w, size_t wordIdx) {
    std::ostringstream out;
    auto reg = [](uint32_t r) { return r == 31 ? string("xzr") : ("x" + std::to_string(r)); };
    if ((w & 0xFFC00000u) == 0xF9400000u) {
        uint32_t imm12 = (w >> 10) & 0xFFF, rn = (w >> 5) & 0x1F, rt = w & 0x1F;
        out << "ldr " << reg(rt) << ", [" << reg(rn) << ", #" << (imm12 * 8) << "]";
    } else if ((w & 0xFFC00000u) == 0xF9000000u) {
        uint32_t imm12 = (w >> 10) & 0xFFF, rn = (w >> 5) & 0x1F, rt = w & 0x1F;
        out << "str " << reg(rt) << ", [" << reg(rn) << ", #" << (imm12 * 8) << "]";
    } else if ((w & 0xFF800000u) == 0xD2800000u) {
        uint32_t shift = (w >> 21) & 0x3, imm16 = (w >> 5) & 0xFFFF, rd = w & 0x1F;
        out << "movz " << reg(rd) << ", #" << imm16 << (shift ? (", lsl #" + std::to_string(shift * 16)) : "");
    } else if ((w & 0xFF800000u) == 0xF2800000u) {
        uint32_t shift = (w >> 21) & 0x3, imm16 = (w >> 5) & 0xFFFF, rd = w & 0x1F;
        out << "movk " << reg(rd) << ", #" << imm16 << (shift ? (", lsl #" + std::to_string(shift * 16)) : "");
    } else if ((w & 0xFFE0FFE0u) == 0xAA0003E0u) {
        uint32_t rm = (w >> 16) & 0x1F, rd = w & 0x1F;
        out << "mov " << reg(rd) << ", " << reg(rm);
    } else if ((w & 0xFFE0FC00u) == 0x8B000000u) {
        uint32_t rm = (w >> 16) & 0x1F, rn = (w >> 5) & 0x1F, rd = w & 0x1F;
        out << "add " << reg(rd) << ", " << reg(rn) << ", " << reg(rm);
    } else if ((w & 0xFFE0FC00u) == 0xCB000000u) {
        uint32_t rm = (w >> 16) & 0x1F, rn = (w >> 5) & 0x1F, rd = w & 0x1F;
        out << "sub " << reg(rd) << ", " << reg(rn) << ", " << reg(rm);
    } else if ((w & 0xFFE08000u) == 0x9B000000u && ((w >> 10) & 0x1F) == 31) {
        uint32_t rm = (w >> 16) & 0x1F, rn = (w >> 5) & 0x1F, rd = w & 0x1F;
        out << "mul " << reg(rd) << ", " << reg(rn) << ", " << reg(rm);
    } else if ((w & 0xFFE0FC00u) == 0x8A000000u) {
        uint32_t rm = (w >> 16) & 0x1F, rn = (w >> 5) & 0x1F, rd = w & 0x1F;
        out << "and " << reg(rd) << ", " << reg(rn) << ", " << reg(rm);
    } else if ((w & 0xFFE0FC00u) == 0xAA000000u) {
        uint32_t rm = (w >> 16) & 0x1F, rn = (w >> 5) & 0x1F, rd = w & 0x1F;
        out << "orr " << reg(rd) << ", " << reg(rn) << ", " << reg(rm);
    } else if ((w & 0xFFE0FC00u) == 0xCA000000u) {
        uint32_t rm = (w >> 16) & 0x1F, rn = (w >> 5) & 0x1F, rd = w & 0x1F;
        out << "eor " << reg(rd) << ", " << reg(rn) << ", " << reg(rm);
    } else if ((w & 0xFFE0FC00u) == 0x9AC02000u) {
        uint32_t rm = (w >> 16) & 0x1F, rn = (w >> 5) & 0x1F, rd = w & 0x1F;
        out << "lsl " << reg(rd) << ", " << reg(rn) << ", " << reg(rm);
    } else if ((w & 0xFFE0FC00u) == 0x9AC02800u) {
        uint32_t rm = (w >> 16) & 0x1F, rn = (w >> 5) & 0x1F, rd = w & 0x1F;
        out << "asr " << reg(rd) << ", " << reg(rn) << ", " << reg(rm);
    } else if ((w & 0xFFC00000u) == 0x91000000u) {
        uint32_t imm12 = (w >> 10) & 0xFFF, rn = (w >> 5) & 0x1F, rd = w & 0x1F;
        out << "add " << reg(rd) << ", " << reg(rn) << ", #" << imm12;
    } else if ((w & 0xFFC00000u) == 0xD1000000u) {
        uint32_t imm12 = (w >> 10) & 0xFFF, rn = (w >> 5) & 0x1F, rd = w & 0x1F;
        out << "sub " << reg(rd) << ", " << reg(rn) << ", #" << imm12;
    } else if ((w & 0xFFE0001Fu) == 0xEB00001Fu) {
        uint32_t rm = (w >> 16) & 0x1F, rn = (w >> 5) & 0x1F;
        out << "cmp " << reg(rn) << ", " << reg(rm);
    } else if ((w & 0xFFFF0FE0u) == 0x9A9F07E0u) {
        uint32_t cond = (w >> 12) & 0xF, rd = w & 0x1F;
        static const char* names[16] = {"ne","eq","cc","cs","pl","mi","vc","vs","ls","hi","lt","ge","le","gt","nv","al"};
        out << "cset " << reg(rd) << ", " << names[cond];
    } else if (w == 0xD65F03C0u) {
        out << "ret";
    } else if ((w & 0xFFFFFC1Fu) == 0xD63F0000u) {
        uint32_t rn = (w >> 5) & 0x1F;
        out << "blr " << reg(rn);
    } else if ((w & 0xFFFFFC00u) == 0x93407C00u) {
        uint32_t rn = (w >> 5) & 0x1F, rd = w & 0x1F;
        out << "sxtw " << reg(rd) << ", w" << rn;
    } else if ((w & 0xFC000000u) == 0x14000000u) {
        int32_t imm26 = (int32_t)(w & 0x3FFFFFF);
        if (imm26 & 0x2000000) imm26 |= 0xFC000000;
        out << "b " << (int64_t)((int64_t)wordIdx + imm26);
    } else if ((w & 0xFF000000u) == 0x54000000u) {
        int32_t imm19 = (int32_t)((w >> 5) & 0x7FFFF);
        if (imm19 & 0x40000) imm19 |= 0xFFF80000;
        uint32_t cond = w & 0xF;
        static const char* names[16] = {"eq","ne","cs","cc","mi","pl","vs","vc","hi","ls","ge","lt","gt","le","al","nv"};
        out << "b." << names[cond] << " " << (int64_t)((int64_t)wordIdx + imm19);
    } else if ((w & 0xFF000000u) == 0xB4000000u) {
        int32_t imm19 = (int32_t)((w >> 5) & 0x7FFFF);
        if (imm19 & 0x40000) imm19 |= 0xFFF80000;
        out << "cbz " << reg(w & 0x1F) << ", " << (int64_t)((int64_t)wordIdx + imm19);
    } else if ((w & 0xFF000000u) == 0xB5000000u) {
        int32_t imm19 = (int32_t)((w >> 5) & 0x7FFFF);
        if (imm19 & 0x40000) imm19 |= 0xFFF80000;
        out << "cbnz " << reg(w & 0x1F) << ", " << (int64_t)((int64_t)wordIdx + imm19);
    } else {
        out << "??? 0x" << std::hex << w;
    }
    return out.str();
}

struct JitCallContext {
    const ConstantPool* constPool = nullptr;
    void* dictContainsKeyTrampoline = nullptr;
    int64_t dictObjTableOffset = 0;
    int64_t gsdictEntriesOffset = 0;
    int64_t gsdictCapacityOffset = 0;
    int64_t dictEntrySize = 0;
    int64_t dictEntryHashOffset = 0;
    int64_t dictEntryKeyOffset = 0;
    int64_t dictEntryStateOffset = 0;
    int64_t valueTypeOffset = 0;
    int64_t valuePayloadOffset = 0;
    int32_t gsdictOccupiedTag = 0;
    int32_t gsdictTombstoneTag = 0;
    int32_t valueIntTypeTag = 0;
};

struct CompiledLoop {
    JitBuffer::CompiledFn fn = nullptr;
    unordered_set<uint16_t> touchedRegs;
    unordered_set<uint16_t> liveInRegs;
    int32_t exitPc = -1;
    JitBuffer buffer;

    bool needsDictCall = false;
    uint16_t callReceiverReg = 0xFFFF;
    uint16_t selfSlotIdx = 0;
    uint16_t interpSlotIdx = 0;
    uint16_t lrSlotIdx = 0;
    uint16_t baseSaveSlotIdx = 0;
};

class LoopJitCompiler {
public:
    static std::unique_ptr<CompiledLoop> tryCompile(const RFuncBC& fn, size_t loopStart, size_t loopEnd,
                                                      const JitCallContext& ctx = JitCallContext{}) {
        if (loopEnd < loopStart || loopEnd >= fn.code.size()) return nullptr;

        int32_t exit = -1;
        unordered_set<uint16_t> touched;
        unordered_set<uint16_t> liveIn;
        unordered_set<uint16_t> definitelyWritten;
        auto markRead = [&](uint16_t reg) {
            touched.insert(reg);
            if (!definitelyWritten.count(reg)) liveIn.insert(reg);
        };
        auto markWritten = [&](uint16_t reg) {
            touched.insert(reg);
            definitelyWritten.insert(reg);
        };
        bool sawDictCall = false;
        uint16_t dictReceiverReg = 0xFFFF;
        for (size_t pc = loopStart; pc <= loopEnd; ++pc) {
            const RInstr& in = fn.code[pc];
            switch (in.op) {
                case ROp::Nop: case ROp::DebugBreak:
                    break;
                case ROp::LdcInt: case ROp::LdcIntS: case ROp::LdcLong:
                    markWritten(in.rd);
                    break;
                case ROp::Mov:
                    markRead(in.rs1); markWritten(in.rd);
                    break;
                case ROp::Add: case ROp::Sub: case ROp::Mul:
                case ROp::BitAnd: case ROp::BitOr: case ROp::Xor:
                case ROp::CEq: case ROp::CNe: case ROp::CLt: case ROp::CLe: case ROp::CGt: case ROp::CGe:
                    markRead(in.rs1); markRead(in.rs2); markWritten(in.rd);
                    break;
                case ROp::Shl: case ROp::Shr:
                    markRead(in.rs1); markRead(in.rs2); markWritten(in.rd);
                    break;
                case ROp::Inc: case ROp::Dec:
                    markRead(in.rs1); markWritten(in.rd);
                    break;
                case ROp::AddImm: case ROp::SubImm: case ROp::MulImm:
                    markRead(in.rs1); markWritten(in.rd);
                    break;
                case ROp::Not:
                    markRead(in.rs1); markWritten(in.rd);
                    break;
                case ROp::Cast:
                    if (in.label != "I") return nullptr;
                    markRead(in.rs1); markWritten(in.rd);
                    break;
                case ROp::CallVirtual: {
                    if (!ctx.constPool || !ctx.dictContainsKeyTrampoline) return nullptr;
                    if (sawDictCall) return nullptr;
                    if (in.callArgs.size() != 2) return nullptr;
                    if ((size_t)in.cpIndex >= ctx.constPool->size()) return nullptr;
                    const string& methodName = ctx.constPool->at(in.cpIndex).strVal;
                    if (methodName != "containsKey") return nullptr;
                    uint16_t receiver = in.callArgs[0];
                    uint16_t keyArg = in.callArgs[1];
                    if (dictReceiverReg != 0xFFFF && dictReceiverReg != receiver) return nullptr;
                    dictReceiverReg = receiver;
                    sawDictCall = true;
                    markRead(keyArg);
                    break;
                }
                case ROp::MovResult: {
                    if (pc == loopStart || fn.code[pc - 1].op != ROp::CallVirtual) return nullptr;
                    markWritten(in.rd);
                    break;
                }
                case ROp::Jmp: {
                    size_t target = (size_t)in.jumpTarget;
                    if (pc == loopEnd && target == loopStart) break;
                    if (target >= loopStart && target <= loopEnd) break;
                    return nullptr;
                }
                case ROp::BrTrue: case ROp::BrFalse: {
                    markRead(in.rs1);
                    size_t target = (size_t)in.jumpTarget;
                    if (target >= loopStart && target <= loopEnd) break;
                    if (exit != -1 && (int32_t)target != exit) return nullptr;
                    exit = (int32_t)target;
                    break;
                }
                default:
                    return nullptr;
            }
        }
        if (exit == -1) return nullptr;

        if (sawDictCall && definitelyWritten.count(dictReceiverReg)) return nullptr;

        auto result = std::make_unique<CompiledLoop>();
        if (sawDictCall) {
            result->needsDictCall = true;
            result->callReceiverReg = dictReceiverReg;
            result->selfSlotIdx = fn.maxRegisters;
            result->interpSlotIdx = fn.maxRegisters + 1;
            result->lrSlotIdx = fn.maxRegisters + 2;
            result->baseSaveSlotIdx = fn.maxRegisters + 3;
        }
        if (!result->buffer.alloc(4096)) return result;
        Asm a(result->buffer);

        unordered_map<size_t, size_t> pcToWord;
        struct PendingBranch { size_t word; size_t targetPc; bool isCb; bool isCond; bool isExit; };
        vector<PendingBranch> pending;
        size_t exitWord = SIZE_MAX;

        const int T1 = 9, T2 = 10;
        const int ITERCOUNT = 11;
        const int BASE = sawDictCall ? 19 : 12;
        auto ldrSlot = [&](int rt, uint16_t slot) { a.ldrImm(rt, BASE, (uint16_t)(slot * 8)); };
        auto strSlot = [&](int rt, uint16_t slot) { a.strImm(rt, BASE, (uint16_t)(slot * 8)); };
        a.movz(ITERCOUNT, 0, 0);
        if (sawDictCall) {
            a.strImm(19, 0, (uint16_t)(result->baseSaveSlotIdx * 8));
        }
        a.movReg(BASE, 0);

        for (size_t pc = loopStart; pc <= loopEnd; ++pc) {
            const RInstr& in = fn.code[pc];
            pcToWord[pc] = result->buffer.wordCount();
            switch (in.op) {
                case ROp::Nop: case ROp::DebugBreak:
                    break;
                case ROp::LdcInt: case ROp::LdcIntS:
                    a.movImm64(T1, (int32_t)in.immInt); strSlot(T1, in.rd);
                    break;
                case ROp::LdcLong:
                    a.movImm64(T1, in.immInt); strSlot(T1, in.rd);
                    break;
                case ROp::Mov:
                    ldrSlot(T1, in.rs1); strSlot(T1, in.rd);
                    break;
                case ROp::Add:
                    ldrSlot(T1, in.rs1); ldrSlot(T2, in.rs2); a.addReg(T1, T1, T2); strSlot(T1, in.rd);
                    break;
                case ROp::Sub:
                    ldrSlot(T1, in.rs1); ldrSlot(T2, in.rs2); a.subReg(T1, T1, T2); strSlot(T1, in.rd);
                    break;
                case ROp::Mul:
                    ldrSlot(T1, in.rs1); ldrSlot(T2, in.rs2); a.mulReg(T1, T1, T2); strSlot(T1, in.rd);
                    break;
                case ROp::BitAnd:
                    ldrSlot(T1, in.rs1); ldrSlot(T2, in.rs2); a.andReg(T1, T1, T2); strSlot(T1, in.rd);
                    break;
                case ROp::BitOr:
                    ldrSlot(T1, in.rs1); ldrSlot(T2, in.rs2); a.orrReg(T1, T1, T2); strSlot(T1, in.rd);
                    break;
                case ROp::Xor:
                    ldrSlot(T1, in.rs1); ldrSlot(T2, in.rs2); a.eorReg(T1, T1, T2); strSlot(T1, in.rd);
                    break;
                case ROp::Shl:
                    ldrSlot(T1, in.rs1); ldrSlot(T2, in.rs2); a.lslReg(T1, T1, T2); strSlot(T1, in.rd);
                    break;
                case ROp::Shr:
                    ldrSlot(T1, in.rs1); ldrSlot(T2, in.rs2); a.asrReg(T1, T1, T2); strSlot(T1, in.rd);
                    break;
                case ROp::Inc:
                    ldrSlot(T1, in.rs1); a.addImm(T1, T1, 1); strSlot(T1, in.rd);
                    break;
                case ROp::Dec:
                    ldrSlot(T1, in.rs1); a.subImm(T1, T1, 1); strSlot(T1, in.rd);
                    break;
                case ROp::AddImm:
                    ldrSlot(T1, in.rs1); a.movImm64(T2, in.immInt); a.addReg(T1, T1, T2); strSlot(T1, in.rd);
                    break;
                case ROp::SubImm:
                    ldrSlot(T1, in.rs1); a.movImm64(T2, in.immInt); a.subReg(T1, T1, T2); strSlot(T1, in.rd);
                    break;
                case ROp::MulImm: {
                    if (in.immInt == 0) {
                        a.movz(T1, 0, 0); strSlot(T1, in.rd);
                    } else if (in.immInt == 1) {
                        ldrSlot(T1, in.rs1); strSlot(T1, in.rd);
                    } else if (in.immInt > 0 && (in.immInt & (in.immInt - 1)) == 0) {
                        int shiftAmt = __builtin_ctzll((unsigned long long)in.immInt);
                        ldrSlot(T1, in.rs1); a.movz(T2, (uint16_t)shiftAmt, 0); a.lslReg(T1, T1, T2); strSlot(T1, in.rd);
                    } else {
                        ldrSlot(T1, in.rs1); a.movImm64(T2, in.immInt); a.mulReg(T1, T1, T2); strSlot(T1, in.rd);
                    }
                    break;
                }
                case ROp::Cast:
                    ldrSlot(T1, in.rs1); a.sxtw(T1, T1); strSlot(T1, in.rd);
                    break;
                case ROp::CallVirtual: {
                    bool fitsImm12 =
                        ctx.dictObjTableOffset >= 0 && ctx.dictObjTableOffset <= 4095 &&
                        ctx.gsdictEntriesOffset >= 0 && ctx.gsdictEntriesOffset <= 4095 &&
                        ctx.gsdictCapacityOffset >= 0 && ctx.gsdictCapacityOffset <= 4095 &&
                        ctx.dictEntryHashOffset >= 0 && ctx.dictEntryHashOffset <= 4095 &&
                        ctx.dictEntryKeyOffset >= 0 && ctx.dictEntryKeyOffset <= 4095 &&
                        ctx.dictEntryStateOffset >= 0 && ctx.dictEntryStateOffset <= 4095 &&
                        ctx.valueTypeOffset >= 0 && ctx.valueTypeOffset <= 4095 &&
                        ctx.valuePayloadOffset >= 0 && ctx.valuePayloadOffset <= 4095 &&
                        ctx.dictEntrySize > 0;
                    if (fitsImm12) {
                        ldrSlot(1, result->selfSlotIdx);
                        ldrSlot(2, in.callArgs[1]);
                        a.addImm(9, 1, (uint16_t)ctx.dictObjTableOffset);
                        a.addImm(10, 9, (uint16_t)ctx.gsdictEntriesOffset);
                        a.ldrImm(15, 10, 0);
                        a.addImm(10, 9, (uint16_t)ctx.gsdictCapacityOffset);
                        a.ldrwImm(13, 10, 0);
                        size_t brEmptyTable = a.cbz(13);
                        a.subImm(13, 13, 1);

                        a.movz(9, 0xFFFF, 0); a.movk(9, 0xFFFF, 1);
                        a.andReg(2, 2, 9);

                        a.movReg(14, 2);
                        a.movz(10, 33, 0);
                        a.lsrReg(17, 14, 10); a.eorReg(14, 14, 17);
                        a.movImm64(9, (int64_t)0xff51afd7ed558ccdULL); a.mulReg(14, 14, 9);
                        a.lsrReg(17, 14, 10); a.eorReg(14, 14, 17);
                        a.movImm64(9, (int64_t)0xc4ceb9fe1a85ec53ULL); a.mulReg(14, 14, 9);
                        a.lsrReg(17, 14, 10); a.eorReg(14, 14, 17);

                        a.andReg(16, 14, 13);
                        a.movz(12, 0, 0);

                        size_t loopStart = result->buffer.wordCount();
                        a.cmpReg(12, 13);
                        size_t brBoundExceeded = a.bCond(Cond::HI);

                        a.movImm64(9, ctx.dictEntrySize);
                        a.mulReg(17, 16, 9);
                        a.addReg(17, 15, 17);

                        a.addImm(9, 17, (uint16_t)ctx.dictEntryStateOffset);
                        a.ldrbImm(9, 9, 0);
                        a.movz(10, (uint16_t)ctx.gsdictOccupiedTag, 0);
                        a.cmpReg(9, 10);
                        size_t brNotOccupied = a.bCond(Cond::NE);

                        a.addImm(10, 17, (uint16_t)ctx.dictEntryHashOffset);
                        a.ldrImm(10, 10, 0);
                        a.cmpReg(10, 14);
                        size_t brHashMismatch = a.bCond(Cond::NE);

                        a.addImm(10, 17, (uint16_t)ctx.dictEntryKeyOffset);
                        a.addImm(9, 10, (uint16_t)ctx.valueTypeOffset);
                        a.ldrbImm(9, 9, 0);
                        a.movz(17, (uint16_t)ctx.valueIntTypeTag, 0);
                        a.cmpReg(9, 17);
                        size_t brNotIntKey = a.bCond(Cond::NE);

                        a.addImm(9, 10, (uint16_t)ctx.valuePayloadOffset);
                        a.ldrwImm(9, 9, 0);
                        a.cmpReg(9, 2);
                        size_t brFound = a.bCond(Cond::EQ);

                        size_t brAdvance1 = a.bUncond();

                        size_t notOccupiedLabel = result->buffer.wordCount();
                        size_t brNotFoundEmpty = a.cbz(9);
                        size_t brAdvance2 = a.bUncond();

                        size_t advanceLabel = result->buffer.wordCount();
                        a.addImm(16, 16, 1);
                        a.andReg(16, 16, 13);
                        a.addImm(12, 12, 1);
                        size_t brLoopBack = a.bUncond();

                        size_t foundLabel = result->buffer.wordCount();
                        a.movz(0, 1, 0);
                        size_t brToDone1 = a.bUncond();

                        size_t notFoundFastLabel = result->buffer.wordCount();
                        a.movz(0, 0, 0);
                        size_t brToDone2 = a.bUncond();

                        size_t fallbackLabel = result->buffer.wordCount();
                        ldrSlot(0, result->interpSlotIdx);
                        a.movImm64(T1, (int64_t)(intptr_t)ctx.dictContainsKeyTrampoline);
                        strSlot(30, result->lrSlotIdx);
                        a.blr(T1);
                        ldrSlot(30, result->lrSlotIdx);

                        size_t doneLabel = result->buffer.wordCount();

                        a.patchBranch(brEmptyTable, notFoundFastLabel, true, false);
                        a.patchBranch(brBoundExceeded, fallbackLabel, false, true);
                        a.patchBranch(brNotOccupied, notOccupiedLabel, false, true);
                        a.patchBranch(brHashMismatch, advanceLabel, false, true);
                        a.patchBranch(brNotIntKey, fallbackLabel, false, true);
                        a.patchBranch(brFound, foundLabel, false, true);
                        a.patchBranch(brAdvance1, advanceLabel, false, false);
                        a.patchBranch(brNotFoundEmpty, notFoundFastLabel, true, false);
                        a.patchBranch(brAdvance2, advanceLabel, false, false);
                        a.patchBranch(brLoopBack, loopStart, false, false);
                        a.patchBranch(brToDone1, doneLabel, false, false);
                        a.patchBranch(brToDone2, doneLabel, false, false);
                        break;
                    }
                    ldrSlot(0, result->interpSlotIdx);
                    ldrSlot(1, result->selfSlotIdx);
                    ldrSlot(2, in.callArgs[1]);
                    a.movImm64(T1, (int64_t)(intptr_t)ctx.dictContainsKeyTrampoline);
                    strSlot(30, result->lrSlotIdx);
                    a.blr(T1);
                    ldrSlot(30, result->lrSlotIdx);
                    break;
                }
                case ROp::MovResult:
                    strSlot(0, in.rd);
                    break;
                case ROp::Not:
                    ldrSlot(T1, in.rs1); a.movz(T2, 0, 0); a.cmpReg(T1, T2); a.cset(T1, Cond::EQ); strSlot(T1, in.rd);
                    break;
                case ROp::CEq: case ROp::CNe: case ROp::CLt: case ROp::CLe: case ROp::CGt: case ROp::CGe: {
                    ldrSlot(T1, in.rs1); ldrSlot(T2, in.rs2); a.cmpReg(T1, T2);
                    Cond c = in.op == ROp::CEq ? Cond::EQ : in.op == ROp::CNe ? Cond::NE
                            : in.op == ROp::CLt ? Cond::LT : in.op == ROp::CLe ? Cond::LE
                            : in.op == ROp::CGt ? Cond::GT : Cond::GE;
                    a.cset(T1, c); strSlot(T1, in.rd);
                    break;
                }
                case ROp::Jmp: {
                    a.addImm(ITERCOUNT, ITERCOUNT, 1);
                    size_t w = a.bUncond();
                    pending.push_back({w, (size_t)in.jumpTarget, false, false, false});
                    break;
                }
                case ROp::BrTrue: case ROp::BrFalse: {
                    ldrSlot(T1, in.rs1);
                    size_t w = in.op == ROp::BrTrue ? a.cbnz(T1) : a.cbz(T1);
                    size_t target = (size_t)in.jumpTarget;
                    bool isExit = (int32_t)target == exit;
                    pending.push_back({w, target, true, false, isExit});
                    break;
                }
                default:
                    return nullptr;
            }
        }
        exitWord = result->buffer.wordCount();
        if (sawDictCall) {
            ldrSlot(T1, result->baseSaveSlotIdx);
            a.movReg(19, T1);
        }
        a.movReg(0, ITERCOUNT);
        a.ret();

        for (auto& p : pending) {
            size_t targetWord = p.isExit ? exitWord : pcToWord.count(p.targetPc) ? pcToWord[p.targetPc] : exitWord;
            a.patchBranch(p.word, targetWord, p.isCb, p.isCond);
        }

        result->fn = result->buffer.finalize();
        if (!result->fn) return result;
        result->touchedRegs = move(touched);
        result->liveInRegs = move(liveIn);
        result->exitPc = exit;
        return result;
    }
};

}

