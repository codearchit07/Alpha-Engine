
#pragma once
#include "gs_vfs.h"
#include "gs_regir.h"
#include "gs_binio.h"
#include <fstream>
#include <unordered_map>

static constexpr uint8_t  GSRC_MAGIC[4] = { 'G', 'S', 'R', '\x01' };
static constexpr uint16_t GSRC_VERSION  = 0x0005;

class GSRCStringTable {
public:
    uint32_t intern(const string& s) {
        auto it = index_.find(s);
        if (it != index_.end()) return it->second;
        uint32_t idx = (uint32_t)table_.size();
        table_.push_back(s);
        index_.emplace(s, idx);
        return idx;
    }
    void writeTo(gscript::BinWriter& w) const {
        w.uv(table_.size());
        for (auto& s : table_) w.strv(s);
    }
private:
    vector<string> table_;
    unordered_map<string, uint32_t> index_;
};

class RegBytecode {
public:
    // Release mode: omit source-line deltas and the local-variable debug tables.
    static inline bool stripDebug = false;
    static void save(const RProgBC& prog, const string& path) {
        GSRCStringTable strTab;
        gscript::BinWriter body;
        writeConstPool(body, strTab, prog.constPool);
        writeTypeTable(body, strTab, prog.typeTable);
        writeClassTable(body, strTab, prog.classTable);
        writeFunctions(body, strTab, prog.functions);
        strRef(body, strTab, prog.entryPointMethodRef);
        strRef(body, strTab, prog.srcHash);
        body.uv(prog.importedModules.size());
        for (auto& m : prog.importedModules) strRef(body, strTab, m);

        gscript::BinWriter combined;
        strTab.writeTo(combined);
        combined.buf.insert(combined.buf.end(), body.buf.begin(), body.buf.end());

        uint32_t checksum = gscript::adler32(combined.buf.data(), combined.buf.size());

        gscript::BinWriter header;
        header.u8(GSRC_MAGIC[0]); header.u8(GSRC_MAGIC[1]);
        header.u8(GSRC_MAGIC[2]); header.u8(GSRC_MAGIC[3]);
        header.u16(GSRC_VERSION);
        header.u16(0);
        header.u32(checksum);

        std::ofstream f(path, std::ios::binary);
        if (!f) throw runtime_error("RegBytecode::save: cannot open '" + path + "' for writing");
        header.writeTo(f);
        combined.writeTo(f);
    }

    static RProgBC load(const string& path) {
        string _blob;
        if (!gsvfs::readFile(path, _blob)) throw runtime_error("RegBytecode::load: cannot open '" + path + "'");
        vector<uint8_t> raw(_blob.begin(), _blob.end());
        if (raw.size() < 12)
            throw runtime_error("RegBytecode::load: file too small to be a .gsrc file");
        if (raw[0] != GSRC_MAGIC[0] || raw[1] != GSRC_MAGIC[1] ||
            raw[2] != GSRC_MAGIC[2] || raw[3] != GSRC_MAGIC[3])
            throw runtime_error("RegBytecode::load: bad magic (not a .gsrc file)");

        gscript::BinReader hr(raw.data(), raw.size());
        hr.u8(); hr.u8(); hr.u8(); hr.u8();
        uint16_t version = hr.u16();
        if (version != GSRC_VERSION)
            throw runtime_error("RegBytecode::load: unsupported version " + to_string(version)
                + " (expected " + to_string(GSRC_VERSION)
                + ") — this .gsrc was built by an older/newer gsc; recompile the source .gs file");
        hr.u16();
        uint32_t storedChecksum = hr.u32();

        const uint8_t* bodyStart = raw.data() + 12;
        size_t bodyLen = raw.size() - 12;
        uint32_t actualChecksum = gscript::adler32(bodyStart, bodyLen);
        if (actualChecksum != storedChecksum)
            throw runtime_error("RegBytecode::load: checksum mismatch — file is corrupted");

        gscript::BinReader r(bodyStart, bodyLen);
        vector<string> strTab = readStringTable(r);
        RProgBC prog;
        readConstPool(r, strTab, prog.constPool);
        readTypeTable(r, strTab, prog.typeTable);
        readClassTable(r, strTab, prog.classTable);
        readFunctions(r, strTab, prog.functions);
        prog.entryPointMethodRef = strRefRead(r, strTab);
        prog.srcHash = strRefRead(r, strTab);
        uint32_t importCount = r.uv32();
        prog.importedModules.reserve(importCount);
        for (uint32_t i = 0; i < importCount; ++i) prog.importedModules.push_back(strRefRead(r, strTab));
        return prog;
    }

private:

    static void strRef(gscript::BinWriter& w, GSRCStringTable& t, const string& s) {
        w.uv(t.intern(s));
    }
    static void strRefVec(gscript::BinWriter& w, GSRCStringTable& t, const vector<string>& v) {
        w.uv(v.size());
        for (auto& s : v) strRef(w, t, s);
    }
    static vector<string> readStringTable(gscript::BinReader& r) {
        uint32_t n = r.uv32();
        vector<string> t(n);
        for (auto& s : t) s = r.strv();
        return t;
    }
    static const string& strRefRead(gscript::BinReader& r, const vector<string>& t) {
        uint32_t idx = r.uv32();
        if (idx >= t.size())
            throw runtime_error("RegBytecode::load: string table index out of range — file is corrupted");
        return t[idx];
    }
    static vector<string> strRefVecRead(gscript::BinReader& r, const vector<string>& t) {
        uint32_t n = r.uv32();
        vector<string> v(n);
        for (auto& s : v) s = strRefRead(r, t);
        return v;
    }

    static void writeConstPool(gscript::BinWriter& w, GSRCStringTable& t, const ConstantPool& cp) {
        auto& entries = cp.all();
        w.uv((uint32_t)entries.size());
        for (auto& e : entries) {
            w.u8((uint8_t)e.tag);
            switch (e.tag) {
                case CPTag::Int32:   w.sv(e.i32Val); break;
                case CPTag::Int64:   w.sv(e.i64Val); break;
                case CPTag::Float32: { uint32_t bits; memcpy(&bits, &e.f32Val, 4); w.u32(bits); break; }
                case CPTag::Float64: w.f64(e.f64Val); break;
                case CPTag::Blob:
                    w.uv((uint32_t)e.blob.size());
                    for (auto b : e.blob) w.u8(b);
                    break;
                default: strRef(w, t, e.strVal); break;
            }
        }
    }

    static void readConstPool(gscript::BinReader& r, const vector<string>& t, ConstantPool& cp) {
        uint32_t n = r.uv32();
        for (uint32_t i = 0; i < n; ++i) {
            CPTag tag = (CPTag)r.u8();
            switch (tag) {
                case CPTag::Int32:   cp.internInt32((int32_t)r.sv()); break;
                case CPTag::Int64:   cp.internInt64(r.sv()); break;
                case CPTag::Float32: { uint32_t bits = r.u32(); float f; memcpy(&f, &bits, 4); cp.internFloat32(f); break; }
                case CPTag::Float64: cp.internFloat64(r.f64()); break;
                case CPTag::Blob: {
                    uint32_t len = r.uv32();
                    for (uint32_t j = 0; j < len; ++j) r.u8();
                    break;
                }
                case CPTag::Utf8:      cp.internUtf8(strRefRead(r, t)); break;
                case CPTag::String:    cp.internString(strRefRead(r, t)); break;
                case CPTag::MethodRef: cp.internMethodRef(strRefRead(r, t)); break;
                case CPTag::FieldRef:  cp.internFieldRef(strRefRead(r, t)); break;
                case CPTag::ClassRef:  cp.internClassRef(strRefRead(r, t)); break;
                case CPTag::TypeRef:   cp.internTypeRef(strRefRead(r, t)); break;
                case CPTag::Namespace: cp.internNamespace(strRefRead(r, t)); break;
                case CPTag::Signature: cp.internSignature(strRefRead(r, t)); break;
                case CPTag::PropertyRef: cp.internTagged(CPTag::PropertyRef, strRefRead(r, t)); break;
                case CPTag::EventRef:    cp.internTagged(CPTag::EventRef, strRefRead(r, t)); break;
                default: strRefRead(r, t); break;
            }
        }
    }

    static void writeTypeTable(gscript::BinWriter& w, GSRCStringTable& t, const vector<TypeTableEntry>& tt) {
        w.uv((uint32_t)tt.size());
        for (auto& e : tt) {
            strRef(w, t, e.typeDescriptor);
            w.u8((uint8_t)e.kind);
            w.uv(e.size);
            w.uv(e.alignment);
        }
    }
    static void readTypeTable(gscript::BinReader& r, const vector<string>& t, vector<TypeTableEntry>& tt) {
        uint32_t n = r.uv32();
        tt.resize(n);
        for (auto& e : tt) {
            e.typeDescriptor = strRefRead(r, t);
            e.kind = (RVT)r.u8();
            e.size = r.uv32();
            e.alignment = r.uv32();
        }
    }

    static void writeField(gscript::BinWriter& w, GSRCStringTable& t, const FieldTableEntry& f) {
        strRef(w, t, f.fieldRef); strRef(w, t, f.name); strRef(w, t, f.typeDescriptor);
        w.uv(f.flags); w.uv(f.offset);
    }
    static void readField(gscript::BinReader& r, const vector<string>& t, FieldTableEntry& f) {
        f.fieldRef = strRefRead(r, t); f.name = strRefRead(r, t); f.typeDescriptor = strRefRead(r, t);
        f.flags = r.uv32(); f.offset = r.uv32();
    }

    static void writeClassTable(gscript::BinWriter& w, GSRCStringTable& t, const vector<ClassTableEntry>& classes) {
        w.uv((uint32_t)classes.size());
        for (auto& c : classes) {
            strRef(w, t, c.classRef); strRef(w, t, c.parent);
            strRefVec(w, t, c.virtualMethods);
            strRefVec(w, t, c.staticMethodRefs);

            w.uv((uint32_t)c.interfaceSlots.size());
            for (auto& ifc : c.interfaceSlots) {
                strRef(w, t, ifc.interfaceClassRef);
                w.uv((uint32_t)ifc.methodSlots.size());
                for (auto& sl : ifc.methodSlots) { strRef(w, t, sl.first); strRef(w, t, sl.second); }
            }

            w.uv((uint32_t)c.fields.size());
            for (auto& f : c.fields) writeField(w, t, f);

            w.uv((uint32_t)c.properties.size());
            for (auto& p : c.properties) {
                strRef(w, t, p.name); strRef(w, t, p.typeDescriptor);
                strRef(w, t, p.getterMethodRef); strRef(w, t, p.setterMethodRef); strRef(w, t, p.backingFieldRef);
                w.u8(p.isStatic ? 1 : 0);
            }

            w.uv((uint32_t)c.events.size());
            for (auto& e : c.events) {
                strRef(w, t, e.name); strRef(w, t, e.delegateTypeDescriptor);
                strRef(w, t, e.addMethodRef); strRef(w, t, e.removeMethodRef);
            }

            w.uv(c.size); w.uv(c.alignment);
            strRef(w, t, c.staticInitMethodRef);
            w.u8(c.isValueType ? 1 : 0);
        }
    }

    static void readClassTable(gscript::BinReader& r, const vector<string>& t, vector<ClassTableEntry>& classes) {
        uint32_t n = r.uv32();
        classes.resize(n);
        for (auto& c : classes) {
            c.classRef = strRefRead(r, t); c.parent = strRefRead(r, t);
            c.virtualMethods = strRefVecRead(r, t);
            c.staticMethodRefs = strRefVecRead(r, t);

            uint32_t nifc = r.uv32();
            c.interfaceSlots.resize(nifc);
            for (auto& ifc : c.interfaceSlots) {
                ifc.interfaceClassRef = strRefRead(r, t);
                uint32_t ns = r.uv32();
                ifc.methodSlots.resize(ns);
                for (auto& sl : ifc.methodSlots) { sl.first = strRefRead(r, t); sl.second = strRefRead(r, t); }
            }

            uint32_t nf = r.uv32();
            c.fields.resize(nf);
            for (auto& f : c.fields) readField(r, t, f);

            uint32_t np = r.uv32();
            c.properties.resize(np);
            for (auto& p : c.properties) {
                p.name = strRefRead(r, t); p.typeDescriptor = strRefRead(r, t);
                p.getterMethodRef = strRefRead(r, t); p.setterMethodRef = strRefRead(r, t); p.backingFieldRef = strRefRead(r, t);
                p.isStatic = r.u8() != 0;
            }

            uint32_t ne = r.uv32();
            c.events.resize(ne);
            for (auto& e : c.events) {
                e.name = strRefRead(r, t); e.delegateTypeDescriptor = strRefRead(r, t);
                e.addMethodRef = strRefRead(r, t); e.removeMethodRef = strRefRead(r, t);
            }

            c.size = r.uv32(); c.alignment = r.uv32();
            c.staticInitMethodRef = strRefRead(r, t);
            c.isValueType = r.u8() != 0;
        }
    }

    // Compact instruction encoding: opcode, a presence mask, then only the fields that differ
    // from their defaults. Source lines are stored as a delta from the previous instruction.
    enum : uint32_t {
        IF_RD = 1u<<0, IF_RS1 = 1u<<1, IF_RS2 = 1u<<2, IF_IMMI = 1u<<3, IF_IMMF = 1u<<4,
        IF_CP = 1u<<5, IF_JUMP = 1u<<6, IF_LABEL = 1u<<7, IF_SWITCH = 1u<<8,
        IF_CATCH = 1u<<9, IF_ARGS = 1u<<10, IF_LINE = 1u<<11,
    };
    static void writeInstr(gscript::BinWriter& w, GSRCStringTable& t, const RInstr& ins, uint32_t& prevLine) {
        uint64_t fbits; memcpy(&fbits, &ins.immFloat, 8);
        uint32_t m = 0;
        if (ins.rd)  m |= IF_RD;
        if (ins.rs1) m |= IF_RS1;
        if (ins.rs2) m |= IF_RS2;
        if (ins.immInt) m |= IF_IMMI;
        if (fbits)   m |= IF_IMMF;
        if (ins.cpIndex != 0xFFFFFFFFu) m |= IF_CP;
        if (ins.jumpTarget != -1) m |= IF_JUMP;
        if (!ins.label.empty()) m |= IF_LABEL;
        if (!ins.switchTable.empty()) m |= IF_SWITCH;
        if (!ins.catchType.empty()) m |= IF_CATCH;
        if (!ins.callArgs.empty()) m |= IF_ARGS;
        if (!stripDebug && ins.line != prevLine) m |= IF_LINE;
        w.uv((uint64_t)ins.op);
        w.uv(m);
        if (m & IF_LINE)   { w.sv((int64_t)ins.line - (int64_t)prevLine); prevLine = ins.line; }
        if (m & IF_RD)     w.uv(ins.rd);
        if (m & IF_RS1)    w.uv(ins.rs1);
        if (m & IF_RS2)    w.uv(ins.rs2);
        if (m & IF_IMMI)   w.sv(ins.immInt);
        if (m & IF_IMMF)   w.u64(fbits);
        if (m & IF_CP)     w.uv(ins.cpIndex);
        if (m & IF_JUMP)   w.sv(ins.jumpTarget);
        if (m & IF_LABEL)  strRef(w, t, ins.label);
        if (m & IF_SWITCH) {
            w.uv(ins.switchTable.size());
            for (auto& sc : ins.switchTable) { w.sv(sc.first); strRef(w, t, sc.second); }
        }
        if (m & IF_CATCH)  strRef(w, t, ins.catchType);
        if (m & IF_ARGS) {
            w.uv(ins.callArgs.size());
            for (auto reg : ins.callArgs) w.uv(reg);
        }
    }
    static RInstr readInstr(gscript::BinReader& r, const vector<string>& t, uint32_t& prevLine) {
        RInstr ins;
        ins.op = (ROp)r.uv();
        uint32_t m = r.uv32();
        if (m & IF_LINE)   prevLine = (uint32_t)((int64_t)prevLine + r.sv());
        ins.line = prevLine;
        if (m & IF_RD)     ins.rd  = (uint16_t)r.uv();
        if (m & IF_RS1)    ins.rs1 = (uint16_t)r.uv();
        if (m & IF_RS2)    ins.rs2 = (uint16_t)r.uv();
        if (m & IF_IMMI)   ins.immInt = r.sv();
        if (m & IF_IMMF)   ins.immFloat = r.f64();
        if (m & IF_CP)     ins.cpIndex = r.uv32();
        if (m & IF_JUMP)   ins.jumpTarget = (int32_t)r.sv();
        if (m & IF_LABEL)  ins.label = strRefRead(r, t);
        if (m & IF_SWITCH) {
            uint32_t nsc = r.uv32();
            ins.switchTable.resize(nsc);
            for (auto& sc : ins.switchTable) { sc.first = (int32_t)r.sv(); sc.second = strRefRead(r, t); }
        }
        if (m & IF_CATCH)  ins.catchType = strRefRead(r, t);
        if (m & IF_ARGS) {
            uint32_t nargs = r.uv32();
            ins.callArgs.resize(nargs);
            for (auto& reg : ins.callArgs) reg = (uint16_t)r.uv();
        }
        return ins;
    }

    static void writeMethodEntry(gscript::BinWriter& w, GSRCStringTable& t, const MethodTableEntry& m) {
        strRef(w, t, m.methodRef); strRef(w, t, m.name); strRef(w, t, m.signature); strRef(w, t, m.ownerClass);
        w.uv((uint32_t)m.flags);
        w.uv(m.maxRegisters); w.u8(m.maxArguments);
        w.uv(m.codeOffset); w.uv(m.codeSize);
        w.uv(m.localCount);
        w.uv(m.exceptionTableOffset); w.uv(m.debugTableOffset);
    }
    static MethodTableEntry readMethodEntry(gscript::BinReader& r, const vector<string>& t) {
        MethodTableEntry m;
        m.methodRef = strRefRead(r, t); m.name = strRefRead(r, t); m.signature = strRefRead(r, t); m.ownerClass = strRefRead(r, t);
        m.flags = (MethodFlags)r.uv32();
        m.maxRegisters = (uint16_t)r.uv(); m.maxArguments = r.u8();
        m.codeOffset = r.uv32(); m.codeSize = r.uv32();
        m.localCount = (uint16_t)r.uv();
        m.exceptionTableOffset = r.uv32(); m.debugTableOffset = r.uv32();
        return m;
    }

    static void writeFunctions(gscript::BinWriter& w, GSRCStringTable& t, const vector<RFuncBC>& fns) {
        w.uv((uint32_t)fns.size());
        for (auto& fn : fns) {
            strRef(w, t, fn.name);
            w.uv(fn.maxRegisters); w.u8(fn.maxArguments);

            w.uv((uint32_t)fn.code.size());
            { uint32_t pl = 0; for (auto& ins : fn.code) writeInstr(w, t, ins, pl); }

            w.uv(stripDebug ? 0u : (uint32_t)fn.debugTable.size());
            for (auto& d : fn.debugTable) {
                if (stripDebug) break;
                w.uv(d.slot); strRef(w, t, d.name); strRef(w, t, d.type);
                w.uv(d.reg); w.uv(d.startPC); w.uv(d.endPC);
            }

            w.uv((uint32_t)fn.exceptionTable.size());
            for (auto& e : fn.exceptionTable) {
                w.uv(e.startPC); w.uv(e.endPC); w.uv(e.handlerPC);
                strRef(w, t, e.catchType); w.boolean(e.isFinally);
            }

            writeMethodEntry(w, t, fn.tableEntry);
        }
    }
    static void readFunctions(gscript::BinReader& r, const vector<string>& t, vector<RFuncBC>& fns) {
        uint32_t n = r.uv32();
        fns.resize(n);
        for (auto& fn : fns) {
            fn.name = strRefRead(r, t);
            fn.maxRegisters = (uint16_t)r.uv(); fn.maxArguments = r.u8();

            uint32_t ncode = r.uv32();
            fn.code.resize(ncode);
            { uint32_t pl = 0; for (auto& ins : fn.code) ins = readInstr(r, t, pl); }

            uint32_t ndbg = r.uv32();
            fn.debugTable.resize(ndbg);
            for (auto& d : fn.debugTable) {
                d.slot = r.uv32(); d.name = strRefRead(r, t); d.type = strRefRead(r, t);
                d.reg = (uint16_t)r.uv(); d.startPC = r.uv32(); d.endPC = r.uv32();
            }

            uint32_t nexc = r.uv32();
            fn.exceptionTable.resize(nexc);
            for (auto& e : fn.exceptionTable) {
                e.startPC = r.uv32(); e.endPC = r.uv32(); e.handlerPC = r.uv32();
                e.catchType = strRefRead(r, t); e.isFinally = r.boolean();
            }

            fn.tableEntry = readMethodEntry(r, t);
        }
    }
};

