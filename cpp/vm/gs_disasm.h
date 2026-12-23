
#pragma once
#include "gs_regir.h"
#include <sstream>
#include <iomanip>

class Disassembler {
public:
    static string disassemble(const RProgBC& prog, const string& sourceName) {
        std::ostringstream out;
        out << "; GScript disassembly of " << sourceName << "\n";
        out << "; entry point: " << (prog.entryPointMethodRef.empty() ? "<none>" : prog.entryPointMethodRef) << "\n";
        out << "; functions: " << prog.functions.size()
            << "   classes: " << prog.classTable.size()
            << "   constants: " << prog.constPool.size() << "\n";
        if (!prog.importedModules.empty()) {
            out << "; imported modules:\n";
            for (auto& m : prog.importedModules) out << ";   using " << m << ";\n";
        }
        out << "\n";

        out << "==== CONSTANT POOL (" << prog.constPool.size() << " entries) ====\n";
        for (size_t i = 0; i < prog.constPool.size(); ++i) {
            const CPEntry& e = prog.constPool.at((uint32_t)i);
            out << "  #" << i << "  " << tagName(e.tag) << "  " << entryText(e) << "\n";
        }
        out << "\n";

        out << "==== CLASS TABLE (" << prog.classTable.size() << " entries) ====\n";
        for (auto& ct : prog.classTable) {
            out << "  class " << ct.classRef;
            if (!ct.parent.empty()) out << " : " << ct.parent;
            out << "\n";
            for (auto& f : ct.fields)
                out << "    field  " << f.name << " : " << f.typeDescriptor
                    << (f.flags ? "  [static]" : "") << "\n";
            for (auto& p : ct.properties)
                out << "    prop   " << p.name << " : " << p.typeDescriptor
                    << "  get=" << (p.getterMethodRef.empty() ? "-" : p.getterMethodRef)
                    << " set=" << (p.setterMethodRef.empty() ? "-" : p.setterMethodRef) << "\n";
            for (auto& vm : ct.virtualMethods)
                out << "    vmethod " << vm << "\n";
            for (auto& ifc : ct.interfaceSlots)
                out << "    implements " << ifc.interfaceClassRef << "\n";
        }
        out << "\n";

        out << "==== FUNCTIONS (" << prog.functions.size() << ") ====\n";
        for (auto& fn : prog.functions) {
            out << "\nfunction " << fn.name
                << "   regs=" << (int)fn.maxRegisters
                << " args=" << (int)fn.maxArguments << "\n";
            if (!fn.exceptionTable.empty()) {
                out << "  ; exception table:\n";
                for (auto& et : fn.exceptionTable)
                    out << "  ;   [" << et.startPC << ", " << et.endPC << ") -> "
                        << et.handlerPC << "  catch="
                        << (et.catchType.empty() ? "<any>" : et.catchType) << "\n";
            }
            for (size_t pc = 0; pc < fn.code.size(); ++pc) {
                out << "  " << std::setw(5) << std::setfill(' ') << pc << ":  "
                    << renderInstr(fn.code[pc], prog.constPool) << "\n";
            }
        }
        return out.str();
    }

private:
    static string tagName(CPTag t) {
        switch (t) {
            case CPTag::Utf8: return "Utf8";
            case CPTag::String: return "String";
            case CPTag::MethodRef: return "MethodRef";
            case CPTag::FieldRef: return "FieldRef";
            case CPTag::ClassRef: return "ClassRef";
            case CPTag::TypeRef: return "TypeRef";
            case CPTag::Namespace: return "Namespace";
            case CPTag::Signature: return "Signature";
            case CPTag::Int32: return "Int32";
            case CPTag::Int64: return "Int64";
            case CPTag::Float32: return "Float32";
            case CPTag::Float64: return "Float64";
            default: return "Tag" + std::to_string((int)t);
        }
    }

    static string entryText(const CPEntry& e) {
        switch (e.tag) {
            case CPTag::Int32: return std::to_string(e.i32Val);
            case CPTag::Int64: return std::to_string(e.i64Val);
            case CPTag::Float32: return std::to_string(e.f32Val);
            case CPTag::Float64: return std::to_string(e.f64Val);
            default: return "\"" + e.strVal + "\"";
        }
    }

    static const char* opName(ROp op) {
        static const char* names[] = {
            "Nop", "DebugBreak", "LdcInt", "LdcIntS", "LdcLong", "LdcFloat", "LdcDouble",
            "LdcBool", "LdcChar", "LdcByte", "LdcShort", "LdStr", "LdNull", "Move", "Mov",
            "LdLoc", "StLoc", "LdLocA", "NewObj", "NewArr", "LdElem", "StElem", "LdLen",
            "LdElemA", "InitObj", "StObj", "LdObj", "Add", "Sub", "Mul", "Div", "Mod", "Neg",
            "CEq", "CGt", "CLt", "CGe", "CLe", "CNe", "And", "Or", "Xor", "Not", "Shl", "Shr",
            "UShr", "Rol", "Ror", "BitNot", "BitAnd", "BitOr", "Inc", "Dec", "Jmp", "BrTrue",
            "BrFalse", "Switch", "ClassCast", "IsInst", "Box", "Unbox", "Clone", "Cast",
            "Sizeof", "Default", "IsNull", "TryBegin", "TryEnd", "Catch", "MovException",
            "Leave", "Finally", "Rethrow", "Throw", "CallDirect", "CallVirtual", "CallStatic",
            "CallInterface", "CallCallable", "MovResult", "Ret", "RetVal", "LdFld", "LdFldA",
            "LdSFld", "StFld", "StSFld", "Clear", "Pin", "Unpin", "MonitorEnter",
            "MonitorExit", "LdToken", "LdFtn", "NewDelegate", "In",
            "AddImm", "SubImm", "MulImm", "Await", "Yield", "LockEnter", "LockExit",
        };
        size_t idx = (size_t)op;
        if (idx < sizeof(names) / sizeof(names[0])) return names[idx];
        return "?unknown?";
    }

    static string renderInstr(const RInstr& ins, const ConstantPool& cp) {
        std::ostringstream o;
        o << std::left << std::setw(14) << opName(ins.op) << std::right;
        o << " rd=" << ins.rd;
        if (ins.rs1 || ins.rs2 || ins.immInt != 0) o << " rs1=" << ins.rs1 << " rs2=" << ins.rs2;
        if (ins.immInt != 0) o << " imm=" << ins.immInt;
        if (ins.immFloat != 0) o << " immf=" << ins.immFloat;
        if (ins.cpIndex != 0xFFFFFFFFu && ins.cpIndex < cp.size())
            o << " #" << ins.cpIndex << "=\"" << cp.at(ins.cpIndex).strVal << "\"";
        if (ins.jumpTarget >= 0) o << " -> " << ins.jumpTarget;
        if (!ins.label.empty()) o << " label=\"" << ins.label << "\"";
        if (!ins.callArgs.empty()) {
            o << " callArgs=[";
            for (size_t i = 0; i < ins.callArgs.size(); ++i) o << (i ? "," : "") << ins.callArgs[i];
            o << "]";
        }
        if (!ins.switchTable.empty()) {
            o << " switch={";
            for (auto& [val, lbl] : ins.switchTable) o << val << ":" << lbl << " ";
            o << "}";
        }
        return o.str();
    }
};

