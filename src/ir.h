// ir.h - Control-flow-graph IR with virtual registers.
//
// irgen produces code where local variables are accessed with Load/Store.
// mem2reg (ssa.cpp) then rewrites it into SSA form with Phi instructions, the
// optimizer works on SSA, and outOfSsa replaces Phis with copies before
// register allocation.
#pragma once

#include <cstdint>
#include <ostream>
#include <string>
#include <vector>

namespace minicc {

enum class Op : uint8_t {
  Const,   // dst = imm
  Param,   // dst = parameter #imm
  Add, Sub, Mul, Div, Mod, And, Or, Xor, Shl, Shr,  // dst = a op b
  Neg, Not,                                          // dst = op a
  Eq, Ne, Lt, Le, Gt, Ge,                            // dst = (a cmp b) ? 1 : 0
  Copy,    // dst = a
  Phi,     // dst = phi(args[i] from block phiPreds[i])
  Call,    // dst = callee(args...)
  Load,    // dst = variable #var          (before mem2reg only)
  Store,   // variable #var = a            (before mem2reg only)
  Br,      // goto t
  CondBr,  // if (a != 0) goto t else goto f
  Ret,     // return a
};

const char* opName(Op op);
bool isPure(Op op);         // no side effects and no possible trap
bool isTerminator(Op op);
bool isBinary(Op op);
bool isCommutative(Op op);

struct Inst {
  Op op;
  int dst = -1;
  std::vector<int> args;
  int64_t imm = 0;
  int var = -1;
  std::string callee;
  std::vector<int> phiPreds;
  int t = -1, f = -1;  // branch targets (block ids)
};

struct Block {
  int id = 0;
  bool dead = false;
  std::vector<Inst> insts;
  std::vector<int> preds, succs;  // filled by rebuildCfg
};

struct Function {
  std::string name;
  int numParams = 0;
  std::vector<Block> blocks;  // blocks[0] is the entry; a block's id is its index
  int numValues = 0;
  int numVars = 0;

  int newValue() { return numValues++; }
  int newBlock() {
    Block b;
    b.id = static_cast<int>(blocks.size());
    blocks.push_back(b);
    return b.id;
  }
};

struct Module {
  std::vector<Function> functions;
};

// Recomputes preds/succs from the terminators and marks blocks unreachable
// from the entry as dead (removing their phi entries in live successors).
void rebuildCfg(Function& f);

// Reverse post-order of live blocks.
std::vector<int> reversePostOrder(const Function& f);

// Number of instructions in live blocks.
size_t countInstructions(const Function& f);

void print(const Function& f, std::ostream& os);

}  // namespace minicc
