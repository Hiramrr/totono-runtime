// Mware VM snapshot (frames.npf payload after the WriteSaveDataTable prefix).
//
// Verified against Windows saves (slots 0001/0070) and the tag table in
// totono_en.exe (.rdata: 20 tags, each 4 chars + 4 NULs). Full evidence,
// writer/reader addresses and open questions live in docs/SNAPSHOT.md.
//
//   ROOT u32a(node capacity) u32b(instance count) INSC <records> INSR INRE*
//
// - u32b (0001: 1031, 0070: 341) equals the INSI/INST/INRE record counts.
// - Live values between pool records are full Squirrel OT_ u32s
//   (OT_STRING = 0x08000010, OT_TABLE = 0x0A000020, OT_ARRAY = 0x08000040,
//   OT_CLASS = 0x08004000, OT_INSTANCE = 0x0A008000, ...); each OT node
//   precedes the pool record it types.
// - STRI: tag + u32 id + u32 len + len bytes, no NUL. Ids track serialized
//   size (compact INRE rids grow by exactly 13 per 13-byte section).
// - Fixed payloads (stride-verified in both saves): FNCI 36B, CLOI 16B,
//   TABI 8B, WEKI 16B, THRI 8B, NTCI-compact 8B.
// - NTCI/CLSI string variant: id + OT_STRING + u32 len + bytes + NUL.
// - INSI variants: CScript(id+2 strings), CNutBase(id+3 strings),
//   Unknown(id+1 string); each followed by OT_INSTANCE. The 0001 save names
//   every live game object here (save-menu thumbnails, bgm sounds, ...).
// - INRE: tag + u32 rid + (empty | u32 nf + nf WriteSaveData entries) +
//   u32 creation order; empty state omits nf (13-byte sections: 703 in 0001,
//   248 in 0070). Value codes match savenutfunction.nut (keys 0/2; values
//   0..8, recursive). The file ends with a bare 9-byte INRE+rid terminator.
// - Some CNutBase INRE records have native bodies after their state table and
//   before the order word. THRD bodies also contain VM frames and nested
//   records; their end offsets are checked, but their contents are opaque.
//
// This file provides container decoding and structural parsing. It does not
// restore VM state. SerializeRootTable keeps throwing until a full snapshot
// writer and reader round-trip, including THRD and native bodies.
#include "TotonoNative.h"
#include <squirrel.h>
#include <string>
#include <vector>
#include <cstring>
#include <stdexcept>
#include <cstdio>

namespace {
struct Cursor {
    const uint8_t *p;
    size_t left;
    size_t offset;
    Cursor(const uint8_t *p_, size_t left_) : p(p_), left(left_), offset(0) {}
    bool take(void *out, size_t n) {
        if (n > left) return false;
        memcpy(out, p, n);
        p += n; left -= n; offset += n;
        return true;
    }
    bool u32(uint32_t &v) {
        uint8_t b[4];
        if (!take(b, 4)) return false;
        v = uint32_t(b[0]) | (uint32_t(b[1]) << 8) | (uint32_t(b[2]) << 16) | (uint32_t(b[3]) << 24);
        return true;
    }
    bool bytes(size_t n) {
        if (n > left) return false;
        p += n; left -= n; offset += n;
        return true;
    }
    bool isTag() const {
        if (left < 5 || p[4] != 0) return false;
        for (int i = 0; i < 4; ++i)
            if (p[i] < 'A' || p[i] > 'Z') return false;
        return true;
    }
    bool tag(char out[5]) {
        if (!isTag()) return false;
        memcpy(out, p, 5);
        p += 5; left -= 5; offset += 5;
        return true;
    }
    bool cstring(std::string &s, size_t limit = 4096) {
        size_t n = 0;
        while (n < left && n < limit && p[n]) n++;
        if (n >= left || n >= limit) return false;
        s.assign((const char *)p, n);
        return bytes(n + 1);
    }
};
struct Counts {
    long stri = 0, tabl = 0, tabi = 0, arry = 0, ntci = 0, clsi = 0, inst = 0;
    long weki = 0, func = 0, fnci = 0, clos = 0, cloi = 0, thrd = 0, thri = 0;
    long insi = 0, inre = 0, insr = 0, reft = 0, insc = 0, root = 0;
    long values = 0;
    long nativeBodies = 0;
    size_t nativeBytes = 0;
};
struct FunctionCounts {
    uint32_t instructions, literals, parameters, functions, outers, lines, locals, defaults;
};
static const uint32_t kOtString = 0x08000010;

// Full OT set from squirrel.h (_RT_* | flags); the u32 after an INSI payload
// types the NEXT record, so any member validates the boundary.
bool isOt(uint32_t v) {
    switch (v) {
    case 0x01000001:
    case 0x05000002:
    case 0x05000004:
    case 0x01000008:
    case 0x08000010:
    case 0x0A000020:
    case 0x08000040:
    case 0x0A000080:
    case 0x08000100:
    case 0x08000200:
    case 0x08000400:
    case 0x08000800:
    case 0x08001000:
    case 0x08002000:
    case 0x08004000:
    case 0x0A008000:
    case 0x08010000:
    case 0x08020000:
        return true;
    default:
        return false;
    }
}

// Values inside FUNC use a presence word, then a Squirrel OT. References
// carry a pool index; primitive values are inline. This is the same
// encoding in source/name, locals, literals, parameters and outers.
bool parseVmValue(Cursor &cur) {
    uint32_t present, ot;
    if (!cur.u32(present)) return false;
    if (present == 0xffffffff) return true; // unresolved object reference
    if (!cur.u32(ot)) return false;
    if (present == 0) {
        if (ot == 0x01000001 || ot == 0x00000800) return true; // null or userdata
        return (ot == 0x05000002 || ot == 0x05000004 || ot == 0x01000008) && cur.bytes(4);
    }
    return (present == 1 || present == 2) && isOt(ot) && ot != 0x01000001 &&
           ot != 0x05000002 && ot != 0x05000004 && ot != 0x01000008 && cur.bytes(4);
}

// WriteSaveData value grammar from savenutfunction.nut (keys 0/2; values
// 0..8, recursive). Shared by INRE fields and the CApp INSI table.
bool parseValue(Cursor &cur, char *error, size_t capacity, int depth = 0);
bool parseTable(Cursor &cur, char *error, size_t capacity, int depth = 0) {
    uint32_t n;
    if (!cur.u32(n) || n > 1000000) {
        snprintf(error, capacity, "Bad table length at %zu", cur.offset);
        return false;
    }
    for (uint32_t i = 0; i < n; ++i) {
        uint32_t kt;
        if (!cur.u32(kt)) {
            snprintf(error, capacity, "Truncated table key type at %zu", cur.offset);
            return false;
        }
        if (kt == 0) {
            uint32_t k;
            if (!cur.u32(k)) return false;
        } else if (kt == 2) {
            std::string k;
            if (!cur.cstring(k, 64 * 1024)) {
                snprintf(error, capacity, "Unterminated table key at %zu", cur.offset);
                return false;
            }
        } else {
            snprintf(error, capacity, "Unknown table key type %u at %zu", kt, cur.offset);
            return false;
        }
        if (!parseValue(cur, error, capacity, depth + 1)) return false;
    }
    return true;
}

bool parseValue(Cursor &cur, char *error, size_t capacity, int depth) {
    if (depth > 64) {
        snprintf(error, capacity, "WriteSaveData nesting too deep at %zu", cur.offset);
        return false;
    }
    uint32_t vt;
    if (!cur.u32(vt)) {
        snprintf(error, capacity, "Truncated value type at %zu", cur.offset);
        return false;
    }
    switch (vt) {
    case 0:
    case 1:
    case 5: {
        uint32_t v;
        if (!cur.u32(v)) {
            snprintf(error, capacity, "Truncated numeric value at %zu", cur.offset);
            return false;
        }
        return true;
    }
    case 2: {
        std::string s;
        if (!cur.cstring(s, 64 * 1024)) {
            snprintf(error, capacity, "Unterminated string value at %zu", cur.offset);
            return false;
        }
        return true;
    }
    case 8:
        return true;
    case 6:
        return cur.bytes(12);
    case 7:
        return cur.bytes(8);
    case 4: {
        uint32_t n;
        if (!cur.u32(n) || n > 1000000) {
            snprintf(error, capacity, "Bad array length at %zu", cur.offset);
            return false;
        }
        for (uint32_t i = 0; i < n; ++i)
            if (!parseValue(cur, error, capacity, depth + 1)) return false;
        return true;
    }
    case 3:
        return parseTable(cur, error, capacity, depth);
    default:
        snprintf(error, capacity, "Unknown WriteSaveData value type %u at %zu", vt, cur.offset - 4);
        return false;
    }
}

void countTag(Counts &c, const char t[5]) {
    if (!memcmp(t, "STRI", 5)) c.stri++;
    else if (!memcmp(t, "TABL", 5)) c.tabl++;
    else if (!memcmp(t, "TABI", 5)) c.tabi++;
    else if (!memcmp(t, "ARRY", 5)) c.arry++;
    else if (!memcmp(t, "NTCI", 5)) c.ntci++;
    else if (!memcmp(t, "CLSI", 5)) c.clsi++;
    else if (!memcmp(t, "INST", 5)) c.inst++;
    else if (!memcmp(t, "WEKI", 5)) c.weki++;
    else if (!memcmp(t, "FUNC", 5)) c.func++;
    else if (!memcmp(t, "FNCI", 5)) c.fnci++;
    else if (!memcmp(t, "CLOS", 5)) c.clos++;
    else if (!memcmp(t, "CLOI", 5)) c.cloi++;
    else if (!memcmp(t, "THRD", 5)) c.thrd++;
    else if (!memcmp(t, "THRI", 5)) c.thri++;
    else if (!memcmp(t, "INSI", 5)) c.insi++;
    else if (!memcmp(t, "INRE", 5)) c.inre++;
    else if (!memcmp(t, "INSR", 5)) c.insr++;
    else if (!memcmp(t, "REFT", 5)) c.reft++;
    else if (!memcmp(t, "INSC", 5)) c.insc++;
    else if (!memcmp(t, "ROOT", 5)) c.root++;
}

// Full-file tag inventory by scan (no payload parsing, exact).
// Unknown 4-caps+NUL sequences are game text (dialogue labels like
// BUTTON_STATES_DOWN end with DOWN\0 inside NUL-terminated inline strings),
// not records, so they are skipped exactly like the verified reference scan.
// This inventory is diagnostic; framing checks live in the walker below.
bool scanTags(const uint8_t *data, size_t size, Counts &c) {
    static const char *k[] = {"STRI", "TABL", "TABI", "ARRY", "NTCI", "CLSI", "INST", "WEKI",
                              "FUNC", "FNCI", "CLOS", "CLOI", "THRD", "THRI", "INSI", "INRE",
                              "INSR", "REFT", "INSC", "ROOT"};
    size_t i = 0;
    while (i + 5 <= size) {
        bool hit = false;
        if (data[i + 4] == 0) {
            for (auto s : k) {
                if (data[i] == (uint8_t)s[0] && data[i + 1] == (uint8_t)s[1] && data[i + 2] == (uint8_t)s[2] &&
                    data[i + 3] == (uint8_t)s[3]) {
                    char t[5];
                    memcpy(t, data + i, 5);
                    countTag(c, t);
                    hit = true;
                    break;
                }
            }
        }
        i += hit ? 5 : 1;
    }
    return true;
}

// Strict sequential walk over the verified prefix: header, string/fixed
// pools, INSI run and object bodies. THRD and native body contents are
// opaque, but their record boundaries are verified against stored offsets.
bool parsePrefix(const uint8_t *data, size_t size, Counts &c, uint32_t &a, uint32_t &b,
                 size_t &frontier, char *error, size_t capacity) {
    Cursor cur{data, size};
    std::vector<FunctionCounts> functions;
    std::vector<std::string> instanceClasses;
    size_t fileBase = 0;
    bool haveFileBase = false;
    char t[5];
    if (!cur.tag(t) || memcmp(t, "ROOT", 5)) {
        snprintf(error, capacity, "Snapshot does not start with ROOT");
        return false;
    }
    if (!cur.u32(a) || !cur.u32(b)) {
        snprintf(error, capacity, "Truncated ROOT header");
        return false;
    }
    if (!cur.tag(t) || memcmp(t, "INSC", 5)) {
        snprintf(error, capacity, "ROOT header not followed by INSC");
        return false;
    }
    while (cur.left > 0) {
        if (cur.isTag()) {
            size_t at = cur.offset;
            if (!cur.tag(t)) break;
            frontier = at;
            if (!memcmp(t, "ROOT", 5)) {
                snprintf(error, capacity, "Duplicate ROOT at %zu", cur.offset);
                return false;
            }
            if (!memcmp(t, "STRI", 5)) {
                c.stri++;
                uint32_t id, len;
                if (!cur.u32(id) || !cur.u32(len) || len > cur.left || len > 16 * 1024 * 1024) {
                    snprintf(error, capacity, "Truncated STRI payload at %zu", cur.offset);
                    return false;
                }
                if (!cur.bytes(len)) return false;
                if (!haveFileBase && id >= cur.offset) {
                    fileBase = id - cur.offset;
                    haveFileBase = true;
                }
                if (haveFileBase && id != fileBase + cur.offset) {
                    snprintf(error, capacity, "STRI id does not match its end at %zu", at);
                    return false;
                }
            } else if (!memcmp(t, "REFT", 5)) {
                c.reft++;
                // REFT has one OT_STRING for every STRI walked so far, then
                // OT_FUNCPROTO for the first FUNC. Both Windows saves agree.
                uint32_t ot;
                for (long i = 0; i < c.stri; ++i) {
                    if (!cur.u32(ot) || ot != kOtString) {
                        snprintf(error, capacity, "Invalid REFT string type at %zu", cur.offset);
                        return false;
                    }
                }
                if (!cur.u32(ot) || ot != 0x08002000) {
                    snprintf(error, capacity, "Invalid REFT function type at %zu", cur.offset);
                    return false;
                }
            } else if (!memcmp(t, "FNCI", 5)) {
                c.fnci++;
                uint32_t id, tail;
                FunctionCounts counts;
                if (!cur.u32(id) || !cur.u32(counts.instructions) || !cur.u32(counts.literals) ||
                    !cur.u32(counts.parameters) || !cur.u32(counts.functions) || !cur.u32(counts.outers) ||
                    !cur.u32(counts.lines) || !cur.u32(counts.locals) || !cur.u32(counts.defaults) ||
                    !cur.u32(tail) || !isOt(tail) || counts.instructions > 1000000 ||
                    counts.literals > 1000000 || counts.parameters > 1000000 ||
                    counts.functions > 1000000 || counts.outers > 1000000 ||
                    counts.lines > 1000000 || counts.locals > 1000000 || counts.defaults > 1000000) {
                    snprintf(error, capacity, "Truncated FNCI payload at %zu", cur.offset);
                    return false;
                }
                functions.push_back(counts);
            } else if (!memcmp(t, "FUNC", 5)) {
                if ((size_t)c.func >= functions.size()) {
                    snprintf(error, capacity, "FUNC without FNCI at %zu", at);
                    return false;
                }
                const auto &f = functions[(size_t)c.func++];
                uint32_t id, byteCount;
                if (!cur.u32(id) || !parseVmValue(cur) || !parseVmValue(cur) || !cur.u32(byteCount) ||
                    byteCount != f.instructions * 8 || !cur.bytes(byteCount + 32 + 12)) {
                    snprintf(error, capacity, "Invalid FUNC header at %zu", at);
                    return false;
                }
                for (uint32_t i = 0; i < f.locals; ++i) {
                    if (!parseVmValue(cur) || !cur.bytes(12)) {
                        snprintf(error, capacity, "Invalid FUNC local at %zu", cur.offset);
                        return false;
                    }
                }
                if (!cur.bytes((size_t)f.lines * 8) || !cur.bytes((size_t)f.instructions * 8)) {
                    snprintf(error, capacity, "Truncated FUNC debug data at %zu", cur.offset);
                    return false;
                }
                for (size_t i = 0, n = (size_t)f.literals + f.parameters + f.functions; i < n; ++i) {
                    if (!parseVmValue(cur)) {
                        snprintf(error, capacity, "Invalid FUNC value at %zu", cur.offset);
                        return false;
                    }
                }
                for (uint32_t i = 0; i < f.outers; ++i) {
                    if (!cur.bytes(4) || !parseVmValue(cur) || !parseVmValue(cur)) {
                        snprintf(error, capacity, "Invalid FUNC outer at %zu", cur.offset);
                        return false;
                    }
                }
                if (!cur.bytes((size_t)f.defaults * 4)) {
                    snprintf(error, capacity, "Truncated FUNC defaults at %zu", cur.offset);
                    return false;
                }
            } else if (!memcmp(t, "INST", 5)) {
                c.inst++;
                uint32_t id, count;
                if (!cur.u32(id) || !cur.u32(count) || count > 100000) {
                    snprintf(error, capacity, "Invalid INST header at %zu", at);
                    return false;
                }
                for (uint32_t i = 0; i < count; ++i) {
                    uint32_t length;
                    if (!cur.u32(length) || length > 65536 || !cur.bytes(length) || !parseVmValue(cur)) {
                        snprintf(error, capacity, "Invalid INST slot at %zu", cur.offset);
                        return false;
                    }
                }
            } else if (!memcmp(t, "CLOS", 5)) {
                c.clos++;
                uint32_t id, count;
                if (!cur.u32(id) || !parseVmValue(cur) || !cur.u32(count) || count > 100000) {
                    snprintf(error, capacity, "Invalid CLOS header at %zu", at);
                    return false;
                }
                for (uint32_t i = 0; i < count; ++i) {
                    if (!parseVmValue(cur)) {
                        snprintf(error, capacity, "Invalid CLOS outer at %zu", cur.offset);
                        return false;
                    }
                }
                if (!cur.u32(count) || count > 100000) {
                    snprintf(error, capacity, "Invalid CLOS defaults count at %zu", cur.offset);
                    return false;
                }
                for (uint32_t i = 0; i < count; ++i) {
                    if (!parseVmValue(cur)) {
                        snprintf(error, capacity, "Invalid CLOS default at %zu", cur.offset);
                        return false;
                    }
                }
            } else if (!memcmp(t, "ARRY", 5)) {
                c.arry++;
                uint32_t id, count;
                if (!cur.u32(id) || !cur.u32(count) || count > 1000000) {
                    snprintf(error, capacity, "Invalid ARRY header at %zu", at);
                    return false;
                }
                for (uint32_t i = 0; i < count; ++i) {
                    if (!parseVmValue(cur)) {
                        snprintf(error, capacity, "Invalid ARRY value at %zu", cur.offset);
                        return false;
                    }
                }
            } else if (!memcmp(t, "TABL", 5)) {
                c.tabl++;
                uint32_t id, count;
                if (!cur.u32(id) || !cur.u32(count) || count > 1000000) {
                    snprintf(error, capacity, "Invalid TABL header at %zu", at);
                    return false;
                }
                for (uint32_t i = 0; i < count; ++i) {
                    if (!parseVmValue(cur) || !parseVmValue(cur)) {
                        snprintf(error, capacity, "Invalid TABL entry at %zu", cur.offset);
                        return false;
                    }
                }
                if (!parseVmValue(cur)) {
                    snprintf(error, capacity, "Invalid TABL delegate at %zu", cur.offset);
                    return false;
                }
            } else if (!memcmp(t, "THRD", 5)) {
                if (!haveFileBase) {
                    snprintf(error, capacity, "THRD has no established file offset at %zu", at);
                    return false;
                }
                c.thrd++;
                uint32_t id;
                if (!cur.u32(id) || id < fileBase || (size_t)(id - fileBase) < cur.offset ||
                    (size_t)(id - fileBase) > size || !cur.bytes((size_t)(id - fileBase) - cur.offset)) {
                    snprintf(error, capacity, "Invalid THRD boundary at %zu", at);
                    return false;
                }
            } else if (!memcmp(t, "INSR", 5)) {
                c.insr++;
                uint32_t id;
                if (!cur.u32(id)) {
                    snprintf(error, capacity, "Truncated INSR at %zu", at);
                    return false;
                }
            } else if (!memcmp(t, "INRE", 5)) {
                c.inre++;
                uint32_t id;
                if (!cur.u32(id)) {
                    snprintf(error, capacity, "Truncated INRE at %zu", at);
                    return false;
                }
                if (!cur.left) {
                    if (!haveFileBase || id != fileBase + size) {
                        snprintf(error, capacity, "Invalid final INRE sentinel at %zu", at);
                        return false;
                    }
                    continue;
                }
                if (!haveFileBase || id < fileBase || (size_t)(id - fileBase) < cur.offset ||
                    (size_t)(id - fileBase) > size - 4) {
                    snprintf(error, capacity, "Invalid INRE order offset at %zu", at);
                    return false;
                }
                size_t stateLength = (size_t)(id - fileBase) - cur.offset;
                if (stateLength) {
                    Cursor state{cur.p, stateLength};
                    if (!parseTable(state, error, capacity)) return false;
                    // CNutBase appends its own binary body after the script
                    // state table. The INRE id fixes the order word.
                    if (state.left % 4) {
                        snprintf(error, capacity, "Unaligned INRE native body at %zu", at);
                        return false;
                    }
                    if (state.left) {
                        size_t index = (size_t)c.inre - 1;
                        if (index >= instanceClasses.size() || instanceClasses[index] != "CNutBase") {
                            snprintf(error, capacity, "INRE native body without CNutBase at %zu", at);
                            return false;
                        }
                        Cursor native{state.p, state.left};
                        uint32_t next, self, empty;
                        size_t absolute = fileBase + cur.offset + state.offset;
                        if (!native.u32(next) || !native.u32(self) || !native.u32(empty) ||
                            next != absolute + 12 || self != absolute + 4 || empty != 0) {
                            snprintf(error, capacity, "Invalid INRE native header at %zu", at);
                            return false;
                        }
                        c.nativeBodies++;
                        c.nativeBytes += state.left;
                    }
                    cur.bytes(stateLength);
                }
                uint32_t order;
                if (!cur.u32(order)) {
                    snprintf(error, capacity, "Truncated INRE order at %zu", at);
                    return false;
                }
                if (cur.left < 5 || memcmp(cur.p, "INRE", 5)) {
                    snprintf(error, capacity, "INRE order not followed by next record at %zu", at);
                    return false;
                }
            } else if (!memcmp(t, "CLOI", 5)) {
                c.cloi++;
                // tag + id + u32 + (OT_FUNCPROTO + proto id); closures with
                // upvalues append more and stop the walk loudly below.
                if (!cur.bytes(4 + 12)) {
                    snprintf(error, capacity, "Truncated CLOI payload at %zu", cur.offset);
                    return false;
                }
            } else if (!memcmp(t, "TABI", 5)) {
                c.tabi++;
                // tag + id + u32 node index; the OT node belongs to the next
                // record, never to TABI (verified at the TABI->REFT seam).
                if (!cur.bytes(4 + 4)) {
                    snprintf(error, capacity, "Truncated TABI payload at %zu", cur.offset);
                    return false;
                }
            } else if (!memcmp(t, "WEKI", 5)) {
                c.weki++;
                if (!cur.bytes(4 + 16)) {
                    snprintf(error, capacity, "Truncated WEKI payload at %zu", cur.offset);
                    return false;
                }
            } else if (!memcmp(t, "THRI", 5)) {
                c.thri++;
                if (!cur.bytes(4 + 8)) {
                    snprintf(error, capacity, "Truncated THRI payload at %zu", cur.offset);
                    return false;
                }
            } else if (!memcmp(t, "NTCI", 5) || !memcmp(t, "CLSI", 5)) {
                bool isNtci = !memcmp(t, "NTCI", 5);
                if (isNtci) c.ntci++;
                else c.clsi++;
                uint32_t id;
                if (!cur.u32(id)) {
                    snprintf(error, capacity, "Truncated id at %zu", cur.offset);
                    return false;
                }
                if (cur.left >= 4) {
                    uint32_t maybeOt = uint32_t(cur.p[0]) | (uint32_t(cur.p[1]) << 8) |
                                       (uint32_t(cur.p[2]) << 16) | (uint32_t(cur.p[3]) << 24);
                    if (maybeOt == kOtString) {
                        // Inline pool string: OT + len + exact bytes, NO NUL
                        // (same convention as STRI; the 00 after the bytes
                        // opens the next OT node). Verified by OT_TABLE
                        // alignment at the CLSI->TABI seam in both saves.
                        cur.bytes(4);
                        uint32_t len;
                        if (!cur.u32(len) || len >= 4096 || len > cur.left) {
                            snprintf(error, capacity, "Bad inline string length at %zu", cur.offset);
                            return false;
                        }
                        if (!cur.bytes(len)) return false;
                        continue;
                    }
                }
                if (!isNtci) {
                    snprintf(error, capacity, "CLSI without inline string at %zu", cur.offset);
                    return false;
                }
                if (!cur.bytes(8)) {
                    snprintf(error, capacity, "Truncated NTCI payload at %zu", cur.offset);
                    return false;
                }
            } else if (!memcmp(t, "INSI", 5)) {
                c.insi++;
                uint32_t id;
                std::string c1;
                if (!cur.u32(id) || !cur.cstring(c1)) {
                    snprintf(error, capacity, "Truncated INSI class at %zu", cur.offset);
                    return false;
                }
                // Payload mirrors InstanceRecreateSaveCallback: scripts carry
                // path, CNutBase nuts carry subclass + instance name, CWatcher
                // nuts carry subtype, CApp carries its file-list table,
                // native objects a bare class name. The OT check below
                // validates each shape.
                if (c1 == "CScript" || c1 == "CWatcher") {
                    std::string path;
                    if (!cur.cstring(path)) {
                        snprintf(error, capacity, "Truncated INSI path at %zu", cur.offset);
                        return false;
                    }
                } else if (c1 == "CNutBase") {
                    std::string sub, name;
                    if (!cur.cstring(sub) || !cur.cstring(name)) {
                        snprintf(error, capacity, "Truncated INSI names at %zu", cur.offset);
                        return false;
                    }
                } else if (c1 == "CApp") {
                    if (!parseTable(cur, error, capacity)) return false;
                }
                uint32_t ot;
                if (!cur.u32(ot) || !isOt(ot)) {
                    snprintf(error, capacity, "INSI not followed by OT node at %zu", cur.offset);
                    return false;
                }
                instanceClasses.push_back(c1);
            } else {
                frontier = at;
                snprintf(error, capacity, "Frontier: %c%c%c%c at %zu needs inner-format support",
                         t[0], t[1], t[2], t[3], at);
                return false;
            }
        } else {
            uint32_t v;
            if (!cur.u32(v)) {
                snprintf(error, capacity, "Truncated value node at %zu", cur.offset);
                return false;
            }
        }
    }
    frontier = cur.offset;
    return true;
}
} // namespace

std::vector<unsigned char> tn_decode_mwcf_shared(const uint8_t *data, size_t size) {
    std::vector<unsigned char> bytes(data, data + size);
    if (bytes.size() < 4 || memcmp(bytes.data(), "MWCF", 4)) return bytes;
    if (bytes.size() < 9 || bytes[4] != 0) throw std::runtime_error("Invalid MWCF save header");
    auto word = [&](size_t p) -> uint32_t {
        return uint32_t(bytes[p]) | uint32_t(bytes[p + 1]) << 8 | uint32_t(bytes[p + 2]) << 16 | uint32_t(bytes[p + 3]) << 24;
    };
    size_t total = word(5), position = 9;
    if (total > 64 * 1024 * 1024) throw std::runtime_error("Decoded save exceeds 64 MiB");
    std::vector<unsigned char> output;
    while (position < bytes.size()) {
        if (bytes.size() - position < 13 || memcmp(bytes.data() + position, "BLCK\0", 5))
            throw std::runtime_error("Invalid MWCF block header");
        size_t packed = word(position + 5), unpacked = word(position + 9);
        position += 13;
        if (!packed || !unpacked || packed > bytes.size() - position || unpacked > total - output.size())
            throw std::runtime_error("Invalid MWCF block size");
        size_t start = output.size();
        output.resize(start + unpacked);
        if (tn_zstd(bytes.data() + position, packed, output.data() + start, unpacked))
            throw std::runtime_error("Invalid MWCF Zstandard block");
        position += packed;
    }
    if (output.size() != total) throw std::runtime_error("Truncated MWCF save");
    return output;
}

uint8_t *tn_mwcf_decode(const uint8_t *data, size_t size, size_t *out_size, char *error, size_t capacity) {
    if (!data || !out_size) return nullptr;
    try {
        auto out = tn_decode_mwcf_shared(data, size);
        uint8_t *ret = (uint8_t *)malloc(out.empty() ? 1 : out.size());
        if (!ret) throw std::runtime_error("Out of memory");
        if (!out.empty()) memcpy(ret, out.data(), out.size());
        *out_size = out.size();
        return ret;
    } catch (const std::exception &e) {
        if (capacity) {
            strncpy(error, e.what(), capacity - 1);
            error[capacity - 1] = 0;
        }
        return nullptr;
    }
}

static char *allocSummary(const Counts &c, uint32_t a, uint32_t b, const char *extra) {    char *out = (char *)malloc(2048);
    if (!out) return nullptr;
    snprintf(out, 2048,
             "ROOT_A=%u;ROOT_B=%u;STRI=%ld;TABI=%ld;TABL=%ld;ARRY=%ld;NTCI=%ld;CLSI=%ld;INST=%ld;"
             "WEKI=%ld;FUNC=%ld;FNCI=%ld;CLOS=%ld;CLOI=%ld;THRD=%ld;THRI=%ld;INSI=%ld;INRE=%ld;"
             "INSR=%ld;REFT=%ld;INSC=%ld;ROOT=%ld;NATIVE_BODIES=%ld;NATIVE_BYTES=%zu;%s",
             a, b, c.stri, c.tabi, c.tabl, c.arry, c.ntci, c.clsi, c.inst, c.weki, c.func,
             c.fnci, c.clos, c.cloi, c.thrd, c.thri, c.insi, c.inre, c.insr, c.reft, c.insc,
             c.root, c.nativeBodies, c.nativeBytes, extra ? extra : "");
    return out;
}

// Full-file tag inventory plus structural walk. A failed walk returns its
// frontier and progress counters; CLEAN means framed to EOF, not restorable.
char *tn_snapshot_summary(const uint8_t *data, size_t size, char *error, size_t capacity) {
    if (!data) {
        if (capacity) snprintf(error, capacity, "No snapshot data");
        return nullptr;
    }
    try {
        Counts scanned;
        if (!scanTags(data, size, scanned)) {
            if (capacity) snprintf(error, capacity, "Unknown tag bytes in snapshot");
            return nullptr;
        }
        uint32_t a = 0, b = 0;
        size_t frontier = 0;
        char local[1024] = {};
        Counts walked;
        bool clean = parsePrefix(data, size, walked, a, b, frontier, local, sizeof(local));
        if (!clean && walked.stri == 0) {
            // Header itself unreadable: real corruption, not a frontier.
            if (capacity) {
                strncpy(error, local, capacity - 1);
                error[capacity - 1] = 0;
            }
            return nullptr;
        }
        char extra[1280];
        // local carries the stop reason (frontier note or framing error).
        snprintf(extra, sizeof(extra), "%s=%zu;WALKED_STRI=%ld;WALKED_FNS=%ld;WALKED_FUNC=%ld;WALKED_INST=%ld;WALKED_CLOS=%ld;WALKED_ARRY=%ld;WALKED_THRD=%ld;WALKED_INSI=%ld;WALKED_INRE=%ld;WALKED_REFT=%ld;NOTE=%.200s",
                 clean ? "CLEAN" : "FRONTIER", clean ? size : frontier, walked.stri, walked.fnci,
                 walked.func, walked.inst, walked.clos, walked.arry, walked.thrd, walked.insi, walked.inre, walked.reft, clean ? "complete" : local);
        scanned.nativeBodies = walked.nativeBodies;
        scanned.nativeBytes = walked.nativeBytes;
        char *out = allocSummary(scanned, a, b, extra);
        if (!out) throw std::runtime_error("Out of memory");
        return out;
    } catch (const std::exception &e) {
        if (capacity) {
            strncpy(error, e.what(), capacity - 1);
            error[capacity - 1] = 0;
        }
        return nullptr;
    }
}

// Tail scan from INSR: exact section census without payload parsing.
// Sections are segmented by INRE tags: 13-byte compact (tag+rid+order),
// 9-byte terminator (tag+rid at EOF), anything else stateful.
char *tn_snapshot_tail_summary(const uint8_t *data, size_t size, char *error, size_t capacity) {
    if (!data) {
        if (capacity) snprintf(error, capacity, "No snapshot data");
        return nullptr;
    }
    try {
        // Locate INSR.
        size_t insr = size;
        for (size_t i = 0; i + 5 <= size; ++i) {
            if (data[i + 4] == 0 && data[i] == 'I' && data[i + 1] == 'N' && data[i + 2] == 'S' &&
                data[i + 3] == 'R') {
                insr = i;
                break;
            }
        }
        if (insr == size) {
            if (capacity) snprintf(error, capacity, "No INSR in snapshot");
            return nullptr;
        }
        // Collect INRE tag offsets.
        std::vector<size_t> tags;
        for (size_t i = 0; i + 5 <= size; ++i) {
            if (data[i + 4] == 0 && data[i] == 'I' && data[i + 1] == 'N' && data[i + 2] == 'R' &&
                data[i + 3] == 'E')
                tags.push_back(i);
        }
        if (tags.empty() || tags.front() < insr) {
            if (capacity) snprintf(error, capacity, "INRE tags misplaced");
            return nullptr;
        }
        long compact = 0, stateful = 0, term = 0;
        uint32_t firstOrder = 0;
        bool haveFirst = false;
        for (size_t k = 0; k < tags.size(); ++k) {
            size_t s = tags[k];
            size_t e = (k + 1 < tags.size()) ? tags[k + 1] : size;
            size_t len = e - s;
            if (len == 9 && e == size) {
                term++;
                continue;
            }
            if (len == 13) {
                uint32_t o = uint32_t(data[s + 9]) | (uint32_t(data[s + 10]) << 8) |
                             (uint32_t(data[s + 11]) << 16) | (uint32_t(data[s + 12]) << 24);
                if (!haveFirst) {
                    firstOrder = o;
                    haveFirst = true;
                }
                compact++;
                continue;
            }
            if (len > 13) {
                stateful++;
                continue;
            }
            if (capacity) snprintf(error, capacity, "Truncated INRE section %zu (len %zu)", k, len);
            return nullptr;
        }
        char *out = (char *)malloc(1024);
        if (!out) throw std::runtime_error("Out of memory");
        snprintf(out, 1024, "INSR=%zu;INRE=%zu;COMPACT=%ld;STATEFUL=%ld;TERM=%ld;FIRST_ORDER=%u", insr,
                 tags.size(), compact, stateful, term, firstOrder);
        return out;
    } catch (const std::exception &e) {
        if (capacity) {
            strncpy(error, e.what(), capacity - 1);
            error[capacity - 1] = 0;
        }
        return nullptr;
    }
}

// frames.npf (MWCF or plain) -> where the VM snapshot starts, if at all.
// Port saves written before snapshot support contain only the
// WriteSaveDataTable prefix (Version/backlog) and no ROOT section, so
// DeserializeRootTable has nothing to restore. This helper reports that
// boundary strictly without guessing any snapshot grammar.
char *tn_frames_summary(const uint8_t *data, size_t size, char *error, size_t capacity) {
    if (!data && size != 0) {
        if (capacity) snprintf(error, capacity, "No frames data");
        return nullptr;
    }
    try {
        auto decoded = tn_decode_mwcf_shared(data ? data : reinterpret_cast<const uint8_t *>(""), size);
        if (decoded.size() > 64 * 1024 * 1024) throw std::runtime_error("Decoded frames exceed 64 MiB");
        size_t at = decoded.size();
        for (size_t i = 0; i + 5 <= decoded.size(); ++i) {
            if (decoded[i] == 'R' && decoded[i + 1] == 'O' && decoded[i + 2] == 'O' &&
                decoded[i + 3] == 'T' && decoded[i + 4] == 0) {
                at = i;
                break;
            }
        }
        char *out = (char *)malloc(256);
        if (!out) throw std::runtime_error("Out of memory");
        if (at == decoded.size())
            snprintf(out, 256, "DECODED=%zu;HAS_SNAPSHOT=0;PREFIX=%zu;SNAPSHOT=0", decoded.size(), decoded.size());
        else
            snprintf(out, 256, "DECODED=%zu;HAS_SNAPSHOT=1;PREFIX=%zu;SNAPSHOT=%zu", decoded.size(), at,
                     decoded.size() - at);
        return out;
    } catch (const std::exception &e) {
        if (capacity) {
            strncpy(error, e.what(), capacity - 1);
            error[capacity - 1] = 0;
        }
        return nullptr;
    }
}

// Strict WriteSaveDataTable validator (INRE state + CApp INSI table grammar
// from savenutfunction.nut: u32 count, keys 0/2, values 0..8 recursive).
// Exact consumption is required: trailing bytes fail instead of being ignored.
char *tn_writesavedata_validate(const uint8_t *data, size_t size, char *error, size_t capacity) {
    if (!data && size != 0) {
        if (capacity) snprintf(error, capacity, "No table data");
        return nullptr;
    }
    try {
        if (size < 4) throw std::runtime_error("Bad table length at 0");
        uint32_t entries = uint32_t(data[0]) | (uint32_t(data[1]) << 8) | (uint32_t(data[2]) << 16) |
                           (uint32_t(data[3]) << 24);
        if (entries > 1000000) throw std::runtime_error("Bad table length at 0");
        Cursor cur{data, size};
        if (!parseTable(cur, error, capacity)) return nullptr;
        if (cur.left != 0) {
            snprintf(error, capacity, "Trailing table bytes at %zu", cur.offset);
            return nullptr;
        }
        char *out = (char *)malloc(64);
        if (!out) throw std::runtime_error("Out of memory");
        snprintf(out, 64, "ENTRIES=%u", entries);
        return out;
    } catch (const std::exception &e) {
        if (capacity) {
            strncpy(error, e.what(), capacity - 1);
            error[capacity - 1] = 0;
        }
        return nullptr;
    }
}
