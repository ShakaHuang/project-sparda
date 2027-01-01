/* DMC5 flicker on Mali with DXVK 1.9.2 / 2.6.9.
 *
 * Two of the game's compute shaders compact its draw lists in 32-thread groups, using one
 * groupshared word as a 32-lane ballot with no barrier:
 *     for (i = tid; ; i += 32) { g = 0; if (i < n) ...; InterlockedOr(g, bit); m = g; ...; if (i >= n) break; }
 * That holds only on a 32-wide subgroup. Mali runs 16, so objects drop out of the draw list.
 *
 * MaliBridge's "lockstep" rewrite fixes this for DXVK 3.2.1, whose SPIR-V keeps i in an OpPhi. The
 * older DXBC compiler (1.9.2, 2.6.9) keeps registers in Private variables, which it does not
 * recognise. This is the same rewrite for that form:
 *   1. the exit test uses (i - tid) instead of i, so all 32 invocations run the same number of
 *      iterations, as the lanes of one 32-wide wave did;
 *   2. workgroup control barriers go between conflicting groupshared accesses, outside any
 *      per-invocation branch.
 * A module that does not match every condition is left untouched. */
#pragma once

#include <cstdint>
#include <cstring>
#include <map>
#include <set>
#include <vector>

namespace dmc5flicker {

enum : uint32_t {
    kEntryPoint = 15, kExecutionMode = 16, kTypeInt = 21, kTypePointer = 32, kConstant = 43,
    kFunction = 54, kFunctionEnd = 56, kVariable = 59, kLoad = 61, kStore = 62, kAccessChain = 65,
    kInBoundsAccessChain = 66, kDecorate = 71, kVectorShuffle = 79, kCompositeExtract = 81,
    kCompositeInsert = 82, kBitcast = 124, kIAdd = 128, kISub = 130, kSelect = 169, kINotEqual = 171,
    kUGreaterThanEqual = 174, kControlBarrier = 224, kAtomicLoad = 227, kAtomicStore = 228,
    kAtomicOr = 241, kLoopMerge = 246, kSelectionMerge = 247, kLabel = 248, kBranch = 249,
    kBranchConditional = 250, kSwitch = 251, kKill = 252, kReturn = 253, kReturnValue = 254,
    kUnreachable = 255,
};
enum : uint32_t { kRead = 1, kWrite = 2, kAtomic = 4 };

struct Module {
    const uint32_t* c;
    size_t n;
    std::map<uint32_t, size_t> def;        /* result id -> instruction (the ops traced below) */
    std::map<uint32_t, uint32_t> constant; /* id -> value, 32-bit unsigned constants */
    std::set<uint32_t> groupshared;        /* Workgroup variables */
    std::set<uint32_t> regs;               /* Private / Function variables */
    std::map<uint32_t, uint32_t> shared;   /* pointer id -> Workgroup variable */
    std::set<uint32_t> regChains;          /* access chains into registers: (chain, var) */
    std::map<uint32_t, uint32_t> chainBase;
    uint32_t uintType = 0, tidVar = 0, tidType = 0;

    uint32_t op(size_t i) const { return c[i] & 0xffff; }
    uint32_t len(size_t i) const { return c[i] >> 16; }
    /* the defining instruction of id, if it is the given op */
    size_t is(uint32_t id, uint32_t want) const {
        auto it = def.find(id);
        return it != def.end() && op(it->second) == want ? it->second : 0;
    }
    uint32_t skipCast(uint32_t id) const {
        while (size_t d = is(id, kBitcast)) id = c[d + 3];
        return id;
    }
    /* id == (bitcast of) component `comp` of a load of variable `var` */
    bool component(uint32_t id, uint32_t* var, uint32_t* comp) const {
        size_t e = is(skipCast(id), kCompositeExtract);
        if (!e || len(e) != 5) return false;
        size_t l = is(c[e + 3], kLoad);
        if (!l) return false;
        *var = c[l + 3];
        *comp = c[e + 4];
        return true;
    }
    /* does `store var, value` change component comp? *single: the value put there, if plain */
    bool changes(uint32_t var, uint32_t comp, uint32_t value, uint32_t* single) const {
        *single = 0;
        if (size_t ins = is(value, kCompositeInsert)) {
            size_t base = is(c[ins + 4], kLoad);
            if (len(ins) != 6 || !base || c[base + 3] != var) return true;
            if (c[ins + 5] != comp) return false;
            *single = c[ins + 3];
            return true;
        }
        if (size_t sh = is(value, kVectorShuffle)) {
            size_t a = is(c[sh + 3], kLoad);
            if (!a || c[a + 3] != var || comp + 5 >= len(sh)) return true;
            return c[sh + 5 + comp] != comp;
        }
        return true;
    }
};

inline bool parse(Module& m, uint32_t* entry) {
    bool ls32 = false;
    int entries = 0;
    for (size_t i = 5; i < m.n;) {
        uint32_t o = m.op(i), l = m.len(i);
        if (!l || i + l > m.n) return false;
        const uint32_t* w = m.c + i + 1;
        switch (o) {
        case kEntryPoint: if (l >= 3 && w[0] == 5 /* GLCompute */) { *entry = w[1]; entries++; } break;
        case kExecutionMode: if (l == 6 && w[1] == 17 /* LocalSize */) ls32 = w[2] == 32 && w[3] == 1 && w[4] == 1; break;
        case kDecorate: if (l == 4 && w[1] == 11 /* BuiltIn */ && w[2] == 27 /* LocalInvocationId */) m.tidVar = w[0]; break;
        case kTypeInt: if (l == 4 && w[1] == 32 && w[2] == 0) m.uintType = w[0]; break;
        case kConstant: if (l == 4 && w[0] == m.uintType) m.constant[w[1]] = w[2]; break;
        case kVariable:
            if (l < 4) break;
            if (w[2] == 4 /* Workgroup */) { m.groupshared.insert(w[1]); m.shared[w[1]] = w[1]; }
            if (w[2] == 6 /* Private */ || w[2] == 7 /* Function */) m.regs.insert(w[1]);
            break;
        case kAccessChain: case kInBoundsAccessChain:
            if (l >= 4) {
                if (m.shared.count(w[2])) m.shared[w[1]] = m.shared[w[2]];
                if (m.regs.count(w[2])) m.chainBase[w[1]] = w[2];
            }
            break;
        case kLoad: if (l >= 4) { m.def[w[1]] = i; if (w[2] == m.tidVar) m.tidType = w[0]; } break;
        case kVectorShuffle: case kCompositeExtract: case kCompositeInsert: case kBitcast: case kIAdd:
        case kSelect: case kINotEqual: case kUGreaterThanEqual:
            if (l >= 4) m.def[w[1]] = i;
            break;
        default: break;
        }
        i += l;
    }
    return entries == 1 && ls32 && m.tidVar && m.uintType && !m.groupshared.empty();
}

/* what one instruction does to groupshared memory */
inline void accesses(const Module& m, size_t i, std::map<uint32_t, uint32_t>& out) {
    uint32_t o = m.op(i), l = m.len(i);
    const uint32_t* w = m.c + i + 1;
    auto add = [&](uint32_t word, uint32_t kind) {
        if (word + 1 >= l) return;
        auto it = m.shared.find(w[word]);
        if (it != m.shared.end()) out[it->second] |= kind;
    };
    if (o == kLoad || o == kAtomicLoad) add(2, kRead);
    else if (o == kStore || o == kAtomicStore) add(0, kWrite);
    else if (o >= 229 && o <= 242) add(2, kAtomic);
}

inline bool conflicts(uint32_t now, uint32_t pending) {
    return ((now & kRead) && (pending & (kWrite | kAtomic))) ||
           ((now & kWrite) && (pending & (kRead | kWrite | kAtomic))) ||
           ((now & kAtomic) && (pending & (kRead | kWrite)));
}

struct LoopFix {
    size_t cmp = 0;               /* the OpUGreaterThanEqual of the exit test */
    std::vector<size_t> barriers; /* a barrier goes before each of these instructions */
};

/* header: the loop header's OpLabel, lm: its OpLoopMerge, end: the merge block's OpLabel */
inline bool analyse(const Module& m, size_t fstart, size_t header, size_t lm, size_t end, LoopFix& fix) {
    uint32_t merge = m.c[lm + 1];
    /* the one way out: a block that is the true side of `if (i >= n)` and ends in `break` */
    uint32_t block = 0, exitBlock = 0;
    int exits = 0;
    bool hasShared = false;
    for (size_t i = header; i < end; i += m.len(i)) {
        uint32_t o = m.op(i);
        std::map<uint32_t, uint32_t> a;
        accesses(m, i, a);
        hasShared |= !a.empty();
        if (o == kLabel) block = m.c[i + 1];
        if (o == kKill || o == kReturn || o == kReturnValue || o == kUnreachable || o == kSwitch) return false;
        if (o == kBranch && m.c[i + 1] == merge) { exitBlock = block; exits++; }
        if (o == kBranchConditional && (m.c[i + 2] == merge || m.c[i + 3] == merge)) return false;
    }
    if (!hasShared || exits != 1) return false;
    size_t branch = 0;
    for (size_t i = header; i < end; i += m.len(i))
        if (m.op(i) == kBranchConditional && m.c[i + 2] == exitBlock) { if (branch) return false; branch = i; }
    if (!branch) return false;

    /* the branch condition back to the comparison: cond = (reg.k != 0), reg.k = cmp ? ~0 : 0 */
    size_t ne = m.is(m.c[branch + 1], kINotEqual);
    uint32_t cvar = 0, ccomp = 0;
    if (!ne || !m.component(m.c[ne + 3], &cvar, &ccomp)) return false;
    uint32_t stored = 0;
    for (size_t i = header; i < branch; i += m.len(i))
        if (m.op(i) == kStore && m.c[i + 1] == cvar) {
            uint32_t one = 0;
            if (m.changes(cvar, ccomp, m.c[i + 2], &one)) stored = one;
        }
    size_t sel = stored ? m.is(m.skipCast(stored), kSelect) : 0;
    size_t cmp = sel ? m.is(m.c[sel + 3], kUGreaterThanEqual) : 0;
    if (!cmp) return false;
    uint32_t ivar = 0, icomp = 0, nvar = 0, ncomp = 0;
    if (!m.component(m.c[cmp + 3], &ivar, &icomp) || !m.component(m.c[cmp + 4], &nvar, &ncomp)) return false;
    size_t icast = m.is(m.c[cmp + 3], kBitcast);
    if (!icast || m.c[icast + 1] != m.uintType || !m.regs.count(ivar) || !m.regs.count(nvar)) return false;
    for (const auto& ch : m.chainBase)
        if (ch.second == ivar || ch.second == nvar) return false;

    /* in the loop: i changes once, by +32; n not at all */
    int steps = 0;
    for (size_t i = header; i < end; i += m.len(i)) {
        if (m.op(i) != kStore) continue;
        uint32_t one = 0;
        if (m.c[i + 1] == nvar && m.changes(nvar, ncomp, m.c[i + 2], &one)) return false;
        if (m.c[i + 1] != ivar || !m.changes(ivar, icomp, m.c[i + 2], &one)) continue;
        size_t add = one ? m.is(m.skipCast(one), kIAdd) : 0;
        if (!add || i < cmp) return false;
        uint32_t v = 0, k = 0;
        auto step = m.constant.find(m.skipCast(m.c[add + 4]));
        if (!m.component(m.c[add + 3], &v, &k) || v != ivar || k != icomp || step == m.constant.end() || step->second != 32)
            return false;
        steps++;
    }
    if (steps != 1) return false;

    /* before the loop: i starts at LocalInvocationId.x, and no construct is open around the loop */
    uint32_t start = 0;
    std::vector<uint32_t> open;
    for (size_t i = fstart; i < header; i += m.len(i)) {
        uint32_t o = m.op(i);
        if (o == kSelectionMerge || o == kLoopMerge) open.push_back(m.c[i + 1]);
        if (o == kLabel && !open.empty() && open.back() == m.c[i + 1]) open.pop_back();
        if (o == kStore && m.c[i + 1] == ivar) {
            uint32_t one = 0;
            if (m.changes(ivar, icomp, m.c[i + 2], &one)) start = one;
        }
    }
    if (!open.empty() && open.back() == m.c[header + 1]) open.pop_back();
    size_t ext = start ? m.is(m.skipCast(start), kCompositeExtract) : 0;
    size_t tid = ext && m.c[ext + 4] == 0 ? m.is(m.c[ext + 3], kLoad) : 0;
    if (!open.empty() || !tid || m.c[tid + 3] != m.tidVar) return false;

    /* barriers: walk the loop's top level; a whole if/loop counts as one step */
    std::map<uint32_t, uint32_t> pending;
    bool first = true;
    for (size_t i = lm + m.len(lm); i < end;) {
        size_t from = i;
        std::map<uint32_t, uint32_t> now;
        if (m.op(i) == kSelectionMerge || m.op(i) == kLoopMerge) {
            uint32_t label = m.c[i + 1];
            for (; i < end && !(m.op(i) == kLabel && m.c[i + 1] == label); i += m.len(i)) accesses(m, i, now);
            if (m.op(from) == kLoopMerge) return false; /* nested loop at the top level: not this shader */
        } else {
            if (m.op(i) == kControlBarrier) pending.clear();
            accesses(m, i, now);
            i += m.len(i);
        }
        if (now.empty()) continue;
        bool need = first; /* the first access also orders against the previous iteration */
        for (const auto& a : now) need |= conflicts(a.second, pending[a.first]);
        if (need) {
            fix.barriers.push_back(from);
            pending.clear();
            first = false;
        }
        for (const auto& a : now) pending[a.first] |= a.second;
    }
    fix.cmp = cmp;
    return true;
}

/* Returns the number of loops rewritten (0: `out` unused). */
inline unsigned rewrite(const uint32_t* code, size_t bytes, std::vector<uint32_t>& out) {
    Module m{code, bytes / 4};
    if (m.n < 5 || (bytes & 3) || code[0] != 0x07230203u) return 0;
    uint32_t entry = 0;
    if (!parse(m, &entry) || !m.tidType) return 0;
    bool ballot = false;
    for (size_t i = 5; i < m.n; i += m.len(i))
        ballot |= m.op(i) == kAtomicOr && m.shared.count(code[i + 3]) != 0;
    if (!ballot) return 0;

    /* the loops, in every function (DXVK puts the shader body in cs_main) */
    std::vector<LoopFix> fixes;
    size_t fstart = 0, label = 0, firstFunction = 0;
    for (size_t i = 5; i < m.n; i += m.len(i)) {
        uint32_t o = m.op(i);
        if (o == kFunction) { fstart = i; if (!firstFunction) firstFunction = i; }
        if (o == kLabel) label = i;
        if (o != kLoopMerge) continue;
        size_t end = i;
        while (end < m.n && !(m.op(end) == kLabel && code[end + 1] == code[i + 1])) end += m.len(end);
        LoopFix fix;
        if (end < m.n && analyse(m, fstart, label, i, end, fix)) fixes.push_back(fix);
    }
    if (fixes.empty()) return 0;

    uint32_t next = code[3];
    std::vector<uint32_t> consts;
    auto constantId = [&](uint32_t value) {
        for (const auto& k : m.constant)
            if (k.second == value) return k.first;
        uint32_t id = next++;
        consts.insert(consts.end(), {(4u << 16) | kConstant, m.uintType, id, value});
        m.constant[id] = value;
        return id;
    };
    const uint32_t scope = constantId(2 /* Workgroup */), semantics = constantId(0x108 /* AcqRel | WorkgroupMemory */);
    std::set<size_t> barriers, cmps;
    for (const auto& f : fixes) {
        barriers.insert(f.barriers.begin(), f.barriers.end());
        cmps.insert(f.cmp);
    }
    out.assign(code, code + firstFunction);
    out.insert(out.end(), consts.begin(), consts.end());
    for (size_t i = firstFunction; i < m.n; i += m.len(i)) {
        if (barriers.count(i))
            out.insert(out.end(), {(4u << 16) | kControlBarrier, scope, scope, semantics});
        if (cmps.count(i)) {
            const uint32_t load = next++, x = next++, diff = next++;
            out.insert(out.end(), {(4u << 16) | kLoad, m.tidType, load, m.tidVar});
            out.insert(out.end(), {(5u << 16) | kCompositeExtract, m.uintType, x, load, 0u});
            out.insert(out.end(), {(5u << 16) | kISub, m.uintType, diff, code[i + 3], x});
            const size_t at = out.size();
            out.insert(out.end(), code + i, code + i + m.len(i));
            out[at + 3] = diff;
            continue;
        }
        out.insert(out.end(), code + i, code + i + m.len(i));
    }
    out[3] = next;
    return static_cast<unsigned>(fixes.size());
}

} // namespace dmc5flicker
