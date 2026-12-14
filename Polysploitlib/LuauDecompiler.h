#pragma once
// Polysploit built-in Luau decompiler v2.
// Header-only, depends on LuauTypes.h (live Proto/TValue/TString layout).
// Design: SEH-safe at call site (caller wraps Decompile() in __try).
// Output: readable Luau source. Control flow is rebuilt as if/else,
// while, repeat and for loops (Luau has no goto). Expressions are
// rebuilt from the register flow. Unrecognised code becomes comments.
// Bounds-checked: invalid protos produce "-- <invalid>" instead of crashing.

#include "LuauTypes.h"
#include <string>
#include <vector>
#include <map>
#include <set>
#include <cstdint>
#include <cstdio>

namespace PolyDecomp {

// ---------- instruction decoding ----------
inline uint32_t Insn(const Proto* p, int pc) { return (uint32_t)p->code[pc]; }
inline uint8_t IOp(uint32_t i) { return (uint8_t)(i & 0xff); }
inline int IA(uint32_t i) { return (int)((i >> 8) & 0xff); }
inline int IB(uint32_t i) { return (int)((i >> 16) & 0xff); }
inline int IC(uint32_t i) { return (int)((i >> 24) & 0xff); }
inline int ID(uint32_t i) { return (int32_t)i >> 16; }
inline int IE(uint32_t i) { return (int32_t)i >> 8; }

inline bool OpHasAux(uint8_t op) {
    switch (op) {
        case LOP_GETGLOBAL: case LOP_SETGLOBAL:
        case LOP_GETTABLEKS: case LOP_SETTABLEKS:
        case LOP_NAMECALL:
        case LOP_GETUDATAKS: case LOP_SETUDATAKS: case LOP_NAMECALLUDATA:
        case LOP_NEWTABLE: case LOP_SETLIST: case LOP_FORGLOOP:
        case LOP_GETIMPORT:
        case LOP_JUMPIFEQ: case LOP_JUMPIFLE: case LOP_JUMPIFLT:
        case LOP_JUMPIFNOTEQ: case LOP_JUMPIFNOTLE: case LOP_JUMPIFNOTLT:
        case LOP_LOADKX:
        case LOP_FASTCALL2: case LOP_FASTCALL2K: case LOP_FASTCALL3:
        case LOP_JUMPXEQKNIL: case LOP_JUMPXEQKB:
        case LOP_JUMPXEQKN: case LOP_JUMPXEQKS:
        case LOP_NEWCLASSMEMBER: case LOP_CALLFB: case LOP_CMPPROTO:
        case LOP_NEWCLASS: case LOP_CONSTRUCT:
            return true;
        default:
            return false;
    }
}

inline int OpLength(uint8_t op) { return OpHasAux(op) ? 2 : 1; }

inline bool IsCondJump(uint8_t op) {
    switch (op) {
        case LOP_JUMPIF: case LOP_JUMPIFNOT:
        case LOP_JUMPIFEQ: case LOP_JUMPIFLE: case LOP_JUMPIFLT:
        case LOP_JUMPIFNOTEQ: case LOP_JUMPIFNOTLE: case LOP_JUMPIFNOTLT:
        case LOP_JUMPXEQKNIL: case LOP_JUMPXEQKB:
        case LOP_JUMPXEQKN: case LOP_JUMPXEQKS:
            return true;
        default:
            return false;
    }
}

inline int OpTarget(uint32_t insn, int pc) {
    uint8_t op = IOp(insn);
    switch (op) {
        case LOP_JUMP: case LOP_JUMPBACK: case LOP_JUMPIF: case LOP_JUMPIFNOT:
        case LOP_FORNPREP: case LOP_FORNLOOP:
        case LOP_FORGPREP: case LOP_FORGPREP_INEXT: case LOP_FORGPREP_NEXT:
        case LOP_JUMPIFEQ: case LOP_JUMPIFLE: case LOP_JUMPIFLT:
        case LOP_JUMPIFNOTEQ: case LOP_JUMPIFNOTLE: case LOP_JUMPIFNOTLT:
        case LOP_FORGLOOP:
        case LOP_JUMPXEQKNIL: case LOP_JUMPXEQKB:
        case LOP_JUMPXEQKN: case LOP_JUMPXEQKS:
        case LOP_CMPPROTO:
            return pc + 1 + ID(insn);
        case LOP_JUMPX: return pc + 1 + IE(insn);
        case LOP_LOADB: return IC(insn) ? pc + 1 + IC(insn) : -1;
        default: return -1;
    }
}

// ---------- literals ----------
inline std::string EscapeLuaString(const char* d, size_t n) {
    std::string o;
    o.reserve(n + 2);
    o.push_back('"');
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)d[i];
        switch (c) {
            case '"': o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 32 || c == 127) { char b[8]; snprintf(b, sizeof(b), "\\%03u", c); o += b; }
                else o.push_back((char)c);
                break;
        }
        if (o.size() > 4096) { o += "..."; break; }
    }
    o.push_back('"');
    return o;
}

inline bool IsIdent(const char* d, size_t n) {
    if (!d || n == 0 || n > 200) return false;
    if (!((d[0] >= 'A' && d[0] <= 'Z') || (d[0] >= 'a' && d[0] <= 'z') || d[0] == '_')) return false;
    for (size_t i = 1; i < n; i++) {
        char c = d[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
    }
    return true;
}

inline std::string StrData(const TString* s) {
    if (!s || s->len == 0 || s->len > 100000) return std::string();
    return std::string(s->data, s->len);
}

inline std::string ConstLit(const Proto* p, int idx) {
    if (!p || !p->k || idx < 0 || idx >= p->sizek) return "nil";
    const TValue* o = &p->k[idx];
    char b[80];
    switch (o->tt) {
        case LUA_TNIL: return "nil";
        case LUA_TBOOLEAN: return o->value.b ? "true" : "false";
        case LUA_TNUMBER: {
            snprintf(b, sizeof(b), "%.14g", o->value.n);
            std::string num = b;
            if (num.find('.') == std::string::npos && num.find('e') == std::string::npos &&
                num.find('n') == std::string::npos && num.find('i') == std::string::npos)
                num += ".0";
            return num;
        }
        case LUA_TINTEGER:
            snprintf(b, sizeof(b), "%lld", (long long)o->value.i);
            return b;
        case LUA_TSTRING: {
            const TString* s = (TString*)o->value.gc;
            if (!s) return "\"\"";
            return EscapeLuaString(s->data, s->len);
        }
        case LUA_TTABLE: return "{}";
        case LUA_TVECTOR: {
            const float* v = o->value.v; // v[0], v[1]; v[2] lives in extra
            float vz = *(const float*)o->extra;
            snprintf(b, sizeof(b), "Vector3.new(%.6g, %.6g, %.6g)", v[0], v[1], vz);
            return b;
        }
        default: return "nil";
    }
}

// ".name" / "[\"x y\"]" suffix for a constant key
inline std::string KeySuffix(const Proto* p, int idx) {
    if (!p || !p->k || idx < 0 || idx >= p->sizek) return "[nil]";
    const TValue* o = &p->k[idx];
    if (o->tt == LUA_TSTRING) {
        const TString* s = (TString*)o->value.gc;
        if (s && IsIdent(s->data, s->len)) return "." + std::string(s->data, s->len);
        return "[" + EscapeLuaString(s ? s->data : "", s ? s->len : 0) + "]";
    }
    return "[" + ConstLit(p, idx) + "]";
}

inline std::string ImportPath(const Proto* p, uint32_t aux) {
    int count = (int)(aux >> 30);
    int ids[3] = { (int)((aux >> 20) & 1023), (int)((aux >> 10) & 1023), (int)(aux & 1023) };
    if (count < 1 || count > 3) return "nil";
    std::string o;
    for (int i = 0; i < count; i++) {
        int id = ids[i];
        if (!p->k || id < 0 || id >= p->sizek) return o.empty() ? "nil" : o;
        const TValue* kv = &p->k[id];
        if (kv->tt != LUA_TSTRING) return o.empty() ? "nil" : o;
        const TString* s = (TString*)kv->value.gc;
        if (!s) return o.empty() ? "nil" : o;
        if (i) o += ".";
        o += std::string(s->data, s->len);
    }
    return o;
}

// ---------- debug names ----------
inline std::string DebugName(const Proto* p, int reg, int pc) {
    if (p && p->locvars && p->sizelocvars > 0 && p->sizelocvars < 10000) {
        for (int i = 0; i < p->sizelocvars; i++) {
            const LocVar* lv = &p->locvars[i];
            if (lv->reg != reg || !lv->varname) continue;
            if (pc < lv->startpc || pc >= lv->endpc) continue;
            const TString* s = lv->varname;
            if (s->len > 0 && s->len <= 64 && IsIdent(s->data, s->len))
                return std::string(s->data, s->len);
        }
    }
    return std::string();
}

inline std::string Neg(const std::string& c) {
    if (c.rfind("not (", 0) == 0 && c.size() > 6 && c.back() == ')')
        return c.substr(5, c.size() - 6);
    if (c.rfind("not ", 0) == 0 && c.size() > 4)
        return c.substr(4);
    if (c.find(' ') == std::string::npos && !c.empty() && c[0] != '-')
        return "not " + c;
    return "not (" + c + ")";
}

// ---------- decompile context ----------
struct Ctx {
    std::string out;
    int indent = 0;
    int funcCounter = 0;
    int depthLimit = 24;
    int loopDepth = 0;
    const Proto* p = nullptr;
    std::vector<std::string> reg;      // register -> expression
    std::vector<std::string> regName;  // register -> local name (empty = rN)
    std::vector<int> writes;           // register -> static write count
    std::vector<int> repeatEnd;        // loop start -> cond jump pc
    std::vector<int> loopEnds;         // active loop exit pcs (break target)
    std::map<const Proto*, int> protoId;
    bool truncated = false;

    void Line(const std::string& s) {
        for (int i = 0; i < indent; i++) out += "    ";
        out += s;
        out += "\n";
        if (out.size() > 3000000) truncated = true;
    }
    std::string Expr(int r) {
        if (r >= 0 && r < (int)reg.size() && !reg[r].empty()) return reg[r];
        return RegDefault(r);
    }
    std::string RegDefault(int r) {
        if (r >= 0 && r < (int)regName.size() && !regName[r].empty()) return regName[r];
        char b[24];
        snprintf(b, sizeof(b), "r%d", r);
        return b;
    }
    // Inside loops, and for registers that change more than once, emit a real
    // assignment so that values are not wrongly inlined as constants.
    void Set(int r, const std::string& e) {
        if (r < 0 || r >= (int)reg.size()) return;
        bool multi = (r < (int)writes.size() && writes[r] > 1);
        if (loopDepth > 0 || multi) {
            std::string name = RegDefault(r);
            if (e != name && reg[r] != e) Line(name + " = " + e);
            reg[r] = name;
        } else {
            reg[r] = e;
        }
    }
    void SetRaw(int r, const std::string& e) {
        if (r >= 0 && r < (int)reg.size()) reg[r] = e;
    }
};

inline std::string NameAt(Ctx& c, int reg, int pc) {
    std::string n = DebugName(c.p, reg, pc);
    if (!n.empty()) return n;
    return c.RegDefault(reg);
}

// ---------- emit ----------
inline void EmitBlock(Ctx& c, int startPc, int endPc);

inline int InsnEndingAt(const Proto* p, int target) {
    for (int pc = 0; pc < p->sizecode;) {
        int len = OpLength(IOp(Insn(p, pc)));
        if (pc + len == target) return pc;
        if (pc + len > target) return -1;
        pc += len;
    }
    return -1;
}

inline std::string CondExpr(Ctx& c, uint32_t insn, int pc, bool& ok) {
    uint8_t op = IOp(insn);
    int A = IA(insn);
    uint32_t aux = 0;
    if (OpLength(op) == 2 && pc + 1 < c.p->sizecode) aux = (uint32_t)c.p->code[pc + 1];
    ok = true;
    switch (op) {
        case LOP_JUMPIF: return c.Expr(A);
        case LOP_JUMPIFNOT: return Neg(c.Expr(A));
        case LOP_JUMPIFEQ: return c.Expr(A) + " == " + c.Expr((int)(aux & 0xff));
        case LOP_JUMPIFNOTEQ: return c.Expr(A) + " ~= " + c.Expr((int)(aux & 0xff));
        case LOP_JUMPIFLE: return c.Expr(A) + " <= " + c.Expr((int)(aux & 0xff));
        case LOP_JUMPIFLT: return c.Expr(A) + " < " + c.Expr((int)(aux & 0xff));
        case LOP_JUMPIFNOTLE: return "not (" + c.Expr(A) + " <= " + c.Expr((int)(aux & 0xff)) + ")";
        case LOP_JUMPIFNOTLT: return "not (" + c.Expr(A) + " < " + c.Expr((int)(aux & 0xff)) + ")";
        case LOP_JUMPXEQKNIL: return (aux & 1) ? c.Expr(A) + " == nil" : c.Expr(A) + " ~= nil";
        case LOP_JUMPXEQKB: return c.Expr(A) + ((aux & 1) ? " == " : " ~= ") + "true";
        case LOP_JUMPXEQKN: case LOP_JUMPXEQKS:
            return c.Expr(A) + " == " + ConstLit(c.p, (int)(aux & 0xffffff));
        default: ok = false; return "true";
    }
}

inline bool OpIsDest(uint8_t op) {
    switch (op) {
        case LOP_LOADNIL: case LOP_LOADB: case LOP_LOADN: case LOP_LOADK: case LOP_LOADKX:
        case LOP_MOVE: case LOP_GETGLOBAL: case LOP_GETUPVAL: case LOP_GETIMPORT:
        case LOP_GETTABLE: case LOP_GETTABLEKS: case LOP_GETTABLEN:
        case LOP_NEWTABLE: case LOP_DUPTABLE: case LOP_NEWCLOSURE: case LOP_DUPCLOSURE:
        case LOP_NAMECALL: case LOP_GETVARARGS: case LOP_GETUDATAKS: case LOP_NAMECALLUDATA:
        case LOP_ADD: case LOP_SUB: case LOP_MUL: case LOP_DIV: case LOP_MOD: case LOP_POW:
        case LOP_ADDK: case LOP_SUBK: case LOP_MULK: case LOP_DIVK: case LOP_MODK: case LOP_POWK:
        case LOP_SUBRK: case LOP_DIVRK: case LOP_IDIV: case LOP_IDIVK:
        case LOP_AND: case LOP_OR: case LOP_ANDK: case LOP_ORK:
        case LOP_CONCAT: case LOP_NOT: case LOP_MINUS: case LOP_LENGTH:
            return true;
        default:
            return false;
    }
}

// Try to emit a loop that starts at pc. Returns the pc after the loop, or -1.
inline int TryEmitLoop(Ctx& c, int pc, int endPc) {
    const Proto* p = c.p;
    uint32_t insn = Insn(p, pc);
    uint8_t op = IOp(insn);
    int tgt = OpTarget(insn, pc);

    // while cond do ... end
    if (IsCondJump(op) && tgt > pc && tgt <= endPc) {
        int last = InsnEndingAt(p, tgt);
        if (last > pc && last < tgt) {
            uint32_t li = Insn(p, last);
            if (IOp(li) == LOP_JUMPBACK && last + 1 + ID(li) <= pc) {
                bool ok = false;
                std::string jumpCond = CondExpr(c, insn, pc, ok);
                c.Line("while " + Neg(jumpCond) + " do");
                c.indent++;
                c.loopEnds.push_back(tgt);
                c.loopDepth++;
                EmitBlock(c, pc + OpLength(op), last);
                c.loopDepth--;
                c.loopEnds.pop_back();
                c.indent--;
                c.Line("end");
                return tgt;
            }
        }
    }

    // numeric for
    // Luau numeric for: A = limit, A+1 = step, A+2 = index (init value),
    // the loop body reads A+2 and FORNLOOP advances it.
    if (op == LOP_FORNPREP && tgt > pc && tgt <= endPc) {
        int last = InsnEndingAt(p, tgt);
        if (last > pc && IOp(Insn(p, last)) == LOP_FORNLOOP) {
            int A = IA(insn);
            std::string v = NameAt(c, A + 2, pc);
            std::string init = c.Expr(A + 2);
            // The compiler loads the start value just before FORNPREP; use the
            // literal so the header reads "for i = 1, n" instead of "i = i".
            for (int q = pc - 1; q >= 0 && q >= pc - 4; q--) {
                uint32_t qi = Insn(p, q);
                uint8_t qop = IOp(qi);
                if (IA(qi) != A + 2) continue;
                if (qop == LOP_LOADN) init = std::to_string(ID(qi));
                else if (qop == LOP_LOADK) init = ConstLit(p, ID(qi));
                else if (qop == LOP_LOADB) init = IB(qi) ? "true" : "false";
                break;
            }
            std::string limit = c.Expr(A);
            std::string step = c.Expr(A + 1);
            if (A + 2 < (int)c.regName.size()) c.regName[A + 2] = v;
            c.SetRaw(A + 2, v);
            c.Line("for " + v + " = " + init + ", " + limit + ", " + step + " do");
            c.indent++;
            c.loopEnds.push_back(tgt);
            c.loopDepth++;
            EmitBlock(c, pc + 1, last);
            c.loopDepth--;
            c.loopEnds.pop_back();
            c.indent--;
            c.Line("end");
            return tgt;
        }
    }

    // generic for
    if (op == LOP_FORGPREP || op == LOP_FORGPREP_NEXT || op == LOP_FORGPREP_INEXT) {
        int loopPc = pc + 1 + ID(insn);
        if (loopPc > pc && loopPc < endPc && IOp(Insn(p, loopPc)) == LOP_FORGLOOP) {
            int A = IA(insn);
            std::string k = NameAt(c, A + 3, pc);
            std::string v = NameAt(c, A + 4, pc);
            if (A + 3 < (int)c.regName.size()) c.regName[A + 3] = k;
            if (A + 4 < (int)c.regName.size()) c.regName[A + 4] = v;
            c.SetRaw(A + 3, k);
            c.SetRaw(A + 4, v);
            c.Line("for " + k + ", " + v + " in " + c.Expr(A) + " do");
            c.indent++;
            c.loopEnds.push_back(loopPc + 1);
            c.loopDepth++;
            EmitBlock(c, pc + 1, loopPc);
            c.loopDepth--;
            c.loopEnds.pop_back();
            c.indent--;
            c.Line("end");
            return loopPc + 1;
        }
    }
    return -1;
}

inline void EmitBlock(Ctx& c, int startPc, int endPc) {
    const Proto* p = c.p;
    int pc = startPc;
    while (pc < endPc && !c.truncated) {
        int len = OpLength(IOp(Insn(p, pc)));
        if (pc + len > endPc) break;

        // repeat ... until cond: the loop backedge returns to this pc and the
        // exit test sits at the end of the body.
        if (pc + 1 < endPc) {
            int backPc = -1;
            for (int q = pc; q < endPc;) {
                uint32_t qi = Insn(p, q);
                uint8_t qop = IOp(qi);
                if (qop == LOP_JUMPBACK && q + 1 + ID(qi) == pc) { backPc = q; break; }
                if (qop == LOP_RETURN || IsCondJump(qop) && OpTarget(qi, q) < pc) break;
                q += OpLength(qop);
            }
            if (backPc > pc) {
                int condPc = -1, exitPc = -1;
                for (int q = pc; q < backPc;) {
                    uint32_t qi = Insn(p, q);
                    uint8_t qop = IOp(qi);
                    if (IsCondJump(qop)) {
                        int t = OpTarget(qi, q);
                        if (t > backPc) { condPc = q; exitPc = t; }
                    }
                    q += OpLength(qop);
                }
                uint8_t firstOp = IOp(Insn(p, pc));
                bool constPrelude = (firstOp == LOP_LOADN || firstOp == LOP_LOADK ||
                                     firstOp == LOP_LOADNIL || firstOp == LOP_LOADB);
                if (condPc >= pc && !constPrelude) {
                    c.Line("repeat");
                    c.indent++;
                    c.loopEnds.push_back(exitPc);
                    c.loopDepth++;
                    EmitBlock(c, pc, condPc);
                    c.loopDepth--;
                    c.loopEnds.pop_back();
                    c.indent--;
                    bool ok = true;
                    std::string jumpCond = CondExpr(c, Insn(p, condPc), condPc, ok);
                    c.Line("until " + jumpCond);
                    pc = exitPc;
                    continue;
                }
            }
        }

        int loopAfter = TryEmitLoop(c, pc, endPc);
        if (loopAfter > pc) { pc = loopAfter; continue; }

        uint32_t insn = Insn(p, pc);
        uint8_t op = IOp(insn);
        int A = IA(insn), B = IB(insn), C = IC(insn), D = ID(insn);
        uint32_t aux = (OpLength(op) == 2) ? (uint32_t)p->code[pc + 1] : 0;

        // if / if-else
        int tgt = OpTarget(insn, pc);
        if (IsCondJump(op) && tgt > pc && tgt <= endPc) {
            bool ok = true;
            std::string jumpCond = CondExpr(c, insn, pc, ok);
            std::string cond = Neg(jumpCond); // source condition of the then-branch
            // Look for a forward JUMP that ends the then-branch, just before tgt.
            int last = InsnEndingAt(p, tgt);
            int elseEnd = -1;
            if (last > pc && last < tgt && IOp(Insn(p, last)) == LOP_JUMP) {
                int jumpTarget = last + 1 + ID(Insn(p, last));
                if (jumpTarget > tgt && jumpTarget <= endPc) elseEnd = jumpTarget;
            }
            // The then-branch may also end with a return; the code after the
            // jump target is then the else branch.
            bool thenReturns = (last > pc && last < tgt && IOp(Insn(p, last)) == LOP_RETURN && tgt < endPc);
            c.Line("if " + cond + " then");
            c.indent++;
            EmitBlock(c, pc + len, elseEnd > 0 ? last : tgt);
            c.indent--;
            if (elseEnd > 0) {
                c.Line("else");
                c.indent++;
                EmitBlock(c, tgt, elseEnd);
                c.indent--;
            } else if (thenReturns) {
                c.Line("else");
                c.indent++;
                EmitBlock(c, tgt, endPc);
                c.indent--;
            }
            c.Line("end");
            pc = (elseEnd > 0) ? elseEnd : (thenReturns ? endPc : tgt);
            continue;
        }

        // break
        if ((op == LOP_JUMP || op == LOP_JUMPBACK) && !c.loopEnds.empty() && tgt == c.loopEnds.back()) {
            c.Line("break");
            pc += len;
            continue;
        }

        switch (op) {
            case LOP_LOADNIL: c.Set(A, "nil"); break;
            case LOP_LOADB: c.Set(A, B ? "true" : "false"); break;
            case LOP_LOADN: { char b[32]; snprintf(b, sizeof(b), "%d", D); c.Set(A, b); break; }
            case LOP_LOADK: c.Set(A, ConstLit(p, D)); break;
            case LOP_LOADKX: c.Set(A, ConstLit(p, (int)aux)); break;
            case LOP_MOVE: c.Set(A, c.Expr(B)); break;
            case LOP_GETGLOBAL: {
                int k = (int)aux;
                std::string n = (p->k && k >= 0 && k < p->sizek && p->k[k].tt == LUA_TSTRING)
                    ? StrData((TString*)p->k[k].value.gc) : std::string();
                c.Set(A, n.empty() ? "nil" : n);
                break;
            }
            case LOP_SETGLOBAL: {
                int k = (int)aux;
                std::string n = (p->k && k >= 0 && k < p->sizek && p->k[k].tt == LUA_TSTRING)
                    ? StrData((TString*)p->k[k].value.gc) : std::string();
                if (!n.empty()) c.Line(n + " = " + c.Expr(A));
                break;
            }
            case LOP_GETUPVAL: c.Set(A, "up" + std::to_string(B)); break;
            case LOP_SETUPVAL: c.Line("up" + std::to_string(B) + " = " + c.Expr(A)); break;
            case LOP_GETIMPORT: c.Set(A, ImportPath(p, aux)); break;
            case LOP_GETTABLE: c.Set(A, c.Expr(B) + "[" + c.Expr(C) + "]"); break;
            case LOP_SETTABLE: c.Line(c.Expr(B) + "[" + c.Expr(C) + "] = " + c.Expr(A)); break;
            case LOP_GETTABLEKS: c.Set(A, c.Expr(B) + KeySuffix(p, (int)aux)); break;
            case LOP_SETTABLEKS: c.Line(c.Expr(B) + KeySuffix(p, (int)aux) + " = " + c.Expr(A)); break;
            case LOP_GETTABLEN: {
                char b[32]; snprintf(b, sizeof(b), "%d", C + 1);
                c.Set(A, c.Expr(B) + "[" + b + "]");
                break;
            }
            case LOP_SETTABLEN: {
                char b[32]; snprintf(b, sizeof(b), "%d", C + 1);
                c.Line(c.Expr(B) + "[" + b + "] = " + c.Expr(A));
                break;
            }
            case LOP_GETUDATAKS: c.Set(A, c.Expr(B) + KeySuffix(p, (int)(aux & 0xffff))); break;
            case LOP_SETUDATAKS: c.Line(c.Expr(B) + KeySuffix(p, (int)(aux & 0xffff)) + " = " + c.Expr(A)); break;
            case LOP_NEWTABLE: c.Set(A, "{}"); break;
            case LOP_DUPTABLE: c.Set(A, ConstLit(p, D)); break;
            case LOP_NEWCLOSURE: case LOP_DUPCLOSURE: {
                auto it = c.protoId.find((p->p && D >= 0 && D < p->sizep) ? p->p[D] : nullptr);
                c.Set(A, it != c.protoId.end() ? ("f" + std::to_string(it->second)) : "function() end");
                break;
            }
            case LOP_CAPTURE: break;
            case LOP_CLOSEUPVALS: break;
            case LOP_NAMECALL: {
                std::string m;
                if (p->k && (int)aux >= 0 && (int)aux < p->sizek && p->k[aux].tt == LUA_TSTRING)
                    m = StrData((TString*)p->k[aux].value.gc);
                c.Set(A, c.Expr(B) + ":" + (m.empty() ? std::string("?") : m));
                c.Set(A + 1, c.Expr(B));
                break;
            }
            case LOP_NAMECALLUDATA: c.Set(A, c.Expr(B) + ":" + ConstLit(p, (int)(aux & 0xffff))); c.Set(A + 1, c.Expr(B)); break;
            case LOP_CALL: {
                std::string args;
                if (B == 0) args = "...";
                else for (int i = 1; i < B; i++) { if (i > 1) args += ", "; args += c.Expr(A + i); }
                std::string call = c.Expr(A) + "(" + args + ")";
                if (C == 0) { c.Line(call); }
                else if (C == 1) { c.Line(call); }
                else {
                    std::string lhs;
                    std::vector<std::string> names;
                    bool anyNamed = false;
                    for (int i = 0; i < C - 1; i++) {
                        std::string n = DebugName(p, A + i, pc);
                        if (!n.empty()) {
                            anyNamed = true;
                            if (A + i < (int)c.regName.size()) c.regName[A + i] = n;
                        }
                        std::string used = n.empty() ? c.RegDefault(A + i) : n;
                        names.push_back(used);
                        if (i) lhs += ", ";
                        lhs += used;
                    }
                    c.Line((anyNamed && c.loopDepth == 0 ? "local " : "") + lhs + " = " + call);
                    for (int i = 0; i < C - 1; i++) c.SetRaw(A + i, names[i]);
                }
                break;
            }
            case LOP_RETURN: {
                std::string r = "return";
                if (B >= 2) {
                    for (int i = 0; i < B - 1; i++) r += (i ? ", " : " ") + c.Expr(A + i);
                } else if (B == 0) {
                    r += " ...";
                }
                c.Line(r);
                break;
            }
            case LOP_ADD: c.Set(A, c.Expr(B) + " + " + c.Expr(C)); break;
            case LOP_SUB: c.Set(A, c.Expr(B) + " - " + c.Expr(C)); break;
            case LOP_MUL: c.Set(A, c.Expr(B) + " * " + c.Expr(C)); break;
            case LOP_DIV: c.Set(A, c.Expr(B) + " / " + c.Expr(C)); break;
            case LOP_MOD: c.Set(A, c.Expr(B) + " % " + c.Expr(C)); break;
            case LOP_POW: c.Set(A, c.Expr(B) + " ^ " + c.Expr(C)); break;
            case LOP_IDIV: c.Set(A, c.Expr(B) + " // " + c.Expr(C)); break;
            case LOP_ADDK: c.Set(A, c.Expr(B) + " + " + ConstLit(p, C)); break;
            case LOP_SUBK: c.Set(A, c.Expr(B) + " - " + ConstLit(p, C)); break;
            case LOP_MULK: c.Set(A, c.Expr(B) + " * " + ConstLit(p, C)); break;
            case LOP_DIVK: c.Set(A, c.Expr(B) + " / " + ConstLit(p, C)); break;
            case LOP_MODK: c.Set(A, c.Expr(B) + " % " + ConstLit(p, C)); break;
            case LOP_POWK: c.Set(A, c.Expr(B) + " ^ " + ConstLit(p, C)); break;
            case LOP_IDIVK: c.Set(A, c.Expr(B) + " // " + ConstLit(p, C)); break;
            case LOP_SUBRK: c.Set(A, ConstLit(p, B) + " - " + c.Expr(C)); break;
            case LOP_DIVRK: c.Set(A, ConstLit(p, B) + " / " + c.Expr(C)); break;
            case LOP_AND: c.Set(A, c.Expr(B) + " and " + c.Expr(C)); break;
            case LOP_OR: c.Set(A, c.Expr(B) + " or " + c.Expr(C)); break;
            case LOP_ANDK: c.Set(A, c.Expr(B) + " and " + ConstLit(p, C)); break;
            case LOP_ORK: c.Set(A, c.Expr(B) + " or " + ConstLit(p, C)); break;
            case LOP_CONCAT: {
                std::string e;
                for (int r = B; r <= C; r++) { if (r > B) e += " .. "; e += c.Expr(r); }
                c.Set(A, e);
                break;
            }
            case LOP_NOT: c.Set(A, "not " + c.Expr(B)); break;
            case LOP_MINUS: c.Set(A, "-" + c.Expr(B)); break;
            case LOP_LENGTH: c.Set(A, "#" + c.Expr(B)); break;
            case LOP_SETLIST: {
                if (C == 0) { c.Line(c.Expr(A) + " = {...table...}"); break; }
                std::string lit = "{";
                for (int i = 0; i < C - 1; i++) {
                    if (i) lit += ", ";
                    lit += c.Expr(B + i);
                }
                lit += "}";
                if (A < (int)c.regName.size()) {
                    std::string name = c.RegDefault(A);
                    c.Line(name + " = " + lit);
                    c.SetRaw(A, name);
                } else {
                    c.SetRaw(A, lit);
                }
                break;
            }
            case LOP_GETVARARGS: {
                std::string e = B == 0 ? "..." : "...";
                c.Set(A, e);
                break;
            }
            case LOP_PREPVARARGS: break;
            case LOP_NOP: case LOP_BREAK: case LOP_COVERAGE: case LOP_NATIVECALL: break;
            case LOP_FASTCALL: case LOP_FASTCALL1: case LOP_FASTCALL2:
            case LOP_FASTCALL2K: case LOP_FASTCALL3: case LOP_FASTPCALL:
            case LOP_CALLFB:
                break;
            case LOP_JUMP: case LOP_JUMPBACK: case LOP_JUMPX:
                // Jumps that structure logic already handled are normal; the rest
                // are breaks we could not map, so keep them as a comment.
                if (tgt >= 0 && tgt != pc) c.Line("-- jump to line " + std::to_string(tgt));
                break;
            case LOP_FORNLOOP: case LOP_FORGLOOP: c.Line("-- loop end"); break;
            case LOP_FORNPREP: case LOP_FORGPREP: case LOP_FORGPREP_NEXT: case LOP_FORGPREP_INEXT:
                c.Line("-- for loop (unstructured)");
                break;
            default: break;
        }
        pc += len;
    }
}

inline void EmitProto(Ctx& c, const Proto* p, int depth);

inline void EmitProto(Ctx& c, const Proto* p, int depth) {
    if (!p) { c.Line("-- <null proto>"); return; }
    if (depth > c.depthLimit) { c.Line("-- <max depth>"); return; }
    if (!p->code || p->sizecode <= 0 || p->sizecode > 200000 ||
        p->sizek < 0 || p->sizek > 200000 || p->maxstacksize < 0 || p->maxstacksize > 255) {
        c.Line("-- <invalid proto>");
        return;
    }

    int id;
    auto found = c.protoId.find(p);
    if (found != c.protoId.end()) id = found->second;
    else { id = c.funcCounter++; c.protoId[p] = id; }
    // Reserve ids for children so NEWCLOSURE references resolve.
    if (p->p) for (int i = 0; i < p->sizep && i < 1000; i++)
        if (p->p[i] && c.protoId.find(p->p[i]) == c.protoId.end()) c.protoId[p->p[i]] = c.funcCounter++;
    c.p = p;
    c.reg.assign((size_t)p->maxstacksize + 8, std::string());
    c.regName.assign((size_t)p->maxstacksize + 8, std::string());
    c.repeatEnd.assign((size_t)p->sizecode + 1, -1);

    // Static write counts: a register written more than once is a variable.
    c.writes.assign((size_t)p->maxstacksize + 8, 0);
    for (int pc = 0; pc < p->sizecode;) {
        uint32_t insn = Insn(p, pc);
        uint8_t op = IOp(insn);
        int A = IA(insn), C = IC(insn);
        if (OpIsDest(op) && A < (int)c.writes.size()) c.writes[A]++;
        if (op == LOP_CALL && C >= 2)
            for (int i = 0; i < C - 1; i++)
                if (A + i < (int)c.writes.size()) c.writes[A + i]++;
        if ((op == LOP_FORNPREP || op == LOP_FORGPREP || op == LOP_FORGPREP_NEXT || op == LOP_FORGPREP_INEXT) && A + 2 < (int)c.writes.size())
            c.writes[A + 2] += 2;
        pc += OpLength(op);
    }

    // Upvalue names are not always available; declare placeholders.
    std::string updecl;
    for (int i = 0; i < p->nups && i < 60; i++) {
        char b[24]; snprintf(b, sizeof(b), "up%d", i);
        if (i) updecl += ", ";
        updecl += b;
    }
    if (!updecl.empty()) c.Line("local " + updecl);

    // params
    std::string sig;
    for (int i = 0; i < p->numparams; i++) {
        std::string n = DebugName(p, i, 0);
        if (n.empty()) { char b[16]; snprintf(b, sizeof(b), "a%d", i); n = b; }
        if (i) sig += ", ";
        sig += n;
        c.regName[i] = n;
    }
    if (p->is_vararg) sig += (sig.empty() ? "..." : ", ...");

    c.Line("function f" + std::to_string(id) + "(" + sig + ")");

    // Pre-declare registers so unnamed ones are valid identifiers.
    std::string decl;
    for (int i = 0; i < p->maxstacksize && i < 60; i++) {
        if (!c.regName[i].empty()) continue;
        if (!decl.empty()) decl += ", ";
        decl += c.RegDefault(i);
    }
    if (!decl.empty()) c.Line("local " + decl);

    // Repeat loops: a backward conditional jump marks the loop start.
    for (int pc = 0; pc < p->sizecode;) {
        uint32_t insn = Insn(p, pc);
        uint8_t op = IOp(insn);
        if (IsCondJump(op)) {
            int t = OpTarget(insn, pc);
            if (t >= 0 && t < pc && t < (int)c.repeatEnd.size()) c.repeatEnd[t] = pc;
        }
        pc += OpLength(op);
    }

    c.indent++;
    EmitBlock(c, 0, p->sizecode);
    c.indent--;
    c.Line("end");
}

inline std::string Decompile(const Proto* root) {
    Ctx c;
    c.out.reserve(16384);
    c.out += "-- Polysploit decompiler v2 (rebuilds if/while/repeat/for, no goto)\n";
    if (!root) return c.out + "-- <null function>\n";
    EmitProto(c, root, 0);
    // children last, as global functions, so references above are valid
    std::vector<const Proto*> stack;
    if (root->p) for (int i = 0; i < root->sizep && i < 1000; i++) if (root->p[i]) stack.push_back(root->p[i]);
    for (size_t i = 0; i < stack.size() && i < 200; i++) {
        const Proto* ch = stack[i];
        c.out += "\n";
        EmitProto(c, ch, 1);
        if (ch->p) for (int j = 0; j < ch->sizep && j < 200; j++) if (ch->p[j]) stack.push_back(ch->p[j]);
    }
    return c.out;
}

} // namespace PolyDecomp
