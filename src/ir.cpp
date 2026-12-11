// ir.cpp - IR utilities: CFG maintenance, traversal orders and printing.
#include "ir.h"

#include <algorithm>
#include <functional>

namespace minicc {

const char* opName(Op op) {
  static const char* names[] = {"const", "param", "add", "sub", "mul",  "div",   "mod",   "and", "or",  "xor",
                                "shl",   "shr",   "neg", "not", "eq",   "ne",    "lt",    "le",  "gt",  "ge",
                                "copy",  "phi",   "call", "load", "store", "br", "condbr", "ret"};
  return names[static_cast<int>(op)];
}

bool isTerminator(Op op) { return op == Op::Br || op == Op::CondBr || op == Op::Ret; }

bool isBinary(Op op) { return (op >= Op::Add && op <= Op::Shr) || (op >= Op::Eq && op <= Op::Ge); }

bool isCommutative(Op op) {
  return op == Op::Add || op == Op::Mul || op == Op::And || op == Op::Or || op == Op::Xor || op == Op::Eq ||
         op == Op::Ne;
}

bool isPure(Op op) {
  // Div and Mod can trap (division by zero), so they are not moved or removed
  // speculatively; everything else here only computes a value.
  switch (op) {
    case Op::Const: case Op::Param: case Op::Add: case Op::Sub: case Op::Mul: case Op::And: case Op::Or:
    case Op::Xor: case Op::Shl: case Op::Shr: case Op::Neg: case Op::Not: case Op::Eq: case Op::Ne:
    case Op::Lt: case Op::Le: case Op::Gt: case Op::Ge: case Op::Copy: case Op::Phi:
      return true;
    default:
      return false;
  }
}

void rebuildCfg(Function& f) {
  for (Block& b : f.blocks) {
    b.preds.clear();
    b.succs.clear();
  }
  // Reachability from the entry.
  std::vector<char> seen(f.blocks.size(), 0);
  std::vector<int> stack = {0};
  seen[0] = 1;
  while (!stack.empty()) {
    int b = stack.back();
    stack.pop_back();
    const Inst& t = f.blocks[b].insts.back();
    for (int s : {t.t, t.f}) {
      if (s >= 0 && !seen[s]) {
        seen[s] = 1;
        stack.push_back(s);
      }
    }
  }
  for (Block& b : f.blocks)
    if (!seen[b.id]) b.dead = true;

  for (Block& b : f.blocks) {
    if (b.dead) continue;
    const Inst& t = b.insts.back();
    if (t.t >= 0) b.succs.push_back(t.t);
    if (t.f >= 0 && t.f != t.t) b.succs.push_back(t.f);
    for (int s : b.succs) f.blocks[s].preds.push_back(b.id);
  }
  // Drop phi inputs that come from blocks which are no longer predecessors.
  for (Block& b : f.blocks) {
    if (b.dead) continue;
    for (Inst& in : b.insts) {
      if (in.op != Op::Phi) continue;
      std::vector<int> args, preds;
      for (size_t k = 0; k < in.phiPreds.size(); ++k) {
        int p = in.phiPreds[k];
        if (std::find(b.preds.begin(), b.preds.end(), p) != b.preds.end() &&
            std::find(preds.begin(), preds.end(), p) == preds.end()) {
          args.push_back(in.args[k]);
          preds.push_back(p);
        }
      }
      in.args = args;
      in.phiPreds = preds;
    }
  }
}

std::vector<int> reversePostOrder(const Function& f) {
  std::vector<int> order;
  std::vector<char> seen(f.blocks.size(), 0);
  std::function<void(int)> dfs = [&](int b) {
    seen[b] = 1;
    for (int s : f.blocks[b].succs)
      if (!seen[s]) dfs(s);
    order.push_back(b);
  };
  dfs(0);
  std::reverse(order.begin(), order.end());
  return order;
}

size_t countInstructions(const Function& f) {
  size_t n = 0;
  for (const Block& b : f.blocks)
    if (!b.dead) n += b.insts.size();
  return n;
}

void print(const Function& f, std::ostream& os) {
  os << "function " << f.name << "(" << f.numParams << " params)\n";
  for (const Block& b : f.blocks) {
    if (b.dead) continue;
    os << "  B" << b.id << ":";
    if (!b.preds.empty()) {
      os << "    ; preds";
      for (int p : b.preds) os << " B" << p;
    }
    os << "\n";
    for (const Inst& in : b.insts) {
      os << "    ";
      if (in.dst >= 0) os << "%" << in.dst << " = ";
      os << opName(in.op);
      if (in.op == Op::Const || in.op == Op::Param) os << " " << in.imm;
      if (in.op == Op::Load || in.op == Op::Store) os << " var" << in.var;
      if (in.op == Op::Call) os << " " << in.callee;
      for (size_t k = 0; k < in.args.size(); ++k) {
        os << (k ? ", " : " ") << "%" << in.args[k];
        if (in.op == Op::Phi) os << " [B" << in.phiPreds[k] << "]";
      }
      if (in.t >= 0) os << " -> B" << in.t;
      if (in.f >= 0) os << ", B" << in.f;
      os << "\n";
    }
  }
}

}  // namespace minicc
