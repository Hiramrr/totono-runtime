#include "VisualState.h"
#include <map>
#include <set>
#include <cassert>
#include <cstddef>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <new>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>
#include <squirrel.h>
#include "../../third_party/squirrel2/squirrel/sqvm.h"
#include "../../third_party/squirrel2/squirrel/sqstate.h"
#include "../../third_party/squirrel2/squirrel/sqstring.h"
#include "../../third_party/squirrel2/squirrel/sqtable.h"
#include "../../third_party/squirrel2/squirrel/sqarray.h"
#include "../../third_party/squirrel2/squirrel/sqfuncproto.h"
#include "../../third_party/squirrel2/squirrel/sqclosure.h"
#include "../../third_party/squirrel2/squirrel/sqclass.h"

void *tn_file_typetag();
void tn_snapshot_file_write(HSQUIRRELVM vm, const char *name, const uint8_t *bytes, size_t size);
std::vector<uint8_t> tn_snapshot_file_read(HSQUIRRELVM vm, const char *name, size_t size);
size_t tn_snapshot_file_remaining(HSQUIRRELVM vm, const char *name);
namespace {
constexpr size_t limit = 64 * 1024 * 1024;
constexpr uint32_t maxNodes = 100000;
enum Kind : uint8_t { nullValue, boolean, integer, number, string, table, array, closure, thread, native, rootTable, weak, classValue, instance, classAlias };

struct Writer {
    const void *sourceRoot = nullptr;
    std::unordered_map<const void *, SQObjectPtr> classNames;
    std::unordered_map<const void *, SQObjectPtr> nativeNames;
    std::vector<uint8_t> bytes;
    std::vector<SQObjectPtr> nodes;
    std::unordered_map<const void *, uint32_t> ids;
    void byte(uint8_t v) { if (bytes.size() == limit) throw std::runtime_error("Graph exceeds 64 MiB"); bytes.push_back(v); }
    void word(uint32_t v) { for (int i = 0; i < 4; ++i) byte(uint8_t(v >> (8 * i))); }
    void wide(uint64_t v) { for (int i = 0; i < 8; ++i) byte(uint8_t(v >> (8 * i))); }
    void value(const SQObjectPtr &v) {
        if (type(v) == OT_TABLE && sourceRoot == _table(v)) { byte(rootTable); return; }
        if (type(v) == OT_INSTANCE && _instance(v)->_class->_typetag == tn_file_typetag()) { byte(nullValue); return; }
        switch (type(v)) {
        case OT_NULL: byte(nullValue); return;
        case OT_BOOL: byte(boolean); byte(_integer(v) != 0); return;
        case OT_INTEGER: byte(integer); wide(uint64_t(_integer(v))); return;
        case OT_FLOAT: {
            byte(number); double n = _float(v); uint64_t bits; memcpy(&bits, &n, 8); wide(bits); return;
        }
        case OT_STRING: {
            byte(string); auto n = _string(v)->_len;
            if (n < 0 || n > 1 << 20 || bytes.size() + size_t(n) + 4 > limit) throw std::runtime_error("Invalid graph string");
            word(uint32_t(n)); bytes.insert(bytes.end(), _stringval(v), _stringval(v) + n); return;
        }
        case OT_NATIVECLOSURE: {
            auto name = _nativeclosure(v)->_name;
            auto found = nativeNames.find(_nativeclosure(v));
            if (found != nativeNames.end()) name = found->second;
            if (type(name) != OT_STRING) throw std::runtime_error("Unnamed native closure in graph");
            byte(native); value(name); return;
        }
        case OT_WEAKREF: byte(weak); value(SQObjectPtr(_weakref(v)->_obj)); return;
        case OT_TABLE: case OT_ARRAY: case OT_CLOSURE: case OT_THREAD: case OT_CLASS: case OT_INSTANCE: {
            byte(type(v) == OT_TABLE ? table : type(v) == OT_ARRAY ? array : type(v) == OT_CLOSURE ? closure :
                type(v) == OT_THREAD ? thread : type(v) == OT_CLASS ?
                (classNames.count(_class(v)) ? classAlias : classValue) : instance);
            const void *pointer = _refcounted(v);
            auto it = ids.find(pointer);
            if (it == ids.end()) {
                if (nodes.size() == maxNodes) throw std::runtime_error("Too many graph nodes");
                uint32_t id = uint32_t(nodes.size()); ids.emplace(pointer, id); nodes.push_back(v); word(id);
            } else word(it->second);
            return;
        }
        default: throw std::runtime_error("Unsupported graph value type " + std::to_string(type(v)));
        }
    }
};

struct Reader {
    const std::vector<uint8_t> &bytes;
    size_t at = 0;
    size_t allocated = 0;
    std::vector<SQObjectPtr> nodes;
    std::vector<uint32_t> tableCounts;
    std::vector<uint32_t> classMembers;
    std::vector<uint32_t> instanceClasses;
    std::vector<bool> aliases;
    const std::vector<std::pair<uint32_t, SQObjectPtr>> *recreated = nullptr;
    SQVM *vm;
    Reader(const std::vector<uint8_t> &data, SQVM *target,
           const std::vector<std::pair<uint32_t, SQObjectPtr>> *instances = nullptr)
        : bytes(data), vm(target), recreated(instances) {}
    uint8_t byte() { if (at == bytes.size()) throw std::runtime_error("Truncated graph"); return bytes[at++]; }
    uint32_t word() { uint32_t v = 0; for (int i = 0; i < 4; ++i) v |= uint32_t(byte()) << (8 * i); return v; }
    uint64_t wide() { uint64_t v = 0; for (int i = 0; i < 8; ++i) v |= uint64_t(byte()) << (8 * i); return v; }
    SQObjectPtr value(int depth = 0) {
        if (depth > 64) throw std::runtime_error("Graph value nesting too deep");
        switch (byte()) {
        case nullValue: return SQObjectPtr();
        case boolean: { auto v = byte(); if (v > 1) throw std::runtime_error("Invalid graph boolean"); return SQObjectPtr(v != 0); }
        case integer: {
            auto bits = wide(); int64_t n; memcpy(&n, &bits, 8); return SQObjectPtr(SQInteger(n));
        }
        case number: {
            auto bits = wide(); double n; memcpy(&n, &bits, 8); return SQObjectPtr(SQFloat(n));
        }
        case string: {
            auto n = word();
            if (n > 1 << 20 || n > bytes.size() - at) throw std::runtime_error("Invalid graph string");
            auto result = SQObjectPtr(SQString::Create(vm->_sharedstate, (const char *)bytes.data() + at, n));
            at += n; return result;
        }
        case native: {
            auto name = value(depth + 1); SQObjectPtr result;
            if (type(name) != OT_STRING || !_table(vm->_roottable)->Get(name, result) ||
                type(result) != OT_NATIVECLOSURE)
                throw std::runtime_error("Native closure missing from target VM");
            return result;
        }
        case rootTable: return vm->_roottable;
        case weak: {
            auto object = value(depth + 1);
            if (type(object) == OT_NULL) return SQObjectPtr();
            if (!ISREFCOUNTED(type(object))) throw std::runtime_error("Invalid weak reference target");
            return SQObjectPtr(_refcounted(object)->GetWeakRef(type(object)));
        }
        case table: case array: case closure: case thread: case classValue: case instance: case classAlias: {
            auto kind = bytes[at - 1]; auto id = word();
            if (id >= nodes.size() || (kind == table && type(nodes[id]) != OT_TABLE) ||
                (kind == array && type(nodes[id]) != OT_ARRAY) ||
                (kind == closure && type(nodes[id]) != OT_CLOSURE) ||
                (kind == thread && type(nodes[id]) != OT_THREAD) ||
                ((kind == classValue || kind == classAlias) && type(nodes[id]) != OT_CLASS) ||
                (kind == instance && type(nodes[id]) != OT_INSTANCE)) throw std::runtime_error("Invalid graph reference");
            return nodes[id];
        }
        default: throw std::runtime_error("Invalid graph type");
        }
    }
};

void primitive(Writer &out, const SQObjectPtr &v) {
    if (type(v) != OT_NULL && type(v) != OT_BOOL && type(v) != OT_INTEGER &&
        type(v) != OT_FLOAT && type(v) != OT_STRING) throw std::runtime_error("Unsupported function constant");
    out.value(v);
}
SQObjectPtr primitive(Reader &in) {
    auto v = in.value();
    if (type(v) != OT_NULL && type(v) != OT_BOOL && type(v) != OT_INTEGER &&
        type(v) != OT_FLOAT && type(v) != OT_STRING) throw std::runtime_error("Invalid function constant");
    return v;
}
uint32_t bounded(SQInteger n) {
    if (n < 0 || n > 100000) throw std::runtime_error("Function field count out of range");
    return uint32_t(n);
}
void writeProto(Writer &out, SQFunctionProto *f, int depth) {
    if (depth > 64) throw std::runtime_error("Function nesting too deep");
    primitive(out, f->_sourcename); primitive(out, f->_name);
    const SQInteger counts[] = {f->_ninstructions, f->_nliterals, f->_nparameters, f->_nfunctions,
        f->_noutervalues, f->_nlineinfos, f->_nlocalvarinfos, f->_ndefaultparams};
    for (auto n : counts) out.word(bounded(n));
    if (!f->_ninstructions || f->_stacksize < 0 || f->_stacksize > 255)
        throw std::runtime_error("Invalid function size");
    out.word(uint32_t(f->_stacksize)); out.byte(f->_bgenerator); out.byte(f->_varparams);
    for (SQInteger i = 0; i < f->_ninstructions; ++i) {
        auto &op = f->_instructions[i];
        out.word(uint32_t(op._arg1)); out.byte(op.op); out.byte(op._arg0); out.byte(op._arg2); out.byte(op._arg3);
    }
    for (SQInteger i = 0; i < f->_nliterals; ++i) primitive(out, f->_literals[i]);
    for (SQInteger i = 0; i < f->_nparameters; ++i) primitive(out, f->_parameters[i]);
    for (SQInteger i = 0; i < f->_nfunctions; ++i) {
        if (type(f->_functions[i]) != OT_FUNCPROTO) throw std::runtime_error("Invalid child function");
        writeProto(out, _funcproto(f->_functions[i]), depth + 1);
    }
    for (SQInteger i = 0; i < f->_noutervalues; ++i) {
        auto &v = f->_outervalues[i];
        if (v._type < otLOCAL || v._type > otOUTER) throw std::runtime_error("Invalid outer type");
        out.byte(v._type); primitive(out, v._name); primitive(out, v._src);
    }
    for (SQInteger i = 0; i < f->_nlineinfos; ++i) {
        out.wide(uint64_t(f->_lineinfos[i]._line)); out.wide(uint64_t(f->_lineinfos[i]._op));
    }
    for (SQInteger i = 0; i < f->_nlocalvarinfos; ++i) {
        auto &v = f->_localvarinfos[i];
        primitive(out, v._name); out.wide(v._start_op); out.wide(v._end_op); out.wide(v._pos);
    }
    for (SQInteger i = 0; i < f->_ndefaultparams; ++i) out.wide(uint64_t(f->_defaultparams[i]));
}
SQObjectPtr readProto(Reader &in, int depth) {
    if (depth > 64) throw std::runtime_error("Function nesting too deep");
    auto source = primitive(in), name = primitive(in);
    uint32_t c[8];
    uint64_t allocation = sizeof(SQFunctionProto);
    const size_t elementSizes[] = {sizeof(SQInstruction), sizeof(SQObjectPtr), sizeof(SQObjectPtr),
        sizeof(SQObjectPtr), sizeof(SQOuterVar), sizeof(SQLineInfo), sizeof(SQLocalVarInfo), sizeof(SQInteger)};
    for (int i = 0; i < 8; ++i) {
        c[i] = in.word();
        if (c[i] > 100000) throw std::runtime_error("Function field count out of range");
        allocation += uint64_t(c[i]) * elementSizes[i];
    }
    if (!c[0] || allocation > limit - in.allocated) throw std::runtime_error("Invalid function allocation");
    in.allocated += allocation;
    auto stacksize = in.word();
    auto generator = in.byte(), varparams = in.byte();
    if (stacksize > 255 || generator > 1 || varparams > 1) throw std::runtime_error("Invalid function flags");
    SQObjectPtr result(SQFunctionProto::Create(c[0], c[1], c[2], c[3], c[4], c[5], c[6], c[7]));
    auto *f = _funcproto(result);
    f->_sourcename = source; f->_name = name;
    f->_stacksize = stacksize; f->_bgenerator = generator; f->_varparams = varparams;
    for (uint32_t i = 0; i < c[0]; ++i) {
        auto &op = f->_instructions[i];
        op._arg1 = int32_t(in.word()); op.op = in.byte(); op._arg0 = in.byte(); op._arg2 = in.byte(); op._arg3 = in.byte();
    }
    for (uint32_t i = 0; i < c[1]; ++i) f->_literals[i] = primitive(in);
    for (uint32_t i = 0; i < c[2]; ++i) f->_parameters[i] = primitive(in);
    for (uint32_t i = 0; i < c[3]; ++i) f->_functions[i] = readProto(in, depth + 1);
    for (uint32_t i = 0; i < c[4]; ++i) {
        auto t = in.byte(); if (t > otOUTER) throw std::runtime_error("Invalid outer type");
        auto n = primitive(in), s = primitive(in);
        f->_outervalues[i] = SQOuterVar(n, s, SQOuterType(t));
    }
    for (uint32_t i = 0; i < c[5]; ++i) {
        f->_lineinfos[i]._line = SQInteger(in.wide()); f->_lineinfos[i]._op = SQInteger(in.wide());
    }
    for (uint32_t i = 0; i < c[6]; ++i) {
        auto &v = f->_localvarinfos[i];
        v._name = primitive(in); v._start_op = in.wide(); v._end_op = in.wide(); v._pos = in.wide();
    }
    for (uint32_t i = 0; i < c[7]; ++i) f->_defaultparams[i] = SQInteger(in.wide());
    return result;
}
}


struct ThreadView { SQInteger top, base, target, frames; SQBool root; SQInteger traps; SQVM::VarArgs vargs; };
// A running thread whose top frame is the native SerializeRootTable call is saved as if it had
// suspended right after that CALL: native frame popped, result register nulled on wakeup.
static ThreadView threadView(SQVM *t) {
    if (t->_suspended) {
        if (t->_top < 0 || t->_top > 100000 || t->_callsstacksize < 1 || t->_callsstacksize > 10000)
            throw std::runtime_error("Only bounded suspended threads can be saved");
        return {t->_top, t->_stackbase, t->_suspended_target, t->_callsstacksize, t->_suspended_root, t->_suspended_traps, t->_suspend_varargs};
    }
    auto frames = t->_callsstacksize;
    if (frames < 2 || frames > 10000 || type(t->_callsstack[frames - 1]._closure) != OT_NATIVECLOSURE ||
        type(t->_callsstack[frames - 2]._closure) != OT_CLOSURE || t->_callsstack[frames - 2]._generator)
        throw std::runtime_error("Only bounded suspended threads can be saved");
    auto &native = t->_callsstack[frames - 1];
    auto &caller = t->_callsstack[frames - 2];
    auto *f = _funcproto(_closure(caller._closure)->_function);
    auto ip = caller._ip - f->_instructions;
    if (ip < 1 || ip > f->_ninstructions || caller._ip[-1].op != _OP_CALL)
        throw std::runtime_error("Running thread is not inside a script call");
    SQInteger base = t->_stackbase - native._prevstkbase, top = base + native._prevtop;
    if (base < 0 || top < base || top > t->_top)
        throw std::runtime_error("Invalid running thread stack");
    return {top, base, caller._ip[-1]._arg0, frames - 1, caller._root, SQInteger(t->_etraps.size()), caller._vargs};
}

// Port graph encoding is independent of Windows' 32-bit object layout.
std::vector<uint8_t> tn_graph_write(const SQObjectPtr &root,
    std::vector<std::pair<uint32_t, SQObjectPtr>> *instances = nullptr, const void *sourceRoot = nullptr) {
    Writer scan;
    scan.sourceRoot = sourceRoot ? sourceRoot : type(root) == OT_THREAD ? _table(_thread(root)->_roottable) : nullptr;
    if (instances && type(root) == OT_TABLE) {
        SQObjectPtr position, key, value;
        SQInteger next;
        while ((next = _table(root)->Next(true, position, key, value)) != -1) {
            if (type(key) == OT_STRING && type(value) == OT_CLASS)
                scan.classNames.emplace(_class(value), key);
            if (type(key) == OT_STRING && type(value) == OT_NATIVECLOSURE)
                scan.nativeNames.emplace(_nativeclosure(value), key);
            position = next;
        }
    }
    scan.value(root);
    for (size_t i = 0; i < scan.nodes.size(); ++i) {
        SQObjectPtr node = scan.nodes[i];
        if (type(node) == OT_ARRAY) {
            auto *a = _array(node);
            for (SQInteger j = 0; j < a->Size(); ++j) scan.value(a->_values[j]);
        } else if (type(node) == OT_CLOSURE) {
            auto *c = _closure(node);
            scan.value(c->_env);
            for (SQUnsignedInteger j = 0; j < c->_outervalues.size(); ++j) scan.value(c->_outervalues[j]);
            for (SQUnsignedInteger j = 0; j < c->_defaultparams.size(); ++j) scan.value(c->_defaultparams[j]);
        } else if (type(node) == OT_THREAD) {
            auto *t = _thread(node);
            auto view = threadView(t);
            for (SQInteger j = 0; j < view.top; ++j) scan.value(t->_stack[j]);
            for (SQUnsignedInteger j = 0; j < t->_vargsstack.size(); ++j) scan.value(t->_vargsstack[j]);
            for (SQInteger j = 0; j < view.frames; ++j) {
                if (type(t->_callsstack[j]._closure) != OT_CLOSURE || t->_callsstack[j]._generator)
                    throw std::runtime_error("Unsupported thread frame");
                scan.value(t->_callsstack[j]._closure);
            }
        } else if (type(node) == OT_CLASS) {
            auto *c = _class(node);
            if (scan.classNames.count(c)) continue;
            if (c->_typetag || c->_hook || c->_udsize) throw std::runtime_error("Native classes need a recreate callback");
            if (c->_base) scan.value(SQObjectPtr(c->_base));
            scan.value(SQObjectPtr(c->_members)); scan.value(c->_attributes);
            for (SQUnsignedInteger j = 0; j < c->_defaultvalues.size(); ++j) {
                scan.value(c->_defaultvalues[j].val); scan.value(c->_defaultvalues[j].attrs);
            }
            for (SQUnsignedInteger j = 0; j < c->_methods.size(); ++j) {
                scan.value(c->_methods[j].val); scan.value(c->_methods[j].attrs);
            }
            for (SQUnsignedInteger j = 0; j < c->_metamethods.size(); ++j) scan.value(c->_metamethods[j]);
        } else if (type(node) == OT_INSTANCE) {
            auto *inst = _instance(node);
            if (!instances && (inst->_userpointer || inst->_hook || inst->_class->_udsize))
                throw std::runtime_error("Native instances need a recreate callback");
            scan.value(SQObjectPtr(inst->_class));
            for (SQUnsignedInteger j = 0; j < inst->_class->_defaultvalues.size(); ++j) scan.value(inst->_values[j]);
        } else {
            SQObjectPtr pos, key, val;
            SQInteger next;
            while ((next = _table(node)->Next(true, pos, key, val)) != -1) {
                scan.value(key); scan.value(val); pos = next;
            }
            if (_table(node)->_delegate) scan.value(SQObjectPtr(_table(node)->_delegate));
        }
    }
    Writer out;
    out.sourceRoot = scan.sourceRoot;
    out.classNames = scan.classNames;
    out.nativeNames = scan.nativeNames;
    out.nodes = scan.nodes; out.ids = scan.ids;
    out.bytes.insert(out.bytes.end(), {'T', 'N', 'G'});
    out.byte(instances ? '5' : '4');
    out.word(uint32_t(out.nodes.size()));
    for (uint32_t i = 0; i < out.nodes.size(); ++i) {
        const auto &node = out.nodes[i];
        if (instances && type(node) == OT_INSTANCE) instances->push_back({i, node});
        out.byte(type(node) == OT_TABLE ? table : type(node) == OT_ARRAY ? array : type(node) == OT_CLOSURE ? closure :
            type(node) == OT_THREAD ? thread : type(node) == OT_CLASS ?
            (out.classNames.count(_class(node)) ? classAlias : classValue) : instance);
        if (type(node) == OT_TABLE) out.word(uint32_t(_table(node)->CountUsed()));
        if (type(node) == OT_CLOSURE) writeProto(out, _funcproto(_closure(node)->_function), 0);
        if (type(node) == OT_CLASS) {
            auto *c = _class(node);
            if (out.classNames.count(c)) { out.value(out.classNames.at(c)); continue; }
            out.word(out.ids.at(c->_members));
            out.word(uint32_t(c->_defaultvalues.size())); out.word(uint32_t(c->_methods.size()));
        }
        if (type(node) == OT_INSTANCE) out.word(out.ids.at(_instance(node)->_class));
    }
    out.value(root);
    for (const auto &node : out.nodes) {
        if (type(node) == OT_CLASS && out.classNames.count(_class(node))) continue;
        if (type(node) == OT_ARRAY) {
            auto *a = _array(node);
            if (a->Size() > maxNodes) throw std::runtime_error("Graph array too large");
            out.word(uint32_t(a->Size()));
            for (SQInteger j = 0; j < a->Size(); ++j) out.value(a->_values[j]);
        } else if (type(node) == OT_CLOSURE) {
            auto *c = _closure(node);
            auto *f = _funcproto(c->_function);
            if (c->_outervalues.size() != SQUnsignedInteger(f->_noutervalues) ||
                c->_defaultparams.size() != SQUnsignedInteger(f->_ndefaultparams))
                throw std::runtime_error("Invalid closure capture count");
            out.value(c->_env);
            out.word(uint32_t(c->_outervalues.size()));
            for (SQUnsignedInteger j = 0; j < c->_outervalues.size(); ++j) out.value(c->_outervalues[j]);
            out.word(uint32_t(c->_defaultparams.size()));
            for (SQUnsignedInteger j = 0; j < c->_defaultparams.size(); ++j) out.value(c->_defaultparams[j]);
        } else if (type(node) == OT_THREAD) {
            auto *t = _thread(node);
            auto view = threadView(t);
            out.word(uint32_t(view.top)); out.word(uint32_t(view.base));
            out.word(uint32_t(view.target)); out.word(uint32_t(view.root));
            out.word(uint32_t(view.traps));
            out.word(view.vargs.base); out.word(view.vargs.size);
            for (SQInteger j = 0; j < view.top; ++j) out.value(t->_stack[j]);
            out.word(uint32_t(t->_vargsstack.size()));
            for (SQUnsignedInteger j = 0; j < t->_vargsstack.size(); ++j) out.value(t->_vargsstack[j]);
            out.word(uint32_t(view.frames));
            for (SQInteger j = 0; j < view.frames; ++j) {
                auto &ci = t->_callsstack[j];
                auto *f = _funcproto(_closure(ci._closure)->_function);
                auto ip = ci._ip - f->_instructions;
                if (ip < 0 || ip >= f->_ninstructions) throw std::runtime_error("Invalid thread instruction pointer");
                out.value(ci._closure); out.word(uint32_t(ip));
                out.word(uint32_t(ci._etraps)); out.word(uint32_t(ci._prevstkbase)); out.word(uint32_t(ci._prevtop));
                out.word(uint32_t(ci._target)); out.word(uint32_t(ci._ncalls)); out.word(uint32_t(ci._root));
                out.word(ci._vargs.base); out.word(ci._vargs.size);
            }
            out.word(uint32_t(t->_etraps.size()));
            size_t trapIndex = 0;
            for (SQInteger j = 0; j < view.frames; ++j) {
                auto &ci = t->_callsstack[j];
                auto *f = _funcproto(_closure(ci._closure)->_function);
                for (SQInteger k = 0; k < ci._etraps; ++k) {
                    if (trapIndex == t->_etraps.size()) throw std::runtime_error("Invalid thread trap count");
                    auto &trap = t->_etraps[trapIndex++];
                    auto ip = trap._ip - f->_instructions;
                    if (ip < 0 || ip >= f->_ninstructions) throw std::runtime_error("Invalid thread trap instruction");
                    out.word(uint32_t(ip)); out.word(uint32_t(trap._stacksize));
                    out.word(uint32_t(trap._stackbase)); out.word(uint32_t(trap._extarget));
                }
            }
            if (trapIndex != t->_etraps.size()) throw std::runtime_error("Invalid thread trap count");
        } else if (type(node) == OT_CLASS) {
            auto *c = _class(node);
            out.value(c->_base ? SQObjectPtr(c->_base) : SQObjectPtr());
            out.value(c->_attributes); out.byte(c->_locked ? 1 : 0);
            for (SQUnsignedInteger j = 0; j < c->_defaultvalues.size(); ++j) {
                out.value(c->_defaultvalues[j].val); out.value(c->_defaultvalues[j].attrs);
            }
            for (SQUnsignedInteger j = 0; j < c->_methods.size(); ++j) {
                out.value(c->_methods[j].val); out.value(c->_methods[j].attrs);
            }
            if (c->_metamethods.size() != MT_LAST) throw std::runtime_error("Invalid class metamethods");
            for (int j = 0; j < MT_LAST; ++j) out.value(c->_metamethods[j]);
        } else if (type(node) == OT_INSTANCE) {
            auto *inst = _instance(node);
            for (SQUnsignedInteger j = 0; j < inst->_class->_defaultvalues.size(); ++j) out.value(inst->_values[j]);
        } else {
            auto *t = _table(node);
            if (t->CountUsed() > maxNodes) throw std::runtime_error("Graph table too large");
            out.word(uint32_t(t->CountUsed()));
            SQObjectPtr pos, key, val;
            SQInteger next;
            while ((next = t->Next(true, pos, key, val)) != -1) {
                out.value(key); out.value(val); pos = next;
            }
            if (t->_delegate) out.value(SQObjectPtr(t->_delegate)); else out.value(SQObjectPtr());
        }
    }
    return out.bytes;
}

SQObjectPtr tn_graph_read(SQVM *vm, const std::vector<uint8_t> &bytes,
    const std::vector<std::pair<uint32_t, SQObjectPtr>> *recreated = nullptr) {
    Reader in(bytes, vm, recreated);
    if (bytes.size() < 8 || memcmp(bytes.data(), recreated ? "TNG5" : "TNG4", 4))
        throw std::runtime_error("Invalid graph header");
    in.at = 4;
    auto count = in.word();
    if (count > maxNodes || count > bytes.size() - in.at) throw std::runtime_error("Invalid graph node count");
    if (recreated) {
        std::vector<bool> seen(count);
        for (const auto &entry : *recreated) {
            if (entry.first >= count || seen[entry.first] || type(entry.second) != OT_INSTANCE)
                throw std::runtime_error("Invalid recreated graph instance");
            seen[entry.first] = true;
        }
    }
    in.nodes.reserve(count);
    in.tableCounts.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        in.classMembers.push_back(UINT32_MAX); in.instanceClasses.push_back(UINT32_MAX);
        in.aliases.push_back(false);
        switch (in.byte()) {
        case table: {
            auto entries = in.word();
            if (entries > 100000 || entries > bytes.size() - in.at) throw std::runtime_error("Invalid graph table size");
            in.nodes.emplace_back(SQTable::Create(vm->_sharedstate, entries * 2 + 1));
            in.tableCounts.push_back(entries);
            break;
        }
        case array: in.nodes.emplace_back(SQArray::Create(vm->_sharedstate, 0)); in.tableCounts.push_back(0); break;
        case closure: {
            auto proto = readProto(in, 0);
            in.nodes.emplace_back(SQClosure::Create(vm->_sharedstate, _funcproto(proto)));
            in.tableCounts.push_back(0);
            break;
        }
        case thread: {
            auto *t = (SQVM *)SQ_MALLOC(sizeof(SQVM));
            new (t) SQVM(vm->_sharedstate);
            if (!t->Init(vm, 128)) { sq_delete(t, SQVM); throw std::runtime_error("Cannot allocate graph thread"); }
            in.nodes.emplace_back(t);
            in.tableCounts.push_back(0);
            break;
        }
        case classValue: {
            auto members = in.word(), fields = in.word(), methods = in.word();
            if (members >= count || fields > 100000 || methods > 100000 ||
                uint64_t(fields) + methods > bytes.size()) throw std::runtime_error("Invalid graph class header");
            auto *c = SQClass::Create(vm->_sharedstate, nullptr);
            c->_defaultvalues.resize(fields); c->_methods.resize(methods);
            in.nodes.emplace_back(c); in.tableCounts.push_back(0); in.classMembers[i] = members;
            break;
        }
        case classAlias: {
            if (!recreated) throw std::runtime_error("Unexpected graph class alias");
            auto name = in.value(); SQObjectPtr existing;
            if (type(name) != OT_STRING || !_table(vm->_roottable)->Get(name, existing) ||
                type(existing) != OT_CLASS) throw std::runtime_error("Missing graph class alias");
            in.nodes.push_back(existing); in.tableCounts.push_back(0); in.aliases[i] = true;
            break;
        }
        case instance: {
            auto classId = in.word();
            if (classId >= count) throw std::runtime_error("Invalid graph instance class");
            in.nodes.emplace_back(); in.tableCounts.push_back(0); in.instanceClasses[i] = classId;
            break;
        }
        default: throw std::runtime_error("Invalid graph node type");
        }
    }
    for (uint32_t i = 0; i < count; ++i) {
        if (in.classMembers[i] == UINT32_MAX) continue;
        auto memberId = in.classMembers[i];
        if (type(in.nodes[memberId]) != OT_TABLE) throw std::runtime_error("Invalid graph class members");
        auto *c = _class(in.nodes[i]);
        __ObjRelease(c->_members);
        c->_members = _table(in.nodes[memberId]); __ObjAddRef(c->_members);
    }
    for (uint32_t i = 0; i < count; ++i) {
        if (in.instanceClasses[i] == UINT32_MAX) continue;
        auto classId = in.instanceClasses[i];
        if (type(in.nodes[classId]) != OT_CLASS) throw std::runtime_error("Invalid graph instance class");
        SQObjectPtr existing;
        if (recreated) {
            for (const auto &entry : *recreated) if (entry.first == i) { existing = entry.second; break; }
            if (type(existing) != OT_INSTANCE) throw std::runtime_error("Missing recreated graph instance");
        }
        if (!recreated)
            in.nodes[i] = SQInstance::Create(vm->_sharedstate, _class(in.nodes[classId]));
        else if (type(existing) == OT_INSTANCE && _instance(existing)->_class == _class(in.nodes[classId]))
            in.nodes[i] = existing;
        else throw std::runtime_error("Recreated graph instance has wrong class");
    }
    auto root = in.value();
    for (size_t nodeIndex = 0; nodeIndex < in.nodes.size(); ++nodeIndex) {
        auto &node = in.nodes[nodeIndex];
        if (type(node) == OT_CLASS) {
            if (in.aliases[nodeIndex]) continue;
            auto *c = _class(node);
            auto base = in.value();
            if (type(base) != OT_NULL && type(base) != OT_CLASS) throw std::runtime_error("Invalid graph class base");
            if (type(base) == OT_CLASS) { c->_base = _class(base); __ObjAddRef(c->_base); }
            c->_attributes = in.value();
            auto locked = in.byte();
            if (locked > 1) throw std::runtime_error("Invalid graph class flags");
            for (SQUnsignedInteger j = 0; j < c->_defaultvalues.size(); ++j) {
                c->_defaultvalues[j].val = in.value(); c->_defaultvalues[j].attrs = in.value();
            }
            for (SQUnsignedInteger j = 0; j < c->_methods.size(); ++j) {
                c->_methods[j].val = in.value(); c->_methods[j].attrs = in.value();
            }
            for (int j = 0; j < MT_LAST; ++j) c->_metamethods[j] = in.value();
            c->_locked = locked;
            continue;
        }
        if (type(node) == OT_INSTANCE) {
            auto *inst = _instance(node);
            for (SQUnsignedInteger j = 0; j < inst->_class->_defaultvalues.size(); ++j) inst->_values[j] = in.value();
            continue;
        }
        if (type(node) == OT_CLOSURE) {
            auto *c = _closure(node);
            c->_env = in.value();
            auto outers = in.word();
            auto *f = _funcproto(c->_function);
            if (outers != uint32_t(f->_noutervalues) || outers > maxNodes || outers > bytes.size() - in.at)
                throw std::runtime_error("Invalid closure outers");
            c->_outervalues.resize(outers);
            for (uint32_t j = 0; j < outers; ++j) c->_outervalues[j] = in.value();
            auto defaults = in.word();
            if (defaults != uint32_t(f->_ndefaultparams) || defaults > maxNodes || defaults > bytes.size() - in.at)
                throw std::runtime_error("Invalid closure defaults");
            c->_defaultparams.resize(defaults);
            for (uint32_t j = 0; j < defaults; ++j) c->_defaultparams[j] = in.value();
            continue;
        }
        if (type(node) == OT_THREAD) {
            auto *t = _thread(node);
            auto top = in.word(), base = in.word();
            auto target = int32_t(in.word()); auto rootFlag = in.word(), traps = in.word();
            auto varBase = in.word(), varSize = in.word();
            if (top > 100000 || base > top || target < 0 ||
                target > top - base || rootFlag > 1 || traps > 10000 || varBase > 100000 || varSize > 100000 ||
                uint64_t(varBase) + varSize > 100000 || top > in.bytes.size() - in.at)
                throw std::runtime_error("Invalid graph thread header");
            t->_stack.resize(top + 128); t->_top = top; t->_stackbase = base;
            t->_suspended_target = target; t->_suspended_root = rootFlag; t->_suspended_traps = traps;
            t->_suspend_varargs.base = varBase; t->_suspend_varargs.size = varSize;
            for (uint32_t j = 0; j < top; ++j) t->_stack[j] = in.value();
            auto vars = in.word();
            if (vars > 100000 || vars > in.bytes.size() - in.at || varBase + varSize > vars)
                throw std::runtime_error("Invalid graph thread varargs");
            t->_vargsstack.resize(vars);
            for (uint32_t j = 0; j < vars; ++j) t->_vargsstack[j] = in.value();
            auto frames = in.word();
            if (!frames || frames > 10000 || frames > in.bytes.size() - in.at) throw std::runtime_error("Invalid graph frames");
            while (t->_alloccallsstacksize < frames) t->GrowCallStack();
            t->_callsstacksize = frames;
            for (uint32_t j = 0; j < frames; ++j) {
                auto &ci = t->_callsstack[j];
                ci._closure = in.value();
                auto ip = in.word();
                auto etraps = in.word(), prevBase = in.word(), prevTop = in.word();
                auto frameTarget = int32_t(in.word()); auto calls = in.word(), frameRoot = in.word();
                auto frameVarBase = in.word(), frameVarSize = in.word();
                if (type(ci._closure) != OT_CLOSURE || etraps > 10000 || prevBase > top || prevTop > top + 128 ||
                    frameTarget < -1 || frameTarget > int32_t(top) || !calls || calls > 10000 || frameRoot > 1 ||
                    frameVarBase > vars || frameVarSize > vars - frameVarBase)
                    throw std::runtime_error("Invalid graph frame: j=" + std::to_string(j) + "/" + std::to_string(frames) + " ctype=" + std::to_string(int(type(ci._closure))) + " etraps=" + std::to_string(etraps) + " prevBase=" + std::to_string(prevBase) + " prevTop=" + std::to_string(prevTop) + " top=" + std::to_string(top) + " target=" + std::to_string(frameTarget) + " calls=" + std::to_string(calls) + " root=" + std::to_string(frameRoot) + " vb=" + std::to_string(frameVarBase) + " vs=" + std::to_string(frameVarSize) + " vars=" + std::to_string(vars));
                auto *f = _funcproto(_closure(ci._closure)->_function);
                if (ip >= uint32_t(f->_ninstructions)) throw std::runtime_error("Invalid graph frame instruction");
                ci._ip = f->_instructions + ip; ci._literals = f->_literals; ci._generator = nullptr;
                ci._etraps = etraps; ci._prevstkbase = prevBase; ci._prevtop = prevTop;
                ci._target = frameTarget; ci._ncalls = calls; ci._root = frameRoot;
                ci._vargs.base = frameVarBase; ci._vargs.size = frameVarSize;
            }
            auto trapCount = in.word();
            if (trapCount > 10000 || trapCount != traps || trapCount > (in.bytes.size() - in.at) / 16)
                throw std::runtime_error("Invalid graph trap count");
            for (uint32_t j = 0; j < frames; ++j) {
                auto &ci = t->_callsstack[j];
                auto *f = _funcproto(_closure(ci._closure)->_function);
                for (SQInteger k = 0; k < ci._etraps; ++k) {
                    auto ip = in.word(), stacksize = in.word(), stackbase = in.word(), targetReg = in.word();
                    if (ip >= uint32_t(f->_ninstructions) || stacksize > top || stackbase > stacksize ||
                        targetReg > stacksize - stackbase) throw std::runtime_error("Invalid graph trap");
                    t->_etraps.push_back(SQExceptionTrap(stacksize, stackbase, f->_instructions + ip, targetReg));
                }
            }
            if (t->_etraps.size() != trapCount) throw std::runtime_error("Invalid graph frame trap count");
            t->ci = &t->_callsstack[frames - 1]; t->_suspended = SQTrue;
            continue;
        }
        auto n = in.word();
        if (n > maxNodes || n > bytes.size() - in.at) throw std::runtime_error("Invalid graph entry count");
        if (type(node) == OT_TABLE && n != in.tableCounts[nodeIndex]) throw std::runtime_error("Graph table size mismatch");
        if (type(node) == OT_ARRAY) {
            _array(node)->Resize(n);
            for (uint32_t j = 0; j < n; ++j) _array(node)->Set(j, in.value());
        } else {
            for (uint32_t j = 0; j < n; ++j) {
                auto key = in.value(), value = in.value();
                if (type(key) == OT_NULL || !_table(node)->NewSlot(key, value))
                    throw std::runtime_error("Invalid graph table entry " + std::to_string(j) + "/" + std::to_string(n) + " key=" + (type(key) == OT_STRING ? std::string(_stringval(key), _string(key)->_len) : std::to_string(type(key))));
            }
            auto delegate = in.value();
            if (type(delegate) != OT_NULL && type(delegate) != OT_TABLE) throw std::runtime_error("Invalid graph delegate");
            if (type(delegate) == OT_TABLE) _table(node)->SetDelegate(_table(delegate));
        }
    }
    if (in.at != bytes.size()) throw std::runtime_error("Trailing graph bytes");
    for (const auto &node : in.nodes) {
        if (type(node) != OT_CLASS) continue;
        auto *c = _class(node);
        SQObjectPtr pos, key, val;
        SQInteger next;
        while ((next = c->_members->Next(true, pos, key, val)) != -1) {
            if (type(val) != OT_INTEGER ||
                (_member_type(val) == MEMBER_TYPE_FIELD && _member_idx(val) >= c->_defaultvalues.size()) ||
                (_member_type(val) == MEMBER_TYPE_METHOD && _member_idx(val) >= c->_methods.size()) ||
                (_member_type(val) != MEMBER_TYPE_FIELD && _member_type(val) != MEMBER_TYPE_METHOD))
                throw std::runtime_error("Invalid graph class member");
            pos = next;
        }
    }
    return root;
}

static SQObjectPtr snapshotRoot(SQVM *vm) {
    auto *source = _table(vm->_roottable);
    SQObjectPtr copy(SQTable::Create(vm->_sharedstate, source->CountUsed() * 2 + 1));
    SQObjectPtr pos, key, value;
    SQInteger next;
    while ((next = source->Next(true, pos, key, value)) != -1) {
        if (type(key) == OT_STRING) {
            const char *name = _stringval(key);
            if (!strcmp(name, "::SAVEFILE::") || !strcmp(name, "::LOADFILE::") || !strcmp(name, "::FILE_REPLACE::")) {
                pos = next; continue;
            }
        }
        _table(copy)->NewSlot(key, value);
        pos = next;
    }
    return copy;
}

static void putWord(std::vector<uint8_t> &bytes, uint32_t value) {
    for (int i = 0; i < 4; ++i) bytes.push_back(uint8_t(value >> (i * 8)));
}
static uint32_t getWord(const std::vector<uint8_t> &bytes, size_t at) {
    return uint32_t(bytes[at]) | uint32_t(bytes[at + 1]) << 8 |
        uint32_t(bytes[at + 2]) << 16 | uint32_t(bytes[at + 3]) << 24;
}
static std::string callbackError(SQVM *vm, const char *fallback) {
    sq_getlasterror(vm);
    const SQChar *message = nullptr;
    std::string result = SQ_SUCCEEDED(sq_getstring(vm, -1, &message)) ? message : fallback;
    sq_pop(vm, 1);
    return result;
}
static void invokeSaveCallback(SQVM *vm, SQInteger index, const SQObjectPtr &instance) {
    SQInteger top = sq_gettop(vm);
    sq_push(vm, index); sq_pushroottable(vm); vm->Push(instance);
    SQRESULT result = sq_call(vm, 2, SQFalse, SQTrue);
    std::string error = SQ_FAILED(result) ? callbackError(vm, "Snapshot save callback failed") : "";
    sq_settop(vm, top);
    if (SQ_FAILED(result)) throw std::runtime_error(error);
}
static SQObjectPtr invokeLoadCallback(SQVM *vm, SQInteger index, const SQObjectPtr *instance = nullptr) {
    SQInteger top = sq_gettop(vm);
    sq_push(vm, index); sq_pushroottable(vm);
    if (instance) vm->Push(*instance);
    SQRESULT result = sq_call(vm, instance ? 2 : 1, SQTrue, SQTrue);
    SQObjectPtr value = SQ_SUCCEEDED(result) ? vm->Top() : SQObjectPtr();
    std::string error = SQ_FAILED(result) ? callbackError(vm, "Snapshot load callback failed") : "";
    sq_settop(vm, top);
    if (SQ_FAILED(result)) throw std::runtime_error(error);
    return value;
}

static std::string nativeClassName(SQVM *vm, const SQObjectPtr &instance) {
    static std::map<SQClass *, std::string> cache;
    auto *cls = _instance(instance)->_class;
    SQObjectPtr pos, key, value; SQInteger next;
    cache.clear();
    auto *rt = _table(vm->_roottable);
    while ((next = rt->Next(true, pos, key, value)) != -1) {
        if (type(value) == OT_CLASS && type(key) == OT_STRING) cache.emplace(_class(value), _stringval(key));
        pos = next;
    }
    auto it = cache.find(cls);
    return it != cache.end() && (it->second.compare(0, 2, "SQ") == 0 || it->second == "CNutFile") ? it->second : std::string();
}
static SQObjectPtr recreateNative(SQVM *vm, const std::string &name) {
    static unsigned counter = 0;
    SQInteger top = sq_gettop(vm);
    sq_pushroottable(vm); sq_pushstring(vm, name.c_str(), -1);
    if (SQ_FAILED(sq_get(vm, -2))) { sq_settop(vm, top); throw std::runtime_error("Unknown native class " + name); }
    if (name == "SQApp" || name == "SQScene" || name == "CNutFile") {
        SQObjectPtr cls = vm->Top();
        std::vector<SQObjectPtr> queue {vm->_roottable};
        std::set<SQRefCounted *> seen;
        for (size_t at = 0; at < queue.size() && queue.size() < 200000; ++at) {
            SQObjectPtr node = queue[at];
            auto visit = [&](const SQObjectPtr &v) {
                auto t = type(v);
                if ((t == OT_TABLE || t == OT_ARRAY || t == OT_INSTANCE) && seen.insert(_refcounted(v)).second) queue.push_back(v);
            };
            if (type(node) == OT_TABLE) {
                SQObjectPtr pos, key, value; SQInteger next;
                while ((next = _table(node)->Next(true, pos, key, value)) != -1) { visit(value); pos = next; }
            } else if (type(node) == OT_ARRAY) {
                for (SQInteger j = 0; j < _array(node)->Size(); ++j) visit(_array(node)->_values[j]);
            } else if (type(node) == OT_INSTANCE) {
                if (_instance(node)->_class == _class(cls)) { sq_settop(vm, top); return node; }
                for (SQUnsignedInteger j = 0; j < _instance(node)->_class->_defaultvalues.size(); ++j) visit(_instance(node)->_values[j]);
            }
        }
    }
    sq_pushroottable(vm);
    std::string unique = "tn_restored_" + std::to_string(++counter);
    bool needsName = !(name == "SQApp" || name == "SQScene" || name == "CNutFile");
    if (needsName) sq_pushstring(vm, unique.c_str(), -1);
    SQRESULT result = sq_call(vm, needsName ? 2 : 1, SQTrue, SQTrue);
    SQObjectPtr value = SQ_SUCCEEDED(result) ? vm->Top() : SQObjectPtr();
    std::string error = SQ_FAILED(result) ? callbackError(vm, "Native recreate failed") : "";
    sq_settop(vm, top);
    if (SQ_FAILED(result)) throw std::runtime_error(error);
    return value;
}

void tn_rename_sprite(HSQUIRRELVM vm, SQInteger index, const char *name);
void tn_rename_text(HSQUIRRELVM vm, SQInteger index, const char *name);

struct VisualCallbackScope {
    bool &enabled,previous;
    explicit VisualCallbackScope(HSQUIRRELVM vm):enabled(tn_visual_file_callbacks(vm)),previous(enabled){enabled=true;}
    ~VisualCallbackScope(){enabled=previous;}
};
static std::vector<uint8_t> visualSave(HSQUIRRELVM vm,const SQObjectPtr &instance){
    auto top=sq_gettop(vm);sq_pushobject(vm,instance);TNVisualState a;uint8_t kind=0;a.field(kind);
    try {if(tn_sprite_visual_state(vm,-1,a))kind=1;else if(tn_text_visual_state(vm,-1,a))kind=2;else if(tn_camera_visual_state(vm,-1,a))kind=3;else a.bytes.clear();sq_settop(vm,top);}
    catch(...){sq_settop(vm,top);throw;}if(!a.bytes.empty())a.bytes[0]=kind;return a.bytes;
}
static void visualLoad(HSQUIRRELVM vm,const SQObjectPtr *instance,std::vector<uint8_t> data){
    TNVisualState a(std::move(data));uint8_t kind=0;a.field(kind);auto top=sq_gettop(vm);if(instance)sq_pushobject(vm,*instance);
    try {bool matched=kind==1&&instance?tn_sprite_visual_state(vm,-1,a):kind==2&&instance?tn_text_visual_state(vm,-1,a):kind==3&&instance?tn_camera_visual_state(vm,-1,a):false;
        if(kind==4&&!instance){tn_scene_visual_state(vm,a);matched=true;}if(!matched)throw std::runtime_error("Visual state type mismatch");a.finish();sq_settop(vm,top);}
    catch(...){sq_settop(vm,top);throw;}
}

int tn_graph_save_file(HSQUIRRELVM handle) {
    VisualCallbackScope callbacks(handle);
    auto *vm = static_cast<SQVM *>(handle);
    const SQChar *name = nullptr;
    if (SQ_FAILED(sq_getstring(vm, 2, &name)) || sq_gettype(vm, 3) != OT_CLOSURE || sq_gettype(vm, 4) != OT_CLOSURE)
        throw std::runtime_error("Invalid snapshot save arguments");
    std::vector<std::pair<uint32_t, SQObjectPtr>> instances;
    auto root = snapshotRoot(vm);
    auto graph = tn_graph_write(root, &instances, _table(vm->_roottable));
    std::vector<uint8_t> header {'T', 'N', 'F', '3'};
    std::vector<std::pair<uint32_t,std::vector<uint8_t>>> visuals;size_t visualSize=0;
    for(size_t i=0;i<instances.size();++i){auto payload=visualSave(vm,instances[i].second);visualSize+=payload.size();if(visualSize>limit)throw std::runtime_error("Visual snapshot size limit exceeded");if(!payload.empty())visuals.push_back({uint32_t(i),std::move(payload)});}
    TNVisualState scene;uint8_t sceneKind=4;scene.field(sceneKind);tn_scene_visual_state(vm,scene);visuals.push_back({UINT32_MAX,std::move(scene.bytes)});
    putWord(header, uint32_t(graph.size())); putWord(header, uint32_t(instances.size()));
    std::vector<uint8_t> names;
    std::vector<std::string> nativeNames;
    for (const auto &entry : instances) {
        nativeNames.push_back(nativeClassName(vm, entry.second));
        names.push_back(uint8_t(nativeNames.back().size()));
        names.insert(names.end(), nativeNames.back().begin(), nativeNames.back().end());
    }
    putWord(header, uint32_t(names.size()));
    for (const auto &entry : instances) putWord(header, entry.first);
    header.insert(header.end(), names.begin(), names.end());
    tn_snapshot_file_write(vm, name, header.data(), header.size());
    tn_snapshot_file_write(vm, name, graph.data(), graph.size());
    for (size_t i = 0; i < instances.size(); ++i) if (nativeNames[i].empty()) invokeSaveCallback(vm, 3, instances[i].second);
    for (size_t i = 0; i < instances.size(); ++i) if (nativeNames[i].empty()) invokeSaveCallback(vm, 4, instances[i].second);
    std::vector<uint8_t> visualHeader;putWord(visualHeader,uint32_t(visuals.size()));tn_snapshot_file_write(vm,name,visualHeader.data(),visualHeader.size());
    for(auto &v:visuals){visualHeader.clear();putWord(visualHeader,v.first);putWord(visualHeader,uint32_t(v.second.size()));tn_snapshot_file_write(vm,name,visualHeader.data(),visualHeader.size());tn_snapshot_file_write(vm,name,v.second.data(),v.second.size());}
    return 0;
}

static std::string safeRemaining(SQVM *vm, const char *name) {
    try { return std::to_string(tn_snapshot_file_remaining(vm, name)); } catch (...) { return "closed"; }
}

int tn_graph_load_file(HSQUIRRELVM handle) {
    VisualCallbackScope callbacks(handle);
    auto *vm = static_cast<SQVM *>(handle);
    const SQChar *name = nullptr;
    if (SQ_FAILED(sq_getstring(vm, 2, &name)) || sq_gettype(vm, 3) != OT_CLOSURE ||
        sq_gettype(vm, 4) != OT_CLOSURE || sq_gettype(vm, 5) != OT_CLOSURE)
        throw std::runtime_error("Invalid snapshot load arguments");
    auto header = tn_snapshot_file_read(vm, name, 16);
    bool visuals=memcmp(header.data(),"TNF3",4)==0;
    if (!visuals && memcmp(header.data(), "TNF2", 4)) throw std::runtime_error("Unsupported snapshot format");
    auto graphSize = getWord(header, 4), count = getWord(header, 8), namesSize = getWord(header, 12);
    if (graphSize > limit || count > maxNodes || namesSize > count * 257ull ||
        uint64_t(count) * 4 + namesSize + graphSize > tn_snapshot_file_remaining(vm, name))
        throw std::runtime_error("Invalid snapshot size");
    auto ids = tn_snapshot_file_read(vm, name, size_t(count) * 4);
    auto names = tn_snapshot_file_read(vm, name, namesSize);
    std::vector<std::string> nativeNames;
    for (size_t at = 0; nativeNames.size() < count; ) {
        if (at >= names.size() || at + 1 + names[at] > names.size()) throw std::runtime_error("Invalid snapshot names");
        nativeNames.emplace_back(names.begin() + at + 1, names.begin() + at + 1 + names[at]);
        at += 1 + names[at];
    }
    auto graph = tn_snapshot_file_read(vm, name, graphSize);
    std::vector<std::pair<uint32_t, SQObjectPtr>> instances;
    instances.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        SQObjectPtr instance;
        try { instance = nativeNames[i].empty() ? invokeLoadCallback(vm, 3) : recreateNative(vm, nativeNames[i]); }
        catch (const std::exception &e) { throw std::runtime_error(std::string(e.what()) + " [recreate " + std::to_string(i) + " remaining " + safeRemaining(vm, name) + "]"); }
        if (type(instance) != OT_INSTANCE) throw std::runtime_error("Snapshot recreate callback did not return an instance; index " + std::to_string(i) + " remaining " + safeRemaining(vm, name) + " type " + std::to_string(int(type(instance))));
        instances.push_back({getWord(ids, size_t(i) * 4), instance});
    }
    // recreateNative hands back the live CNutFile (the open load file); its saved fields describe the save-time
    // handle (m_File closed), so keep the live state instead of letting the graph overwrite it.
    std::vector<std::pair<SQInstance *, std::vector<SQObjectPtr>>> liveFiles;
    for (uint32_t i = 0; i < count; ++i) if (nativeNames[i] == "CNutFile" && type(instances[i].second) == OT_INSTANCE) {
        auto *live = _instance(instances[i].second);
        std::vector<SQObjectPtr> values;
        for (SQUnsignedInteger j = 0; j < live->_class->_defaultvalues.size(); ++j) values.push_back(live->_values[j]);
        liveFiles.push_back({live, std::move(values)});
    }
    auto restored = tn_graph_read(vm, graph, &instances);
    for (auto &entry : liveFiles)
        for (size_t j = 0; j < entry.second.size(); ++j) entry.first->_values[j] = entry.second[j];
    if (type(restored) != OT_TABLE) throw std::runtime_error("Snapshot root is not a table");
    auto *target = _table(vm->_roottable);
    SQObjectPtr pos, key, value;
    SQInteger next;
    while ((next = _table(restored)->Next(true, pos, key, value)) != -1) {
        if (!target->Set(key, value)) target->NewSlot(key, value);
        pos = next;
    }
    for (size_t i = 0; i < instances.size(); ++i) if (nativeNames[i].empty()) {
        try { invokeLoadCallback(vm, 4, &instances[i].second); }
        catch (const std::exception &e) { throw std::runtime_error(std::string(e.what()) + " [reset " + std::to_string(i) + " remaining " + safeRemaining(vm, name) + "]"); }
    }
    // Natives are recreated under placeholder names before the graph exists. Links, surfaces and masks look
    // sprites up by name, so give each one back the name its script wrapper carries.
    for (size_t i = 0; i < instances.size(); ++i) if (nativeNames[i].empty()) {
        auto top = sq_gettop(vm);
        sq_pushobject(vm, instances[i].second);
        const SQChar *wrapperName = nullptr;
        sq_pushstring(vm, "m_Name", -1);
        if (SQ_SUCCEEDED(sq_get(vm, -2)) && SQ_SUCCEEDED(sq_getstring(vm, -1, &wrapperName)) && *wrapperName) {
            for (const char *field : {"m_Sprite", "m_Text"}) {
                sq_pushstring(vm, field, -1);
                if (SQ_SUCCEEDED(sq_get(vm, top + 1))) { tn_rename_sprite(vm, -1, wrapperName); tn_rename_text(vm, -1, wrapperName); sq_pop(vm, 1); }
            }
        }
        sq_settop(vm, top);
    }
    if(visuals){auto entries=getWord(tn_snapshot_file_read(vm,name,4),0);if(entries>count+1)throw std::runtime_error("Invalid visual state count");std::set<uint32_t> seen;size_t total=0;
        for(uint32_t i=0;i<entries;++i){auto h=tn_snapshot_file_read(vm,name,8);auto index=getWord(h,0),size=getWord(h,4);total+=size;if((index>=count&&index!=UINT32_MAX)||!seen.insert(index).second||total>limit||size>tn_snapshot_file_remaining(vm,name))throw std::runtime_error("Invalid visual state entry");visualLoad(vm,index==UINT32_MAX?nullptr:&instances[index].second,tn_snapshot_file_read(vm,name,size));}
    }
    if (tn_snapshot_file_remaining(vm, name)) throw std::runtime_error("Trailing snapshot bytes");
    return 0;
}

std::string tn_graph_probe(HSQUIRRELVM vm) {
    try {
        std::vector<std::pair<uint32_t, SQObjectPtr>> instances;
        auto bytes = tn_graph_write(static_cast<SQVM *>(vm)->_roottable, &instances);
        return "graph bytes=" + std::to_string(bytes.size()) + " instances=" + std::to_string(instances.size());
    } catch (const std::exception &error) { return error.what(); }
}

extern "C" int tn_graph_codec_selfcheck() {
    SQVM *first = sq_open(128), *second = sq_open(128);
    if (!first || !second) { if (first) sq_close(first); if (second) sq_close(second); return 0; }
    bool okay = false;
    try {
        {
            SQObjectPtr root(SQTable::Create(first->_sharedstate, 64));
            SQObjectPtr shared(SQArray::Create(first->_sharedstate, 1));
            _array(shared)->Set(0, root);
            auto key = [&](const char *s) { return SQObjectPtr(SQString::Create(first->_sharedstate, s)); };
            _table(root)->NewSlot(key("a"), shared);
            _table(root)->NewSlot(key("b"), shared);
            _table(root)->NewSlot(key("weak"), SQObjectPtr(_refcounted(shared)->GetWeakRef(type(shared))));
            _table(root)->NewSlot(key("n"), SQInteger(42));
            for (int j = 0; j < 20; ++j) _table(root)->NewSlot(SQObjectPtr(SQInteger(j)), SQObjectPtr(SQInteger(j + 100)));
            auto saved = tn_graph_write(root);
            auto restored = tn_graph_read(second, saved);
            SQObjectPtr a, b, n, back, weakValue, twenty;
            okay = type(restored) == OT_TABLE &&
                _table(restored)->Get(SQObjectPtr(SQString::Create(second->_sharedstate, "a")), a) &&
                _table(restored)->Get(SQObjectPtr(SQString::Create(second->_sharedstate, "b")), b) &&
                _table(restored)->Get(SQObjectPtr(SQString::Create(second->_sharedstate, "n")), n) &&
                _table(restored)->Get(SQObjectPtr(SQString::Create(second->_sharedstate, "weak")), weakValue) &&
                _table(restored)->Get(SQObjectPtr(SQInteger(19)), twenty) &&
                type(a) == OT_ARRAY && type(b) == OT_ARRAY && _array(a)->Get(0, back) &&
                type(back) == OT_TABLE && _array(a) == _array(b) && _table(back) == _table(restored) &&
                type(weakValue) == OT_ARRAY && _array(weakValue) == _array(a) &&
                type(n) == OT_INTEGER && _integer(n) == 42 &&
                type(twenty) == OT_INTEGER && _integer(twenty) == 119;
            SQObjectPtr position, rawKey, rawValue;
            bool rawWeak = false;
            SQInteger next;
            while ((next = _table(restored)->Next(true, position, rawKey, rawValue)) != -1) {
                if (type(rawKey) == OT_STRING && strcmp(_stringval(rawKey), "weak") == 0)
                    rawWeak = type(rawValue) == OT_WEAKREF &&
                        type(_weakref(rawValue)->_obj) == OT_ARRAY && _array(_weakref(rawValue)->_obj) == _array(a);
                position = next;
            }
            okay = okay && rawWeak;
            saved.back() = 0xff;
            try { tn_graph_read(second, saved); okay = false; } catch (const std::runtime_error &) {}
            try { tn_graph_write(SQObjectPtr((SQUserPointer)first)); okay = false; }
            catch (const std::runtime_error &) {}
            const char *source = "local x = 40; return function() : (x) { return x + 2; };";
            if (SQ_FAILED(sq_compilebuffer(first, source, strlen(source), "graph-check", SQTrue)))
                throw std::runtime_error("Cannot compile closure probe");
            sq_pushroottable(first);
            if (SQ_FAILED(sq_call(first, 1, SQTrue, SQTrue)) || type(first->Top()) != OT_CLOSURE)
                throw std::runtime_error("Cannot create closure probe");
            auto restoredClosure = tn_graph_read(second, tn_graph_write(first->Top()));
            second->Push(restoredClosure);
            sq_pushroottable(second);
            SQInteger answer = 0;
            auto call = sq_call(second, 1, SQTrue, SQTrue);
            auto got = SQ_SUCCEEDED(call) ? sq_getinteger(second, -1, &answer) : SQ_ERROR;
            okay = okay && SQ_SUCCEEDED(call) && SQ_SUCCEEDED(got) && answer == 42;
            auto *running = sq_newthread(first, 128);
            const char *threadSource = "local x = 40; suspend(); return x + 2;";
            if (!running || SQ_FAILED(sq_compilebuffer(running, threadSource, strlen(threadSource), "thread-check", SQTrue)))
                throw std::runtime_error("Cannot compile thread probe");
            sq_pushroottable(running);
            if (SQ_FAILED(sq_call(running, 1, SQFalse, SQTrue)) || sq_getvmstate(running) != SQ_VMSTATE_SUSPENDED)
                throw std::runtime_error("Cannot suspend thread probe");
            auto restoredThread = tn_graph_read(second, tn_graph_write(SQObjectPtr(running)));
            auto *resumed = _thread(restoredThread);
            SQInteger originalAnswer = 0, restoredAnswer = 0;
            auto originalCall = sq_wakeupvm(running, SQFalse, SQTrue, SQTrue, SQFalse);
            auto restoredCall = sq_wakeupvm(resumed, SQFalse, SQTrue, SQTrue, SQFalse);
            okay = okay && SQ_SUCCEEDED(originalCall) && SQ_SUCCEEDED(restoredCall) &&
                SQ_SUCCEEDED(sq_getinteger(running, -1, &originalAnswer)) &&
                SQ_SUCCEEDED(sq_getinteger(resumed, -1, &restoredAnswer)) &&
                originalAnswer == 42 && restoredAnswer == originalAnswer;
            auto *trapped = sq_newthread(first, 128);
            const char *trapSource = "try { suspend(); throw 7; } catch(e) { return e + 35; }";
            if (!trapped || SQ_FAILED(sq_compilebuffer(trapped, trapSource, strlen(trapSource), "trap-check", SQTrue)))
                throw std::runtime_error("Cannot compile trapped thread");
            sq_pushroottable(trapped);
            if (SQ_FAILED(sq_call(trapped, 1, SQFalse, SQTrue)) || sq_getvmstate(trapped) != SQ_VMSTATE_SUSPENDED)
                throw std::runtime_error("Cannot suspend trapped thread");
            auto restoredTrap = tn_graph_read(second, tn_graph_write(SQObjectPtr(trapped)));
            auto *resumedTrap = _thread(restoredTrap);
            SQInteger trappedAnswer = 0;
            auto trapCall = sq_wakeupvm(resumedTrap, SQFalse, SQTrue, SQTrue, SQFalse);
            auto trapGot = SQ_SUCCEEDED(trapCall) ? sq_getinteger(resumedTrap, -1, &trappedAnswer) : SQ_ERROR;
            SQInteger sourceAnswer = 0;
            auto sourceCall = sq_wakeupvm(trapped, SQFalse, SQTrue, SQTrue, SQFalse);
            auto sourceGot = SQ_SUCCEEDED(sourceCall) ? sq_getinteger(trapped, -1, &sourceAnswer) : SQ_ERROR;
            okay = okay && SQ_SUCCEEDED(trapCall) && SQ_SUCCEEDED(trapGot) &&
                SQ_SUCCEEDED(sourceCall) && SQ_SUCCEEDED(sourceGot) && trappedAnswer == 42 && sourceAnswer == trappedAnswer;
            auto *nested = sq_newthread(first, 128);
            const char *nestedSource = "function inner() { suspend(); return 42; } return inner();";
            if (!nested || SQ_FAILED(sq_compilebuffer(nested, nestedSource, strlen(nestedSource), "nested-check", SQTrue))) {
                throw std::runtime_error("Cannot compile nested thread");
            }
            sq_pushroottable(nested);
            if (SQ_FAILED(sq_call(nested, 1, SQFalse, SQTrue)) || sq_getvmstate(nested) != SQ_VMSTATE_SUSPENDED)
                throw std::runtime_error("Cannot suspend nested thread");
            auto restoredNested = tn_graph_read(second, tn_graph_write(SQObjectPtr(nested)));
            auto *resumedNested = _thread(restoredNested);
            SQInteger nestedAnswer = 0;
            okay = okay && SQ_SUCCEEDED(sq_wakeupvm(resumedNested, SQFalse, SQTrue, SQTrue, SQFalse)) &&
                SQ_SUCCEEDED(sq_getinteger(resumedNested, -1, &nestedAnswer)) && nestedAnswer == 42;
            const char *classSource = "class Box { value = 0; function add() { return value + 1; } } local box = Box(); box.value = 41; return box;";
            if (SQ_FAILED(sq_compilebuffer(first, classSource, strlen(classSource), "class-check", SQTrue)))
                throw std::runtime_error("Cannot compile class probe");
            sq_pushroottable(first);
            if (SQ_FAILED(sq_call(first, 1, SQTrue, SQTrue)) || type(first->Top()) != OT_INSTANCE)
                throw std::runtime_error("Cannot create class probe");
            SQObjectPtr originalInstance = first->Top();
            SQObjectPtr classRoot(SQTable::Create(first->_sharedstate, 4));
            _table(classRoot)->NewSlot(key("left"), originalInstance);
            _table(classRoot)->NewSlot(key("right"), originalInstance);
            auto restoredClassRoot = tn_graph_read(second, tn_graph_write(classRoot));
            SQObjectPtr left, right, field, method;
            okay = okay && _table(restoredClassRoot)->Get(SQObjectPtr(SQString::Create(second->_sharedstate, "left")), left) &&
                _table(restoredClassRoot)->Get(SQObjectPtr(SQString::Create(second->_sharedstate, "right")), right) &&
                type(left) == OT_INSTANCE && _instance(left) == _instance(right) &&
                _instance(left)->Get(SQObjectPtr(SQString::Create(second->_sharedstate, "value")), field) &&
                type(field) == OT_INTEGER && _integer(field) == 41 &&
                _instance(left)->Get(SQObjectPtr(SQString::Create(second->_sharedstate, "add")), method);
            if (okay) {
                second->Push(method); second->Push(left);
                SQInteger classAnswer = 0;
                auto classCall = sq_call(second, 1, SQTrue, SQTrue);
                okay = SQ_SUCCEEDED(classCall) && SQ_SUCCEEDED(sq_getinteger(second, -1, &classAnswer)) && classAnswer == 42;
            }
            char nativeTag;
            SQObjectPtr sourceClass(SQClass::Create(first->_sharedstate, nullptr));
            SQObjectPtr targetClass(SQClass::Create(second->_sharedstate, nullptr));
            _class(sourceClass)->_typetag = &nativeTag;
            _class(targetClass)->_typetag = &nativeTag;
            SQObjectPtr sourceNative(SQInstance::Create(first->_sharedstate, _class(sourceClass)));
            SQObjectPtr targetNative(SQInstance::Create(second->_sharedstate, _class(targetClass)));
            _instance(sourceNative)->_userpointer = &nativeTag;
            _instance(targetNative)->_userpointer = &nativeTag;
            SQObjectPtr nativeRoot(SQTable::Create(first->_sharedstate, 4));
            _table(nativeRoot)->NewSlot(key("NativeProbe"), sourceClass);
            _table(nativeRoot)->NewSlot(key("instance"), sourceNative);
            _table(second->_roottable)->NewSlot(SQObjectPtr(SQString::Create(second->_sharedstate, "NativeProbe")), targetClass);
            std::vector<std::pair<uint32_t, SQObjectPtr>> sourceInstances;
            auto nativeBytes = tn_graph_write(nativeRoot, &sourceInstances);
            if (sourceInstances.size() != 1) throw std::runtime_error("Native instance scan lost identity");
            std::vector<std::pair<uint32_t, SQObjectPtr>> targetInstances {{sourceInstances[0].first, targetNative}};
            auto restoredNativeRoot = tn_graph_read(second, nativeBytes, &targetInstances);
            SQObjectPtr restoredNative;
            okay = okay && _table(restoredNativeRoot)->Get(
                SQObjectPtr(SQString::Create(second->_sharedstate, "instance")), restoredNative) &&
                type(restoredNative) == OT_INSTANCE && _instance(restoredNative) == _instance(targetNative);
            std::vector<std::pair<uint32_t, SQObjectPtr>> missingInstances;
            try { tn_graph_read(second, nativeBytes, &missingInstances); okay = false; }
            catch (const std::runtime_error &) {}
        }
    } catch (const std::exception &error) { fprintf(stderr, "Graph selfcheck: %s\n", error.what()); okay = false; }
    sq_close(first); sq_close(second);
    return okay;
}
