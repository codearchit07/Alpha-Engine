// gs_vm_threads.inc -- member definitions of RegInterp for threading. #included inside the class body.
//
//  * Isolates: every worker thread owns a private RegInterp (own heap, GC, statics). Values cross threads only as
//    Packets (deep copies). There is no global lock.
//  * Async methods and iterators run as heap frames (CoroObj). `await` on a pending Task suspends the frame; the
//    Task's continuation (a closure whose $fn is "$resume") is run later by this isolate's own run loop.
//  * The Task / CancellationToken classes are ordinary G# (module/threading/*.gs). Only the primitives below
//    (class threading.Native) are implemented here, on top of gs_task_rt.h.

    // ---------------------------------------------------------------- shared objects (process-wide cells)
    // Objects of class type and arrays/dictionaries that are handed to another thread (captured by a Task.Run lambda,
    // returned from one) or locked with lock() become SHARED. A shared object has one authoritative copy, an SCell, and
    // every isolate that can see it holds a local REPLICA (an ordinary heap object, so all VM code runs on it
    // unchanged and at full speed). Replicas are synchronised at defined points (release consistency, as in Java):
    //     lock(x) enter  -> acquire: pull newer cell contents into every local replica
    //     lock(x) exit   -> release: publish what this thread changed in x's object graph
    //     Task.Run       -> publish the graph handed to the worker; a worker publishes everything it touched when it ends
    //     task completes -> the awaiting isolate pulls
    // A change is published as a per-slot 3-way merge against the version the replica last saw, so writes to different
    // fields never overwrite each other. Code that follows the rules (lock, or hand-over through a task) sees
    // sequentially consistent data; unsynchronised racy access sees stale values but is memory-safe.
    struct SCell;
    struct SVal {
        uint8_t kind{0};                 // 0 null, 1 primitive, 2 string, 3 shared object, 4 callable
        VT vt{VT::Null};
        uint64_t bits{0};
        string s;
        shared_ptr<SCell> cell;
        bool operator==(const SVal& o) const { return kind == o.kind && vt == o.vt && bits == o.bits && s == o.s && cell.get() == o.cell.get(); }
        bool operator!=(const SVal& o) const { return !(*this == o); }
    };
    struct SContent {
        vector<SVal> slots;                      // struct slots / array items / dictionary k0,v0,k1,v1,...
        vector<pair<string, SVal>> fields;       // a struct's `fields` map, sorted by key
    };
    struct SCell {
        uint8_t kind{1};                         // 1 struct, 2 array, 3 dictionary
        string  typeName;
        bool    isValue{false};
        std::recursive_mutex monitor;            // lock(x)
        std::mutex           dm;                 // guards `content`
        shared_ptr<const SContent> content;      // replaced wholesale by every publish
        std::atomic<uint64_t> version{0};
    };

    // ---------------------------------------------------------------- packets (values handed to another isolate)
    struct PNode {
        uint8_t        kind{0};      // 0 null, 1 primitive, 2 string, 3 array, 4 struct/dict, 5 callable, 6 shared object
        VT             vt{VT::Null};
        uint64_t       bits{0};
        string         s;            // string text / struct type name / callable name
        bool           isValue{false}, isDict{false};
        vector<int>    kids;         // array elements / struct slots
        vector<string> names;        // struct `fields` map keys
        vector<int>    fkids;        //   ... and their values
        vector<int>    dkids;        // dictionary entries: k0, v0, k1, v1, ...
        shared_ptr<SCell> cell;       // kind 6: a shared object (the receiver gets a replica)
    };
    struct Packet { vector<PNode> nodes; int root{-1}; };
    using PacketP = shared_ptr<const Packet>;

    int packNode(const Value& v, Packet& P, unordered_map<const GCObject*, int>& memo) {
        auto fresh = [&]() { P.nodes.emplace_back(); return (int)P.nodes.size() - 1; };
        int idx = fresh();
        switch (v.type) {
            case VT::Null: return idx;
            case VT::Boolean: case VT::Bool: case VT::Byte: case VT::Char: case VT::Short: case VT::Int:
            case VT::Long: case VT::UInt: case VT::UInt64: case VT::Float: case VT::Double: case VT::Number: {
                PNode& n = P.nodes[idx]; n.kind = 1; n.vt = v.type; n.bits = v.u8; return idx;
            }
            case VT::String: case VT::CString: {
                PNode& n = P.nodes[idx]; n.kind = 2; n.vt = v.type; n.s = v.auxStr(); return idx;
            }
            case VT::Callable: {
                PNode& n = P.nodes[idx]; n.kind = 5; n.s = v.auxStr(); return idx;
            }
            case VT::Array: {
                if (!v.obj) return idx;
                bool copyThis = copyNextArray_; copyNextArray_ = false;
                if (packShare_ && !copyThis) { shareInto(P.nodes[idx], v.obj); return idx; }
                auto m = memo.find(v.obj); if (m != memo.end()) { P.nodes.pop_back(); return m->second; }
                memo[v.obj] = idx;
                auto* arr = static_cast<ArrayObj*>(v.obj);
                P.nodes[idx].kind = 3;
                vector<int> kids; kids.reserve(arr->items.size());
                for (size_t i = 0; i < arr->items.size(); ++i) kids.push_back(packNode(arr->items[i], P, memo));
                P.nodes[idx].kids = move(kids);
                return idx;
            }
            case VT::Struct: {
                if (!v.obj) return idx;
                auto m = memo.find(v.obj); if (m != memo.end()) { P.nodes.pop_back(); return m->second; }
                memo[v.obj] = idx;
                auto* so = static_cast<StructObj*>(v.obj);
                if (packShare_ && so->typeName != "$Delegate" && so->typeName != "$Coro" && so->typeName != "IEnumerator"
                    && !so->nativePayload && !so->nativeRef) { shareInto(P.nodes[idx], v.obj); return idx; }
                if (so->nativePayload || so->nativeRef)
                    throw runtime_error("a '" + so->typeName + "' wraps a native engine object and cannot be sent to another thread");
                if (so->typeName == "$Coro" || so->typeName == "IEnumerator")
                    throw runtime_error("an iterator/coroutine frame cannot be sent to another thread");
                P.nodes[idx].kind = 4; P.nodes[idx].s = so->typeName; P.nodes[idx].isValue = so->isValueType;
                vector<int> kids, fk, dk; vector<string> names;
                for (auto& sv : so->slots) kids.push_back(packNode(sv, P, memo));
                for (auto& [k, fv] : so->fields) { names.push_back(k); if (k == "$captures") copyNextArray_ = true; fk.push_back(packNode(fv, P, memo)); copyNextArray_ = false; }
                if (DictObj* d = so->asDictObjOrNull()) {
                    P.nodes[idx].isDict = true;
                    for (uint32_t i = 0; i < d->table.capacity; ++i) {
                        DictEntry& e = d->table.entries[i];
                        if (e.state != GSDICT_OCCUPIED) continue;
                        dk.push_back(packNode(e.key, P, memo));
                        dk.push_back(packNode(e.value, P, memo));
                    }
                }
                PNode& n = P.nodes[idx]; n.kids = move(kids); n.names = move(names); n.fkids = move(fk); n.dkids = move(dk);
                return idx;
            }
            default:
                throw runtime_error(string("a value of type '") + v.typeName() + "' cannot be sent to another thread");
        }
    }
    bool packShare_ = true;           // class instances / arrays / dictionaries are shared; false = deep copy (exceptions)
    bool copyNextArray_ = false;      // a closure's capture list is copied, its elements follow the normal rules
    void shareInto(PNode& n, GCObject* o) {
        shared_ptr<SCell> cell = shareObject(o);
        publishGraph(cell.get());
        n.kind = 6; n.cell = cell;
    }
    PacketP pack(const Value& v, bool share = true) {
        packShare_ = share;
        struct Restore { bool& f; ~Restore() { f = true; } } restore{packShare_};
        auto P = make_shared<Packet>();
        unordered_map<const GCObject*, int> memo;
        P->root = packNode(v, *P, memo);
        return P;
    }

    unordered_map<string, string> simpleToRef_;
    bool simpleToRefBuilt_ = false;
    StructObj* instantiateByName(const string& typeName, bool isDict) {
        if (!simpleToRefBuilt_) {
            for (auto& [ref, cte] : classByRef_) { (void)cte; simpleToRef_.emplace(classSimpleName(ref), ref); }
            simpleToRefBuilt_ = true;
        }
        StructObj* obj = isDict ? static_cast<StructObj*>(gc_.make<DictObj>()) : gc_.make<StructObj>();
        obj->typeName = typeName;
        auto rit = simpleToRef_.find(typeName);
        if (rit == simpleToRef_.end()) return obj;                       // builtin exception / closure: a bare struct
        auto cit = classByRef_.find(rit->second);
        if (cit == classByRef_.end()) return obj;
        ClassTableEntry* cte = cit->second;
        string ownerRef = rit->second; ClassTableEntry* ownerCte = cte; int guard = 0;
        while (ownerCte && ownerCte->fields.empty() && guard++ < 256) {
            string p = parentOf(ownerRef);
            if (p.empty()) break;
            auto pit = classByRef_.find(p);
            if (pit == classByRef_.end()) break;
            ownerRef = p; ownerCte = pit->second;
        }
        obj->fieldIndex = getOrBuildFieldIndex(ownerRef, ownerCte);
        obj->isValueType = cte->isValueType;
        return obj;
    }
    // A fresh instance with every field at its default (what `new T()` gives before the constructor body runs).
    Value newDefaultInstance(const string& typeName) {
        StructObj* obj = instantiateByName(typeName, false);
        auto rit = simpleToRef_.find(typeName);
        if (rit != simpleToRef_.end()) {
            auto cit = classByRef_.find(rit->second);
            ClassTableEntry* owner = cit != classByRef_.end() ? cit->second : nullptr;
            string ownerRef = rit->second; int guard = 0;
            while (owner && owner->fields.empty() && guard++ < 256) {
                string p = parentOf(ownerRef); if (p.empty()) break;
                auto pit = classByRef_.find(p); if (pit == classByRef_.end()) break;
                ownerRef = p; owner = pit->second;
            }
            if (owner) { gc_.addExternalRoot(obj); for (auto& f : owner->fields) obj->slots.push_back(defaultForDescriptor(f.typeDescriptor)); gc_.removeExternalRoot(obj); }
        }
        return Value::fromObj(obj, VT::Struct);
    }

    struct NoGC {
        GC& g; explicit NoGC(GC& gc) : g(gc) { g.setAutoCollect(false); }
        ~NoGC() { g.setAutoCollect(true); }
    };
    Value unpack(const Packet& P) {
        NoGC guard(gc_);                                              // half-built objects are not rooted
        vector<Value> built(P.nodes.size());
        vector<char>  have(P.nodes.size(), 0);
        return unpackNode(P, P.root, built, have);
    }
    Value unpackNode(const Packet& P, int idx, vector<Value>& built, vector<char>& have) {
        if (idx < 0) return Value::null_v();
        if (have[idx]) return built[idx];
        const PNode& n = P.nodes[idx];
        Value out;
        switch (n.kind) {
            case 0: out = Value::null_v(); break;
            case 1: out.type = n.vt; out.u8 = n.bits; break;
            case 2: out = n.vt == VT::CString ? Value::fromCStringOwned(n.s) : makeString(n.s); break;
            case 5: out = Value::makeCallable(n.s); break;
            case 6: out = localFor(n.cell); drainPull(); break;
            case 3: {
                auto* arr = gc_.make<ArrayObj>();
                out = Value::fromObj(arr, VT::Array);
                built[idx] = out; have[idx] = 1;
                arr->items.reserve(n.kids.size());
                for (int k : n.kids) arr->items.push_back(unpackNode(P, k, built, have));
                return out;
            }
            case 4: {
                StructObj* so = instantiateByName(n.s, n.isDict);
                so->isValueType = n.isValue;
                out = Value::fromObj(so, VT::Struct);
                built[idx] = out; have[idx] = 1;
                so->slots.reserve(n.kids.size());
                for (int k : n.kids) so->slots.push_back(unpackNode(P, k, built, have));
                for (size_t i = 0; i < n.names.size(); ++i) so->fields[n.names[i]] = unpackNode(P, n.fkids[i], built, have);
                if (n.isDict) {
                    DictObj* d = static_cast<DictObj*>(so);
                    for (size_t i = 0; i + 1 < n.dkids.size(); i += 2) {
                        Value k = unpackNode(P, n.dkids[i], built, have), v = unpackNode(P, n.dkids[i + 1], built, have);
                        gsdictSet(d->table, k, v, DictHashFn{this}, DictEqFn{this});
                    }
                }
                return out;
            }
        }
        built[idx] = out; have[idx] = 1;
        return out;
    }

    // ---------------------------------------------------------------- isolate state
    shared_ptr<gsrt::Inbox> inbox_ = make_shared<gsrt::Inbox>();
    bool    isWorker_ = false;
    int     isolateId_ = 0;                          // 0 = main
    shared_ptr<const RProgBC> snapshot_;             // pristine program (no inline caches) worker isolates are built from
    deque<Value> localQ_;                            // continuations ready to run on this isolate
    struct TimerEnt { gsrt::Clock::time_point due; uint64_t seq; Value fn; };
    vector<TimerEnt> timers_;
    uint64_t timerSeq_ = 0;
    unordered_map<int64_t, Value> pendingTasks_;     // Task objects waiting for a worker's result
    int64_t nextTaskId_ = 1;
    static inline std::atomic<int> isolateCounter_{0};

    void markThreadRoots() {
        for (auto& v : localQ_) gc_.markValue(v);
        for (auto& t : timers_) gc_.markValue(t.fn);
        for (auto& [k, v] : pendingTasks_) gc_.markValue(v);
    }

    static void resetCaches(RProgBC& p) {
        for (auto& f : p.functions)
            for (auto& ins : f.code) {
                ins.cachedFnIdx = -1; ins.cachedNative = nullptr; ins.cachedFieldIndexMap = nullptr; ins.cachedFieldSlot = -1;
                ins.cachedClassInitDone = false; ins.cachedNewObjResolved = false; ins.cachedNewObjClass = nullptr;
                ins.cachedNewObjIsNative = false; ins.cachedNewObjIsString = false; ins.cachedNewObjIsDict = false;
                ins.cachedNewObjFieldIndex = nullptr; ins.cachedNewObjFieldOwnerClass = nullptr;
                ins.cachedVirtualType.clear(); ins.cachedVirtualFnIdx = -1;
            }
    }
    // Called on the spawning thread, so nothing else touches prog_ while it is copied.
    void ensureSnapshot() {
        if (snapshot_) return;
        RProgBC copy = prog_;
        resetCaches(copy);
        copy.importedModules.clear();                // already merged into prog_ by resolveImports()
        snapshot_ = make_shared<const RProgBC>(move(copy));
    }

    // ---------------------------------------------------------------- coroutine frames (async methods / iterators)
    struct CoroObj : StructObj {
        RegInterp*        vm{nullptr};
        const RFuncBC*    fn{nullptr};
        vector<Value>     regs;
        size_t            pc{0};
        Value             task;          // async: the Task this frame completes
        Value             current;       // iterator: the last yielded value
        bool              isGen{false}, done{false}, running{false}, suspended{false};
        void markRefs(GC& gc) override {
            StructObj::markRefs(gc);
            for (auto& v : regs) gc.markValue(v);
            gc.markValue(task); gc.markValue(current);
        }
        size_t gcSize() const override { return sizeof(CoroObj) + regs.capacity() * sizeof(Value); }
    };
    struct CoroPin {
        GC& g; GCObject* o;
        CoroPin(GC& gc, GCObject* ob) : g(gc), o(ob) { g.addExternalRoot(o); }
        ~CoroPin() { g.removeExternalRoot(o); }
    };

    unordered_map<string, size_t> methodByTypeName_;
    size_t findMethod(const string& type, const string& method) {
        string key = type + "." + method;
        auto it = methodByTypeName_.find(key);
        if (it != methodByTypeName_.end()) return it->second;
        for (auto& [name, idx] : fnIndex_) {
            auto cc = name.find("::"); auto op = name.find('(');
            if (cc == string::npos || op == string::npos || op <= cc + 2) continue;
            if (classSimpleName(name.substr(0, cc)) == type && name.substr(cc + 2, op - cc - 2) == method) {
                methodByTypeName_[key] = idx; return idx;
            }
        }
        throw runtime_error("RegInterp: library method " + type + "." + method + " not found (does the program 'import threading;'?)");
    }
    Value callMethodOn(const Value& self, const string& type, const string& method, vector<Value> args) {
        args.insert(args.begin(), self);
        return call(prog_.functions[findMethod(type, method)], move(args));
    }
    static bool fieldByName(const Value& v, const char* name, Value& out) {
        if (v.type != VT::Struct || !v.obj) return false;
        auto* so = static_cast<StructObj*>(v.obj);
        Value* slot = nullptr;
        if (structSlot(so, name, slot)) { out = *slot; return true; }
        auto it = so->fields.find(name);
        if (it != so->fields.end()) { out = it->second; return true; }
        return false;
    }

    bool isResumable(const RFuncBC& fn) const {
        return hasFlag(fn.tableEntry.flags, MethodFlags::Async) || hasFlag(fn.tableEntry.flags, MethodFlags::Generator);
    }
    // Calling an async method: build its frame, run it to the first suspension, return its Task.
    // Calling an iterator method: build the frame and return it as the IEnumerator (nothing runs until MoveNext).
    Value startResumable(const RFuncBC& fn, vector<Value>&& args) {
        auto* co = gc_.make<CoroObj>();
        Value coV = Value::fromObj(co, VT::Struct);
        CoroPin pin(gc_, co);
        co->vm = this; co->fn = &fn;
        co->regs.assign(max<size_t>(fn.maxRegisters, args.size()), Value());
        for (size_t i = 0; i < args.size(); ++i) co->regs[i] = move(args[i]);
        co->isGen = hasFlag(fn.tableEntry.flags, MethodFlags::Generator);
        if (co->isGen) { co->typeName = "IEnumerator"; return coV; }
        co->typeName = "$Coro";
        co->task = newDefaultInstance("Task");
        Value task = co->task;
        resumeCoro(co);
        return task;
    }
    // Runs the frame until it finishes or suspends. For an async frame the Task is completed here.
    // For an iterator, an exception escaping the body is rethrown to the MoveNext caller.
    void resumeCoro(CoroObj* co) {
        if (co->done || co->running) return;
        CoroPin pin(gc_, co);
        co->running = true; co->suspended = false;
        if ((int)callStack_.size() >= maxCallDepth_) { co->running = false; throw runtime_error("call depth exceeded"); }
        callStack_.push_back({&co->fn->name, 0});
        RegView view{co->regs.data(), co->regs.size()};
        regFrames_.push_back(view);
        Value result, exc; bool threw = false; string what;
        try { result = exec(*co->fn, view, co, co->pc); }
        catch (GSException& e) { threw = true; exc = e.value; what = e.msg; }
        catch (const std::exception& e) { threw = true; exc = makeBuiltinException(inferExcTypeFromMessage(e.what()), e.what()); what = e.what(); }
        regFrames_.pop_back(); callStack_.pop_back();
        co->running = false;
        if (co->suspended && !threw) return;
        co->done = true;
        if (co->isGen) { if (threw) throw GSException(exc, what, captureTrace()); return; }
        Value task = co->task;
        if (threw) callMethodOn(task, "Task", "SetException", {exc});
        else       callMethodOn(task, "Task", "SetResult", {result});
    }
    // Await on a pending task: hand the Task a continuation that resumes this frame (on this isolate's run loop).
    void registerResume(CoroObj* co, const Value& task) {
        auto* clo = instantiateByName("$Delegate", false);
        Value cv = Value::fromObj(clo, VT::Struct);
        CoroPin pin(gc_, clo);
        clo->fields["$fn"] = makeString("$resume");
        auto* caps = gc_.make<ArrayObj>();
        caps->items.push_back(Value::fromObj(co, VT::Struct));
        clo->fields["$captures"] = Value::fromObj(caps, VT::Array);
        callMethodOn(task, "Task", "OnCompleted", {cv});
    }
    // MoveNext() of an iterator frame
    bool iteratorMoveNext(CoroObj* co) {
        if (co->done) return false;
        if (co->running) throw runtime_error("MoveNext() called on an iterator that is already running");
        co->current = Value::null_v();
        resumeCoro(co);
        return !co->done;
    }

    // ---------------------------------------------------------------- the run loop
    int64_t postTimer(const Value& fn, int64_t ms) {
        uint64_t id = timerSeq_++;
        timers_.push_back({gsrt::Clock::now() + std::chrono::milliseconds(ms < 0 ? 0 : ms), id, fn});
        std::push_heap(timers_.begin(), timers_.end(), [](const TimerEnt& a, const TimerEnt& b) { return a.due != b.due ? a.due > b.due : a.seq > b.seq; });
        return (int64_t)id;
    }
    void cancelTimer(int64_t id) {
        for (size_t i = 0; i < timers_.size(); ++i)
            if ((int64_t)timers_[i].seq == id) {
                timers_.erase(timers_.begin() + i);
                std::make_heap(timers_.begin(), timers_.end(), [](const TimerEnt& a, const TimerEnt& b) { return a.due != b.due ? a.due > b.due : a.seq > b.seq; });
                return;
            }
    }
    void runContinuation(const Value& f) {
        try { invokeCallable(f, {}); }
        catch (GSException& e) {
            fprintf(stderr, "Unhandled exception in a continuation: %s\n", e.what());
            for (size_t i = 0; i < e.trace.size() && i < 8; ++i) fprintf(stderr, "\tat %s\n", e.trace[i].c_str() + 3);
        }
        catch (const std::exception& e) { fprintf(stderr, "Unhandled error in a continuation: %s\n", e.what()); }
    }
    // One pass: due timers, then messages from other threads, then ready continuations. Returns how many ran.
    size_t pumpOnce() {
        size_t ran = 0;
        auto later = [](const TimerEnt& a, const TimerEnt& b) { return a.due != b.due ? a.due > b.due : a.seq > b.seq; };
        auto now = gsrt::Clock::now();
        while (!timers_.empty() && timers_.front().due <= now) {
            std::pop_heap(timers_.begin(), timers_.end(), later);
            localQ_.push_back(timers_.back().fn);
            timers_.pop_back();
        }
        gsrt::Job j;
        while (inbox_->tryPop(j)) { j(); ++ran; }
        size_t n = localQ_.size();
        while (n-- > 0 && !localQ_.empty()) {
            Value f = localQ_.front(); localQ_.pop_front();
            CoroPin* none = nullptr; (void)none;
            gc_.addExternalRoot(f.obj);
            runContinuation(f);
            gc_.removeExternalRoot(f.obj);
            ++ran;
        }
        return ran;
    }
    bool loopIdle() const {
        return localQ_.empty() && timers_.empty() && inbox_->empty() && inbox_->outstanding() == 0;
    }
    // Runs until nothing is queued, no timer is pending and no worker result is still expected.
    void runLoop() {
        for (;;) {
            if (pumpOnce() > 0) continue;
            if (loopIdle()) break;
            auto wait = std::chrono::milliseconds(50);
            if (!timers_.empty()) {
                auto d = std::chrono::duration_cast<std::chrono::milliseconds>(timers_.front().due - gsrt::Clock::now());
                wait = d.count() <= 0 ? std::chrono::milliseconds(0) : min(wait, d + std::chrono::milliseconds(1));
            }
            if (!localQ_.empty()) wait = std::chrono::milliseconds(0);
            inbox_->wait(wait);
        }
    }

    // ---------------------------------------------------------------- worker side
    // Built from a snapshot; see the second constructor.
    void runWorkerJob(const PacketP& fnPacket, int64_t taskId, RegInterp* home, shared_ptr<gsrt::Inbox> homeInbox) {
        int status = 1;
        PacketP result;
        try {
            Value f = unpack(*fnPacket);
            gc_.addExternalRoot(f.obj);
            Value r;
            try { r = invokeCallable(f, {}); } catch (...) { gc_.removeExternalRoot(f.obj); throw; }
            gc_.removeExternalRoot(f.obj);
            runLoop();                                                  // async code / timers used inside the job
            result = pack(r);
            publishAll();                                                // release: everything this task wrote becomes visible
        } catch (GSException& e) {
            status = 2;
            try { publishAll(); } catch (...) {}
            try { result = pack(e.value, false); } catch (...) { result = nullptr; }
            if (!result) { Value ev = makeBuiltinException("Exception", e.msg); result = pack(ev, false); }
        } catch (const std::exception& e) {
            status = 2;
            Value ev = makeBuiltinException(inferExcTypeFromMessage(e.what()), e.what());
            result = pack(ev, false);
        }
        homeInbox->post([home, taskId, status, result]() { home->completeRemote(taskId, status, result); });
        homeInbox->addOutstanding(-1);
    }
    // Runs on the home isolate's thread: publish a worker's result into the Task that is waiting for it.
    void completeRemote(int64_t taskId, int status, const PacketP& result) {
        auto it = pendingTasks_.find(taskId);
        if (it == pendingTasks_.end()) return;
        Value task = it->second;
        gc_.addExternalRoot(task.obj);
        pendingTasks_.erase(it);
        try {
            pullAll();                                                  // acquire: see what the worker published
            Value v = unpack(*result);
            gc_.addExternalRoot(v.obj);
            try {
                callMethodOn(task, "Task", status == 1 ? "SetResult" : "SetException", {v});
            } catch (...) { gc_.removeExternalRoot(v.obj); gc_.removeExternalRoot(task.obj); throw; }
            gc_.removeExternalRoot(v.obj);
        } catch (...) { gc_.removeExternalRoot(task.obj); throw; }
        gc_.removeExternalRoot(task.obj);
    }
    // Native.RunOnWorker(fn, task)
    void spawnOnWorker(const Value& fn, const Value& task) {
        PacketP pk = pack(fn);                                          // throws for non-transferable captures
        ensureSnapshot();
        int64_t id = nextTaskId_++;
        pendingTasks_[id] = task;
        inbox_->addOutstanding(1);
        auto snap = snapshot_; auto inbox = inbox_; RegInterp* home = this;
        string mdir = moduleSearchDir_, proot = projectRoot_; bool jit = jitEnabled_;
        u::enable_multithreading();                                     // the allocator takes its lock from now on
        bool ok = gsrt::pool().trySubmit([snap, inbox, home, id, pk, mdir, proot, jit]() {
            thread_local unique_ptr<RegInterp> iso;
            if (!iso) {
                iso.reset(new RegInterp(snap, mdir, proot));
                iso->setJitEnabled(jit);
            }
            iso->runWorkerJob(pk, id, home, inbox);
        });
        if (!ok) {
            pendingTasks_.erase(id);
            inbox_->addOutstanding(-1);
            throw runtime_error("the thread pool is full or shut down: cannot start another task");
        }
    }
    // Worker-isolate constructor (see the class's public constructors).
    RegInterp(shared_ptr<const RProgBC> snap, string moduleDir, string projectRoot)
        : prog_(*snap), moduleSearchDir_(move(moduleDir)), projectRoot_(move(projectRoot)) {
        isWorker_ = true; snapshot_ = snap; isolateId_ = ++isolateCounter_;
        regStack_.resize(kWorkerRegStack);
        regFrames_.reserve((size_t)maxCallDepth_ + 8);
        callStack_.reserve((size_t)maxCallDepth_ + 8);
        gc_.setRootMarker([this]() {
            for (RegView frame : regFrames_)
                for (size_t i = 0; i < frame.size(); ++i) gc_.markValue(frame[i]);
            for (auto& [k, v] : staticFields_) gc_.markValue(v);
            gc_.markValue(lastResult_);
            gc_.markValue(pendingException_);
            markThreadRoots();
        });
        gc_.setAutoCollect(false);
        for (size_t i = 0; i < prog_.functions.size(); ++i) fnIndex_[prog_.functions[i].name] = i;
        for (auto& ct : prog_.classTable) classByRef_[ct.classRef] = &ct;
        for (auto& name : {"ArithmeticException", "NullReferenceException", "IndexOutOfBoundsException", "NumberFormatException"})
            registerNativeBase(mangleNamespaceClass("", name), mangleNamespaceClass("", "Exception"));
        registerNativeBase(mangleNamespaceClass("", "DivisionByZeroException"), mangleNamespaceClass("", "ArithmeticException"));
        registerNativeMethod(mangleNamespaceClass("", "System"), "HashOf", [](vector<Value>& args) -> Value {
            return Value::fromInt(args.empty() ? 0 : valueHash(args[0]));
        });
        registerNativeDictionaryMethods();
        registerThreadingNatives();
        gc_.setAutoCollect(true);
        auto sit = fnIndex_.find("$staticInit()V");                      // statics are per isolate
        if (sit != fnIndex_.end()) call(prog_.functions[sit->second], {});
    }
    static constexpr size_t kWorkerRegStack = 1u << 16;

    // ---------------------------------------------------------------- threading.Native
    void registerThreadingNatives() {
        string nat = mangleNamespaceClass("", "Native");
        registerNativeMethod(nat, "Post", [this](vector<Value>& a) -> Value { localQ_.push_back(a.at(0)); return Value::null_v(); });
        registerNativeMethod(nat, "PostDelayed", [this](vector<Value>& a) -> Value { return Value::fromLong(postTimer(a.at(0), toInt(a.at(1)))); });
        registerNativeMethod(nat, "CancelTimer", [this](vector<Value>& a) -> Value { cancelTimer(toInt(a.at(0))); return Value::null_v(); });
        registerNativeMethod(nat, "RunOnWorker", [this](vector<Value>& a) -> Value { spawnOnWorker(a.at(0), a.at(1)); return Value::null_v(); });
        registerNativeMethod(nat, "Pump", [this](vector<Value>&) -> Value { return Value::fromInt((int32_t)pumpOnce()); });
        registerNativeMethod(nat, "RunLoop", [this](vector<Value>&) -> Value { runLoop(); return Value::null_v(); });
        registerNativeMethod(nat, "NewFlag", [](vector<Value>&) -> Value { return Value::fromLong(gsrt::flags().create()); });
        registerNativeMethod(nat, "SetFlag", [](vector<Value>& a) -> Value { gsrt::flags().set(toInt(a.at(0))); return Value::null_v(); });
        registerNativeMethod(nat, "GetFlag", [](vector<Value>& a) -> Value { return Value::fromBool(gsrt::flags().get(toInt(a.at(0)))); });
        registerNativeMethod(nat, "NowMs", [](vector<Value>&) -> Value {
            return Value::fromLong(std::chrono::duration_cast<std::chrono::milliseconds>(gsrt::Clock::now().time_since_epoch()).count());
        });
        registerNativeMethod(nat, "Sleep", [](vector<Value>& a) -> Value {
            std::this_thread::sleep_for(std::chrono::milliseconds(max<int64_t>(0, toInt(a.at(0))))); return Value::null_v();
        });
        registerNativeMethod(nat, "ThreadId", [this](vector<Value>&) -> Value { return Value::fromInt((int32_t)isolateId_); });
        registerNativeMethod(nat, "IsWorker", [this](vector<Value>&) -> Value { return Value::fromBool(isWorker_); });
        registerNativeMethod(nat, "WorkerCount", [](vector<Value>&) -> Value { return Value::fromInt((int32_t)gsrt::pool().workerCount()); });
        string en = mangleNamespaceClass("", "IEnumerator");
        registerNativeMethod(en, "MoveNext", [this](vector<Value>& a) -> Value {
            if (a.empty() || a[0].type != VT::Struct || !a[0].obj) throw runtime_error("MoveNext on a null iterator");
            return Value::fromBool(iteratorMoveNext(static_cast<CoroObj*>(a[0].obj)));
        });
        registerNativeMethod(en, "GetCurrent", [](vector<Value>& a) -> Value {
            if (a.empty() || a[0].type != VT::Struct || !a[0].obj) throw runtime_error("Current on a null iterator");
            return static_cast<CoroObj*>(a[0].obj)->current;
        });
    }


    // ---------------------------------------------------------------- shared objects: replicas and synchronisation
    struct Replica { GCObject* obj; shared_ptr<SCell> cell; shared_ptr<const SContent> base; uint64_t ver; };
    unordered_map<SCell*, Replica>   repByCell_;
    unordered_map<GCObject*, SCell*> cellByObj_;
    vector<SCell*> pendingPull_;
    bool freeHookSet_ = false;

    void installFreeHook() {
        if (freeHookSet_) return;
        freeHookSet_ = true;
        gc_.setFreeHook([this](GCObject* o) {
            auto it = cellByObj_.find(o);
            if (it == cellByObj_.end()) return;
            repByCell_.erase(it->second);
            cellByObj_.erase(it);
        });
    }
    static bool isClosureLike(const string& t) { return t == "$Delegate"; }

    // make `o` a shared object (registers a replica; the contents are published by publishGraph)
    shared_ptr<SCell> shareObject(GCObject* o) {
        auto it = cellByObj_.find(o);
        if (it != cellByObj_.end()) return repByCell_.at(it->second).cell;
        installFreeHook();
        auto cell = make_shared<SCell>();
        if (auto* ao = dynamic_cast<ArrayObj*>(o)) { (void)ao; cell->kind = 2; }
        else if (auto* so = dynamic_cast<StructObj*>(o)) {
            if (so->nativePayload || so->nativeRef)
                throw runtime_error("a '" + so->typeName + "' wraps a native engine object and cannot be shared between threads");
            cell->kind = so->asDictObjOrNull() ? 3 : 1;
            cell->typeName = so->typeName; cell->isValue = so->isValueType;
        } else throw runtime_error("this kind of object cannot be shared between threads");
        repByCell_[cell.get()] = Replica{o, cell, nullptr, 0};
        cellByObj_[o] = cell.get();
        gc_.watch(o);
        return cell;
    }
    SVal toSVal(const Value& v) {
        SVal s;
        switch (v.type) {
            case VT::Null: return s;
            case VT::Boolean: case VT::Bool: case VT::Byte: case VT::Char: case VT::Short: case VT::Int:
            case VT::Long: case VT::UInt: case VT::UInt64: case VT::Float: case VT::Double: case VT::Number:
                s.kind = 1; s.vt = v.type; s.bits = v.u8; return s;
            case VT::String: case VT::CString: s.kind = 2; s.vt = v.type; s.s = v.auxStr(); return s;
            case VT::Callable: s.kind = 4; s.s = v.auxStr(); return s;
            case VT::Array: case VT::Struct:
                if (!v.obj) return s;
                if (v.type == VT::Struct) {
                    auto* so = static_cast<StructObj*>(v.obj);
                    if (so->typeName == "$Coro" || so->typeName == "IEnumerator")
                        throw runtime_error("an iterator/coroutine frame cannot be stored in shared data");
                }
                s.kind = 3; s.cell = shareObject(v.obj); return s;
            default:
                throw runtime_error(string("a value of type '") + v.typeName() + "' cannot be stored in shared data");
        }
    }
    // the local state of a replica's object as plain data (new local objects it references become shared on the way)
    SContent snapshotLocal(GCObject* o) {
        SContent c;
        if (auto* ao = dynamic_cast<ArrayObj*>(o)) {
            c.slots.reserve(ao->items.size());
            for (size_t i = 0; i < ao->items.size(); ++i) c.slots.push_back(toSVal(ao->items[i]));
            return c;
        }
        auto* so = static_cast<StructObj*>(o);
        if (DictObj* d = so->asDictObjOrNull()) {
            for (uint32_t i = 0; i < d->table.capacity; ++i) {
                DictEntry& e = d->table.entries[i];
                if (e.state != GSDICT_OCCUPIED) continue;
                c.slots.push_back(toSVal(e.key)); c.slots.push_back(toSVal(e.value));
            }
            return c;
        }
        c.slots.reserve(so->slots.size());
        for (auto& sv : so->slots) c.slots.push_back(toSVal(sv));
        for (auto& [k, fv] : so->fields) c.fields.emplace_back(k, toSVal(fv));
        sort(c.fields.begin(), c.fields.end(), [](const pair<string, SVal>& a, const pair<string, SVal>& b) { return a.first < b.first; });
        return c;
    }
    static bool sameContent(const SContent& a, const SContent& b) {
        if (a.slots.size() != b.slots.size() || a.fields.size() != b.fields.size()) return false;
        for (size_t i = 0; i < a.slots.size(); ++i) if (a.slots[i] != b.slots[i]) return false;
        for (size_t i = 0; i < a.fields.size(); ++i) if (a.fields[i].first != b.fields[i].first || a.fields[i].second != b.fields[i].second) return false;
        return true;
    }
    // 3-way merge of two derived versions of `base`: take `mine` wherever it differs from `base`, else `theirs`
    static SContent mergeContent(const SContent* base, const SContent& mine, const SContent& theirs, bool wholesale) {
        if (!base || wholesale || mine.slots.size() != base->slots.size() || theirs.slots.size() != base->slots.size()) return mine;
        SContent out = theirs;
        for (size_t i = 0; i < mine.slots.size(); ++i) if (mine.slots[i] != base->slots[i]) out.slots[i] = mine.slots[i];
        auto find = [](const vector<pair<string, SVal>>& v, const string& k) -> const SVal* {
            for (auto& e : v) if (e.first == k) return &e.second; return nullptr; };
        for (auto& [k, mv] : mine.fields) {
            const SVal* bv = find(base->fields, k);
            if (bv && *bv == mv) continue;
            bool done = false;
            for (auto& e : out.fields) if (e.first == k) { e.second = mv; done = true; }
            if (!done) out.fields.emplace_back(k, mv);
        }
        sort(out.fields.begin(), out.fields.end(), [](const pair<string, SVal>& a, const pair<string, SVal>& b) { return a.first < b.first; });
        return out;
    }

    // publish one replica's local changes; returns the cells it references (for graph traversal)
    void publishReplica(Replica& rep, vector<SCell*>& refs) {
        SContent local = snapshotLocal(rep.obj);
        for (auto& sv : local.slots) if (sv.kind == 3) refs.push_back(sv.cell.get());
        for (auto& f : local.fields) if (f.second.kind == 3) refs.push_back(f.second.cell.get());
        SCell& c = *rep.cell;
        if (rep.base && sameContent(local, *rep.base)) return;               // nothing changed here since the last sync
        std::lock_guard<std::mutex> lk(c.dm);
        auto cur = c.content;
        if (!cur) c.content = make_shared<const SContent>(move(local));
        else if (cur == rep.base) c.content = make_shared<const SContent>(move(local));
        else c.content = make_shared<const SContent>(mergeContent(rep.base.get(), local, *cur, c.kind == 3));
        c.version.fetch_add(1);
        rep.base = c.content; rep.ver = c.version.load();
    }
    // publish `root` and every shared object reachable from it
    void publishGraph(SCell* root) {
        unordered_set<SCell*> seen;
        vector<SCell*> work{root};
        while (!work.empty()) {
            SCell* c = work.back(); work.pop_back();
            if (!seen.insert(c).second) continue;
            auto it = repByCell_.find(c);
            if (it == repByCell_.end()) continue;                               // not visible in this isolate
            vector<SCell*> refs;
            publishReplica(it->second, refs);
            for (SCell* r : refs) work.push_back(r);
        }
    }
    void publishAll() {
        vector<SCell*> all; all.reserve(repByCell_.size());
        for (auto& [c, rep] : repByCell_) { (void)rep; all.push_back(c); }
        for (SCell* c : all) { auto it = repByCell_.find(c); if (it != repByCell_.end()) { vector<SCell*> refs; publishReplica(it->second, refs); } }
        drainPullIfAny();
    }

    // the local object that replicates `cell` (created as an empty shell; drainPull() fills it)
    Value localFor(const shared_ptr<SCell>& cell) {
        auto it = repByCell_.find(cell.get());
        if (it != repByCell_.end()) return valueOf(it->second);
        installFreeHook();
        GCObject* o;
        if (cell->kind == 2) o = gc_.make<ArrayObj>();
        else {
            StructObj* so = instantiateByName(cell->typeName, cell->kind == 3);
            so->isValueType = cell->isValue;
            o = so;
        }
        repByCell_[cell.get()] = Replica{o, cell, nullptr, 0};
        cellByObj_[o] = cell.get();
        gc_.watch(o);
        pendingPull_.push_back(cell.get());
        return valueOf(repByCell_[cell.get()]);
    }
    static Value valueOf(const Replica& r) {
        return Value::fromObj(r.obj, r.cell->kind == 2 ? VT::Array : VT::Struct);
    }
    Value fromSVal(const SVal& s) {
        switch (s.kind) {
            case 1: { Value v; v.type = s.vt; v.u8 = s.bits; return v; }
            case 2: return s.vt == VT::CString ? Value::fromCStringOwned(s.s) : makeString(s.s);
            case 3: return localFor(s.cell);
            case 4: return Value::makeCallable(s.s);
            default: return Value::null_v();
        }
    }
    // bring one replica up to the cell's latest version, keeping local changes that were not published yet
    void pullReplica(Replica& rep) {
        SCell& c = *rep.cell;
        if (c.version.load() == rep.ver && rep.base) return;
        shared_ptr<const SContent> cur;
        uint64_t ver;
        { std::lock_guard<std::mutex> lk(c.dm); cur = c.content; ver = c.version.load(); }
        if (!cur) return;                                                       // not published yet
        SContent mine;
        bool haveMine = false;
        if (rep.base) { mine = snapshotLocal(rep.obj); haveMine = !sameContent(mine, *rep.base); }
        SContent target = haveMine ? mergeContent(rep.base.get(), mine, *cur, c.kind == 3) : *cur;
        applyContent(rep.obj, c.kind, target);
        rep.base = cur; rep.ver = ver;
    }
    void applyContent(GCObject* o, uint8_t kind, const SContent& c) {
        if (kind == 2) {
            auto* ao = static_cast<ArrayObj*>(o);
            ao->items.resize(c.slots.size());
            for (size_t i = 0; i < c.slots.size(); ++i) ao->items[i] = fromSVal(c.slots[i]);
            return;
        }
        auto* so = static_cast<StructObj*>(o);
        if (kind == 3) {
            DictObj* d = static_cast<DictObj*>(so);
            gsdictFree(d->table);
            for (size_t i = 0; i + 1 < c.slots.size(); i += 2)
                gsdictSet(d->table, fromSVal(c.slots[i]), fromSVal(c.slots[i + 1]), DictHashFn{this}, DictEqFn{this});
            return;
        }
        so->slots.resize(c.slots.size());
        for (size_t i = 0; i < c.slots.size(); ++i) so->slots[i] = fromSVal(c.slots[i]);
        so->fields.clear();
        for (auto& [k, v] : c.fields) so->fields[k] = fromSVal(v);
    }
    void drainPull() {
        while (!pendingPull_.empty()) {
            SCell* c = pendingPull_.back(); pendingPull_.pop_back();
            auto it = repByCell_.find(c);
            if (it != repByCell_.end()) pullReplica(it->second);
        }
    }
    void drainPullIfAny() { NoGC g(gc_); drainPull(); }
    void pullAll() {
        NoGC guard(gc_);                                                        // shells being filled are not rooted
        vector<SCell*> all; all.reserve(repByCell_.size());
        for (auto& [c, rep] : repByCell_) { (void)rep; all.push_back(c); }
        for (SCell* c : all) { auto it = repByCell_.find(c); if (it != repByCell_.end()) pullReplica(it->second); }
        drainPull();
    }

    // ---------------------------------------------------------------- lock(x)
    GCObject* lockTarget(const Value& v) {
        if (v.type == VT::Null || ((v.type == VT::Struct || v.type == VT::Array) && !v.obj))
            throw GSException(makeBuiltinException("NullReferenceException", "lock on a null object"), "NullReferenceException: lock on a null object", captureTrace());
        if ((v.type != VT::Struct && v.type != VT::Array) || !v.obj)
            throw runtime_error("lock() needs an object (class instance, array, dictionary), not a number or string");
        return v.obj;
    }
    void lockEnter(const Value& v) {
        GCObject* o = lockTarget(v);
        shared_ptr<SCell> cell;
        { NoGC g(gc_); cell = shareObject(o); publishGraph(cell.get()); }
        cell->monitor.lock();                       // blocks this thread only; other isolates keep running
        pullAll();
    }
    void lockExit(const Value& v) {
        GCObject* o = lockTarget(v);
        auto it = cellByObj_.find(o);
        if (it == cellByObj_.end()) return;
        auto rit = repByCell_.find(it->second);
        if (rit == repByCell_.end()) return;
        shared_ptr<SCell> cell = rit->second.cell;
        { NoGC g(gc_); publishGraph(cell.get()); }
        cell->monitor.unlock();
    }
