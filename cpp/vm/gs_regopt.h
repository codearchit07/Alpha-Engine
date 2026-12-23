#pragma once
#include "gs_regir.h"
#include <unordered_set>

class RegOpt {
public:
    static void optimizeFunction(RFuncBC& fn, int level) {
        if (level <= 0) return;
        int maxRounds = (level >= 3) ? 6 : 1;
        for (int round = 0; round < maxRounds; ++round) {
            bool c = passC_foldConstants(fn);
            bool a = passA_fuseImmediate(fn);
            bool b = false, d = false, e = false;
            if (level >= 2) {
                b = passB_elimDeadMov(fn);
                d = passD_copyPropagate(fn);
                e = passE_elimDeadStore(fn);
            }
            if (!a && !b && !c && !d && !e) break;
        }
    }

private:
    static unordered_set<size_t> collectProtectedPCs(const RFuncBC& fn) {
        unordered_set<size_t> prot;
        for (auto& ins : fn.code) {
            if (ins.jumpTarget >= 0) prot.insert((size_t)ins.jumpTarget);
            for (auto& sc : ins.switchTable) {
                if (sc.second.empty()) continue;
                try { prot.insert((size_t)stoul(sc.second)); } catch (...) {}
            }
        }
        for (auto& e : fn.exceptionTable) {
            prot.insert(e.startPC);
            prot.insert(e.endPC);
            prot.insert(e.handlerPC);
        }
        return prot;
    }

    static bool touchesReg(const RInstr& ins, uint16_t r) {
        if (ins.rd == r || ins.rs1 == r || ins.rs2 == r) return true;
        for (auto a : ins.callArgs) if (a == r) return true;
        return false;
    }

    static bool rdIsRealDestination(ROp op) {
        switch (op) {
            case ROp::LdcInt: case ROp::LdcIntS: case ROp::LdcLong: case ROp::LdcFloat:
            case ROp::LdcDouble: case ROp::LdcBool: case ROp::LdcChar: case ROp::LdcByte:
            case ROp::LdcShort: case ROp::LdStr: case ROp::LdNull:
            case ROp::Move: case ROp::Mov:
            case ROp::LdLoc: case ROp::LdLocA:
            case ROp::NewObj: case ROp::NewArr: case ROp::LdElem: case ROp::LdLen: case ROp::LdElemA:
            case ROp::InitObj: case ROp::LdObj:
            case ROp::Add: case ROp::Sub: case ROp::Mul: case ROp::Div: case ROp::Mod: case ROp::Neg:
            case ROp::CEq: case ROp::CGt: case ROp::CLt: case ROp::CGe: case ROp::CLe: case ROp::CNe:
            case ROp::And: case ROp::Or: case ROp::Xor: case ROp::Not:
            case ROp::Shl: case ROp::Shr: case ROp::UShr: case ROp::Rol: case ROp::Ror:
            case ROp::BitNot: case ROp::BitAnd: case ROp::BitOr:
            case ROp::Inc: case ROp::Dec:
            case ROp::ClassCast: case ROp::IsInst: case ROp::Box: case ROp::Unbox: case ROp::Clone:
            case ROp::Cast: case ROp::Sizeof: case ROp::Default: case ROp::IsNull:
            case ROp::MovException:
            case ROp::MovResult:
            case ROp::LdFld: case ROp::LdFldA: case ROp::LdSFld:
            case ROp::LdToken: case ROp::LdFtn: case ROp::NewDelegate:
            case ROp::In:
            case ROp::AddImm: case ROp::SubImm: case ROp::MulImm:
            case ROp::Await:
                return true;
            default:
                return false;
        }
    }

    static size_t usesElsewhere(const RFuncBC& fn, uint16_t R, size_t skipIdx) {
        size_t uses = 0;
        for (size_t k = 0; k < fn.code.size(); ++k) {
            if (k == skipIdx) continue;
            if (touchesReg(fn.code[k], R)) ++uses;
        }
        return uses;
    }

    static bool passA_fuseImmediate(RFuncBC& fn) {
        auto prot = collectProtectedPCs(fn);
        auto& code = fn.code;
        vector<bool> toDelete(code.size(), false);
        bool changed = false;
        for (size_t i = 0; i + 1 < code.size(); ++i) {
            if (toDelete[i]) continue;
            RInstr& prod = code[i];
            if (prod.op != ROp::LdcInt) continue;
            if (prot.count(i) || prot.count(i + 1)) continue;
            uint16_t R = prod.rd;
            RInstr& cons = code[i + 1];
            ROp newOp; uint16_t other;
            bool matched = false;
            if ((cons.op == ROp::Add || cons.op == ROp::Mul) && cons.rs2 == R && cons.rs1 != R) {
                newOp = (cons.op == ROp::Add) ? ROp::AddImm : ROp::MulImm; other = cons.rs1; matched = true;
            } else if ((cons.op == ROp::Add || cons.op == ROp::Mul) && cons.rs1 == R && cons.rs2 != R) {
                newOp = (cons.op == ROp::Add) ? ROp::AddImm : ROp::MulImm; other = cons.rs2; matched = true;
            } else if (cons.op == ROp::Sub && cons.rs2 == R && cons.rs1 != R) {
                newOp = ROp::SubImm; other = cons.rs1; matched = true;
            }
            if (!matched) continue;
            if (usesElsewhere(fn, R, i) != 1) continue;
            cons.op = newOp;
            cons.rs1 = other;
            cons.rs2 = 0;
            cons.immInt = prod.immInt;
            toDelete[i] = true;
            changed = true;
        }
        if (changed) compact(fn, toDelete);
        return changed;
    }

    static bool passB_elimDeadMov(RFuncBC& fn) {
        auto prot = collectProtectedPCs(fn);
        auto& code = fn.code;
        vector<bool> toDelete(code.size(), false);
        bool changed = false;
        for (size_t i = 0; i + 1 < code.size(); ++i) {
            if (toDelete[i]) continue;
            RInstr& prod = code[i];
            if (!rdIsRealDestination(prod.op)) continue;
            if (prot.count(i) || prot.count(i + 1)) continue;
            RInstr& mov = code[i + 1];
            if (mov.op != ROp::Mov || mov.rs2 != 0) continue;
            uint16_t X = prod.rd, Y = mov.rd;
            if (mov.rs1 != X || X == Y) continue;
            if (usesElsewhere(fn, X, i) != 1) continue;
            prod.rd = Y;
            toDelete[i + 1] = true;
            changed = true;
        }
        if (changed) compact(fn, toDelete);
        return changed;
    }

    static bool readsReg(const RInstr& ins, uint16_t r) {
        if (ins.rs1 == r || ins.rs2 == r) return true;
        for (auto a : ins.callArgs) if (a == r) return true;
        return false;
    }

    static void renameOperand(RInstr& ins, uint16_t from, uint16_t to) {
        if (ins.rs1 == from) ins.rs1 = to;
        if (ins.rs2 == from) ins.rs2 = to;
        for (auto& a : ins.callArgs) if (a == from) a = to;
    }

    struct ConstVal { bool isLong; int64_t v; };
    static bool tryFoldBinop(ROp op, ConstVal a, ConstVal b, ConstVal& out) {
        bool wide = a.isLong || b.isLong;
        switch (op) {
            case ROp::Add: out = {wide, wide ? (a.v + b.v) : (int64_t)(int32_t)((int32_t)a.v + (int32_t)b.v)}; return true;
            case ROp::Sub: out = {wide, wide ? (a.v - b.v) : (int64_t)(int32_t)((int32_t)a.v - (int32_t)b.v)}; return true;
            case ROp::Mul: out = {wide, wide ? (a.v * b.v) : (int64_t)(int32_t)((int32_t)a.v * (int32_t)b.v)}; return true;
            case ROp::BitAnd: out = {wide, wide ? (a.v & b.v) : (int64_t)(int32_t)(a.v & b.v)}; return true;
            case ROp::BitOr:  out = {wide, wide ? (a.v | b.v) : (int64_t)(int32_t)(a.v | b.v)}; return true;
            case ROp::Xor:    out = {wide, wide ? (a.v ^ b.v) : (int64_t)(int32_t)(a.v ^ b.v)}; return true;
            case ROp::Shl: out = {a.isLong, a.isLong ? (a.v << b.v) : (int64_t)(int32_t)((int32_t)a.v << b.v)}; return true;
            case ROp::Shr: out = {a.isLong, a.isLong ? (a.v >> b.v) : (int64_t)(int32_t)((int32_t)a.v >> b.v)}; return true;
            case ROp::CEq: out = {false, (int32_t)a.v == (int32_t)b.v}; return true;
            case ROp::CNe: out = {false, (int32_t)a.v != (int32_t)b.v}; return true;
            case ROp::CLt: out = {false, (int32_t)a.v <  (int32_t)b.v}; return true;
            case ROp::CLe: out = {false, (int32_t)a.v <= (int32_t)b.v}; return true;
            case ROp::CGt: out = {false, (int32_t)a.v >  (int32_t)b.v}; return true;
            case ROp::CGe: out = {false, (int32_t)a.v >= (int32_t)b.v}; return true;
            default: return false;
        }
    }
    static bool isCommutative(ROp op) {
        return op == ROp::Add || op == ROp::Mul || op == ROp::BitAnd || op == ROp::BitOr
            || op == ROp::Xor || op == ROp::CEq || op == ROp::CNe;
    }
    static bool isFoldableBinop(ROp op) {
        switch (op) {
            case ROp::Add: case ROp::Sub: case ROp::Mul:
            case ROp::BitAnd: case ROp::BitOr: case ROp::Xor:
            case ROp::Shl: case ROp::Shr:
            case ROp::CEq: case ROp::CNe: case ROp::CLt: case ROp::CLe: case ROp::CGt: case ROp::CGe:
                return true;
            default: return false;
        }
    }

    static bool passC_foldConstants(RFuncBC& fn) {
        auto prot = collectProtectedPCs(fn);
        auto& code = fn.code;
        vector<bool> toDelete(code.size(), false);
        bool changed = false;
        for (size_t i = 0; i + 2 < code.size(); ++i) {
            if (toDelete[i] || toDelete[i + 1]) continue;
            RInstr& p1 = code[i];
            RInstr& p2 = code[i + 1];
            auto isLdc = [](ROp op) { return op == ROp::LdcInt || op == ROp::LdcIntS || op == ROp::LdcLong; };
            if (!isLdc(p1.op) || !isLdc(p2.op)) continue;
            if (prot.count(i) || prot.count(i + 1)) continue;
            uint16_t X = p1.rd, Y = p2.rd;
            if (X == Y) continue;
            RInstr& cons = code[i + 2];
            if (!isFoldableBinop(cons.op)) continue;
            ConstVal a{p1.op == ROp::LdcLong, p1.immInt};
            ConstVal b{p2.op == ROp::LdcLong, p2.immInt};
            bool straight = cons.rs1 == X && cons.rs2 == Y;
            bool swapped  = !straight && isCommutative(cons.op) && cons.rs1 == Y && cons.rs2 == X;
            if (!straight && !swapped) continue;
            if (swapped) std::swap(a, b);
            bool isCompare = cons.op == ROp::CEq || cons.op == ROp::CNe || cons.op == ROp::CLt
                           || cons.op == ROp::CLe || cons.op == ROp::CGt || cons.op == ROp::CGe;
            if (isCompare && (a.isLong || b.isLong)) continue;
            if (usesElsewhere(fn, X, i) != 1) continue;
            if (usesElsewhere(fn, Y, i + 1) != 1) continue;
            ConstVal result;
            if (!tryFoldBinop(cons.op, a, b, result)) continue;
            uint16_t rd = cons.rd;
            cons = RInstr{};
            cons.rd = rd;
            if (isCompare) { cons.op = ROp::LdcBool; cons.immInt = result.v; }
            else { cons.op = result.isLong ? ROp::LdcLong : ROp::LdcInt; cons.immInt = result.v; }
            toDelete[i] = true;
            toDelete[i + 1] = true;
            changed = true;
        }
        if (changed) compact(fn, toDelete);
        return changed;
    }

    static bool passD_copyPropagate(RFuncBC& fn) {
        auto prot = collectProtectedPCs(fn);
        auto& code = fn.code;
        vector<bool> toDelete(code.size(), false);
        bool changed = false;
        for (size_t i = 0; i + 1 < code.size(); ++i) {
            if (toDelete[i]) continue;
            RInstr& mov = code[i];
            if (mov.op != ROp::Mov || mov.rs2 != 0) continue;
            if (prot.count(i) || prot.count(i + 1)) continue;
            uint16_t X = mov.rs1, Y = mov.rd;
            if (X == Y) continue;
            RInstr& cons = code[i + 1];
            if (!readsReg(cons, Y)) continue;
            if (usesElsewhere(fn, Y, i) != 1) continue;
            renameOperand(cons, Y, X);
            toDelete[i] = true;
            changed = true;
        }
        if (changed) compact(fn, toDelete);
        return changed;
    }

    static bool isPureNoSideEffect(ROp op) {
        switch (op) {
            case ROp::LdcInt: case ROp::LdcIntS: case ROp::LdcLong: case ROp::LdcFloat:
            case ROp::LdcDouble: case ROp::LdcBool: case ROp::LdcChar: case ROp::LdcByte:
            case ROp::LdcShort: case ROp::LdNull:
            case ROp::Move: case ROp::Mov:
            case ROp::Add: case ROp::Sub: case ROp::Mul: case ROp::Neg:
            case ROp::CEq: case ROp::CGt: case ROp::CLt: case ROp::CGe: case ROp::CLe: case ROp::CNe:
            case ROp::And: case ROp::Or: case ROp::Xor: case ROp::Not:
            case ROp::Shl: case ROp::Shr: case ROp::UShr:
            case ROp::BitNot: case ROp::BitAnd: case ROp::BitOr:
            case ROp::Inc: case ROp::Dec:
            case ROp::AddImm: case ROp::SubImm: case ROp::MulImm:
                return true;
            default:
                return false;
        }
    }

    static bool passE_elimDeadStore(RFuncBC& fn) {
        auto prot = collectProtectedPCs(fn);
        auto& code = fn.code;
        vector<bool> toDelete(code.size(), false);
        bool changed = false;
        for (size_t i = 0; i < code.size(); ++i) {
            if (prot.count(i)) continue;
            RInstr& ins = code[i];
            if (!isPureNoSideEffect(ins.op)) continue;
            if (usesElsewhere(fn, ins.rd, i) != 0) continue;
            toDelete[i] = true;
            changed = true;
        }
        if (changed) compact(fn, toDelete);
        return changed;
    }

    static void compact(RFuncBC& fn, const vector<bool>& toDelete) {
        auto& code = fn.code;
        size_t n = code.size();
        vector<int32_t> newIndex(n, -1);
        vector<RInstr> out;
        out.reserve(n);
        for (size_t i = 0; i < n; ++i) {
            if (toDelete[i]) continue;
            newIndex[i] = (int32_t)out.size();
            out.push_back(move(code[i]));
        }
        auto remap = [&](int32_t oldPc) -> int32_t {
            if (oldPc < 0 || (size_t)oldPc >= n) return oldPc;
            return (newIndex[(size_t)oldPc] >= 0) ? newIndex[(size_t)oldPc] : oldPc;
        };
        for (auto& ins : out) {
            if (ins.jumpTarget >= 0) ins.jumpTarget = remap(ins.jumpTarget);
            for (auto& sc : ins.switchTable) {
                if (sc.second.empty()) continue;
                try {
                    int32_t t = (int32_t)stol(sc.second);
                    sc.second = to_string(remap(t));
                } catch (...) {}
            }
        }
        for (auto& e : fn.exceptionTable) {
            e.startPC   = (uint32_t)remap((int32_t)e.startPC);
            e.endPC     = (uint32_t)remap((int32_t)e.endPC);
            e.handlerPC = (uint32_t)remap((int32_t)e.handlerPC);
        }
        fn.code = move(out);
    }
};

