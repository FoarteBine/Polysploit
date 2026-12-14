#pragma once
#include <stdint.h>
#include <string.h>
#include <string>
#include <vector>
#include <unordered_map>

// Luau 0.640 layouts (the version Polytoria 2.0.29 ships with).
// CommonHeader is tt, marked, memcat -- there is no GC "next" field.

// Luau type tags (LUA_T* from lua.h)
enum LuauType {
    LUA_TNIL = 0,
    LUA_TBOOLEAN = 1,
    LUA_TLIGHTUSERDATA = 2,
    LUA_TNUMBER = 3,
    LUA_TINTEGER = 4,
    LUA_TVECTOR = 5,
    LUA_TSTRING = 6,
    LUA_TTABLE = 7,
    LUA_TFUNCTION = 8,
    LUA_TUSERDATA = 9,
    LUA_TTHREAD = 10,
    LUA_TBUFFER = 11,
    LUA_TPROTO = 12,
    LUA_TUPVAL = 13,
    LUA_TDEADKEY = 14,
};

// TString: tt/marked/memcat, atom, next, hash, len, data
struct TString {
    uint8_t tt;
    uint8_t marked;
    uint8_t memcat;
    uint8_t pad0;
    int16_t atom;
    uint8_t pad1[2];
    TString* next;   // offset 8
    uint32_t hash;   // offset 16
    uint32_t len;    // offset 20
    char data[1];    // offset 24
};

#define getstr(ts) ((ts)->data)

// Value is 8 bytes. Vectors use v[0], v[1]; v[2] lives in TValue::extra.
union Value {
    double n;
    int64_t i;
    void* gc;
    void* p;
    float v[2];
    int b;
};

// TValue: value(8), extra(4), tt(4) = 16 bytes
struct TValue {
    Value value;
    int extra[1];
    int tt;
};

#define ttype(o) ((o)->tt)
#define ttisnil(o) (ttype(o) == LUA_TNIL)
#define ttisboolean(o) (ttype(o) == LUA_TBOOLEAN)
#define ttisnumber(o) (ttype(o) == LUA_TNUMBER)
#define ttisinteger(o) (ttype(o) == LUA_TINTEGER)
#define ttisstring(o) (ttype(o) == LUA_TSTRING)
#define ttisvector(o) (ttype(o) == LUA_TVECTOR)
#define ttisfunction(o) (ttype(o) == LUA_TFUNCTION)
#define ttistable(o) (ttype(o) == LUA_TTABLE)

#define nvalue(o) ((o)->value.n)
#define lvalue(o) ((o)->value.i)
#define bvalue(o) ((o)->value.b)
#define vvalue(o) ((o)->value.v)
#define vvalue2(o) ((float*)(o)->extra)
#define tsvalue(o) ((TString*)((o)->value.gc))
#define clvalue(o) ((Closure*)((o)->value.gc))
#define hvalue(o) ((LuaTable*)((o)->value.gc))
#define sizenode(t) (1 << (t)->lsizenode)

struct LocVar {
    TString* varname;
    int startpc;
    int endpc;
    uint8_t reg;
};

struct UpvalDesc {
    TString* name;
};

// Proto: header(8), then pointers, then size ints at the end.
struct Proto {
    uint8_t tt;          // 0
    uint8_t marked;
    uint8_t memcat;
    uint8_t nups;
    uint8_t numparams;
    uint8_t is_vararg;
    uint8_t maxstacksize;
    uint8_t flags;

    TValue* k;           // 8
    int* code;           // 16
    Proto** p;           // 24
    const int* codeentry;
    void* execdata;
    uintptr_t exectarget;
    uint8_t* lineinfo;
    int* abslineinfo;
    LocVar* locvars;
    TString** upvalues;
    TString* source;
    TString* debugname;
    uint8_t* debuginsn;
    uint8_t* typeinfo;
    void* userdata;
    void* gclist;

    int sizecode;        // 136
    int sizep;
    int sizelocvars;
    int sizeupvalues;
    int sizek;
    int sizelineinfo;
    int linegaplog2;
    int linedefined;
    int bytecodeid;
    int sizetypeinfo;
};

// Closure: header(3), isC, nupvalues, stacksize, preload, gclist, env, union
struct Closure {
    uint8_t tt;
    uint8_t marked;
    uint8_t memcat;
    uint8_t isC;
    uint8_t nups;
    uint8_t stacksize;
    uint8_t preload;
    uint8_t pad0;
    void* gclist;        // 8
    void* env;           // 16
    union {
        struct { Proto* p; } l;          // 24
        struct { void* f; void* cont; } c;
    };
};

// Table (for dumping table constants)
struct TKey {
    Value value;
    int extra[1];
    unsigned tt : 4;
    int next : 28;
};

struct LuaNode {
    TValue val;
    TKey key;
};

struct LuaTable {
    uint8_t tt;
    uint8_t marked;
    uint8_t memcat;
    uint8_t tmcache;
    uint8_t readonly;
    uint8_t safeenv;
    uint8_t lsizenode;
    uint8_t nodemask8;
    int sizearray;
    int aboundary;
    LuaTable* metatable;
    TValue* array;
    LuaNode* node;
    void* gclist;
};

typedef int (*lua_Writer)(int64_t L, const void* p, size_t sz, void* ud);

#define LBC_VERSION_TARGET 6
#define LBC_TYPE_VERSION_TARGET 3

#define LBC_CONSTANT_NIL 0
#define LBC_CONSTANT_BOOLEAN 1
#define LBC_CONSTANT_NUMBER 2
#define LBC_CONSTANT_STRING 3
#define LBC_CONSTANT_IMPORT 4
#define LBC_CONSTANT_TABLE 5
#define LBC_CONSTANT_CLOSURE 6
#define LBC_CONSTANT_VECTOR 7
#define LBC_CONSTANT_TABLE_WITH_CONSTANTS 8
#define LBC_CONSTANT_INTEGER 9

#define LUAU_VECTOR_SIZE 3
#define LUAU_INSN_OP(insn) ((uint8_t)((insn) & 0xff))
#define LUAU_INSN_A(insn) (((insn) >> 8) & 0xff)
#define LUAU_INSN_B(insn) (((insn) >> 16) & 0xff)
#define LUAU_INSN_C(insn) (((insn) >> 24) & 0xff)
#define LUAU_INSN_D(insn) ((int32_t)(insn) >> 16)
#define LUAU_INSN_E(insn) ((int32_t)(insn) >> 8)
#define LUAU_INSN_AUX_A(aux) ((aux) & 0xff)
#define LUAU_INSN_AUX_B(aux) (((aux) >> 8) & 0xff)
#define LUAU_INSN_AUX_KV(aux) ((aux) & 0xffffff)
#define LUAU_INSN_AUX_NOT(aux) ((aux) >> 31)

// Luau opcodes (order-sensitive). Polytoria appends its own opcodes after IDIVK.
enum LuauOpcode {
    LOP_NOP = 0,
    LOP_BREAK,
    LOP_LOADNIL,
    LOP_LOADB,
    LOP_LOADN,
    LOP_LOADK,
    LOP_MOVE,
    LOP_GETGLOBAL,
    LOP_SETGLOBAL,
    LOP_GETUPVAL,
    LOP_SETUPVAL,
    LOP_CLOSEUPVALS,
    LOP_GETIMPORT,
    LOP_GETTABLE,
    LOP_SETTABLE,
    LOP_GETTABLEKS,
    LOP_SETTABLEKS,
    LOP_GETTABLEN,
    LOP_SETTABLEN,
    LOP_NEWCLOSURE,
    LOP_NAMECALL,
    LOP_CALL,
    LOP_RETURN,
    LOP_JUMP,
    LOP_JUMPBACK,
    LOP_JUMPIF,
    LOP_JUMPIFNOT,
    LOP_JUMPIFEQ,
    LOP_JUMPIFLE,
    LOP_JUMPIFLT,
    LOP_JUMPIFNOTEQ,
    LOP_JUMPIFNOTLE,
    LOP_JUMPIFNOTLT,
    LOP_ADD,
    LOP_SUB,
    LOP_MUL,
    LOP_DIV,
    LOP_MOD,
    LOP_POW,
    LOP_ADDK,
    LOP_SUBK,
    LOP_MULK,
    LOP_DIVK,
    LOP_MODK,
    LOP_POWK,
    LOP_AND,
    LOP_OR,
    LOP_ANDK,
    LOP_ORK,
    LOP_CONCAT,
    LOP_NOT,
    LOP_MINUS,
    LOP_LENGTH,
    LOP_NEWTABLE,
    LOP_DUPTABLE,
    LOP_SETLIST,
    LOP_FORNPREP,
    LOP_FORNLOOP,
    LOP_FORGLOOP,
    LOP_FORGPREP_INEXT,
    LOP_FASTCALL3,
    LOP_FORGPREP_NEXT,
    LOP_NATIVECALL,
    LOP_GETVARARGS,
    LOP_DUPCLOSURE,
    LOP_PREPVARARGS,
    LOP_LOADKX,
    LOP_JUMPX,
    LOP_FASTCALL,
    LOP_COVERAGE,
    LOP_CAPTURE,
    LOP_SUBRK,
    LOP_DIVRK,
    LOP_FASTCALL1,
    LOP_FASTCALL2,
    LOP_FASTCALL2K,
    LOP_FORGPREP,
    LOP_JUMPXEQKNIL,
    LOP_JUMPXEQKB,
    LOP_JUMPXEQKN,
    LOP_JUMPXEQKS,
    LOP_IDIV,
    LOP_IDIVK,
    // Polytoria additions (appended after the standard set).
    LOP_GETUDATAKS,
    LOP_SETUDATAKS,
    LOP_NAMECALLUDATA,
    LOP_NEWCLASSMEMBER,
    LOP_CALLFB,
    LOP_CMPPROTO,
    LOP_FASTPCALL,
    LOP_NEWCLASS,
    LOP_CONSTRUCT,
    LOP_FINCONSTRUCT,
    LOP__COUNT
};

enum LuauCaptureType {
    LCT_VAL = 0,
    LCT_REF,
    LCT_UPVAL,
};
