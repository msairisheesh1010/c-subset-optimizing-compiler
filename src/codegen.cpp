// codegen.cpp - Liveness analysis, graph-colouring register allocation and
// x86-64 code generation.
//
// Register conventions:
//   %rax %rdx %rcx %r11   scratch (division, shifts, memory-to-memory moves)
//   %rbx %r12-%r15        allocatable, callee-saved (safe across calls)
//   %rsi %rdi %r8-%r10    allocatable, caller-saved (only for values that are
//                         not live across a call)
#include "codegen.h"

#include <algorithm>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace minicc {

namespace {

const char* kRegs[] = {"%rbx", "%r12", "%r13", "%r14", "%r15", "%rsi", "%rdi", "%r8", "%r9", "%r10"};
constexpr int kNumRegs = 10;
constexpr int kCalleeSaved = 5;  // the first five entries of kRegs
const char* kArgRegs[] = {"%rdi", "%rsi", "%rdx", "%rcx", "%r8", "%r9"};

bool fitsImm32(int64_t v) { return v >= INT32_MIN && v <= INT32_MAX; }

struct Location {
  enum Kind { None, Reg, Stack, Imm } kind = None;
  int reg = -1;
  int slot = -1;
  int64_t imm = 0;
};

class FunctionEmitter {
 public:
  FunctionEmitter(const Function& f, bool opt, std::ostream& os, CodegenStats& st)
      : f_(f), opt_(opt), out_(os), st_(st), loc_(f.numValues) {}

  void run() {
    order_ = reversePostOrder(f_);
    if (opt_) allocateRegisters();
    else allocateAllOnStack();
    emitBody();
  }

 private:
  const Function& f_;
  bool opt_;
  std::ostream& out_;
  CodegenStats& st_;
  std::vector<Location> loc_;
  std::vector<int> order_;
  int numSlots_ = 0;
  std::vector<int> varSlot_;     // -O0: stack slot of each variable
  std::vector<int> paramSlot_;   // incoming argument save slots
  std::set<int> usedCallee_;
  std::ostringstream body_;
  size_t bodyInstructions_ = 0, bodyMem_ = 0;

  std::string label(int block) const { return ".L" + f_.name + "_" + std::to_string(block); }
  std::string symbol(const std::string& name) const {
    if (name == "main") return "main";
    if (name == "print") return "print_i64";
    return "mc_" + name;
  }

  // -------------------------------------------------------------- allocation
  int newSlot() { return numSlots_++; }

  void allocateAllOnStack() {
    for (int v = 0; v < f_.numValues; ++v) {
      loc_[v].kind = Location::Stack;
      loc_[v].slot = newSlot();
    }
    varSlot_.resize(f_.numVars);
    for (int v = 0; v < f_.numVars; ++v) varSlot_[v] = newSlot();
    for (int p = 0; p < f_.numParams; ++p) paramSlot_.push_back(newSlot());
  }

  void allocateRegisters() {
    const int n = f_.numValues;
    // 1. Constants that fit in 32 bits become immediates (rematerialisation).
    std::vector<int> defs(n, 0);
    std::vector<char> constDef(n, 0);
    std::vector<int64_t> constVal(n, 0);
    for (int b : order_)
      for (const Inst& in : f_.blocks[b].insts)
        if (in.dst >= 0) {
          ++defs[in.dst];
          if (in.op == Op::Const && fitsImm32(in.imm)) {
            constDef[in.dst] = 1;
            constVal[in.dst] = in.imm;
          }
        }
    std::vector<char> remat(n, 0);
    for (int v = 0; v < n; ++v)
      if (constDef[v] && defs[v] == 1) {
        remat[v] = 1;
        loc_[v].kind = Location::Imm;
        loc_[v].imm = constVal[v];
      }

    // 2. Liveness (backward dataflow over blocks).
    const size_t nb = f_.blocks.size();
    std::vector<std::set<int>> use(nb), def(nb), liveIn(nb), liveOut(nb);
    for (int b : order_) {
      for (const Inst& in : f_.blocks[b].insts) {
        for (int a : in.args)
          if (!remat[a] && !def[b].count(a)) use[b].insert(a);
        if (in.dst >= 0 && !remat[in.dst]) def[b].insert(in.dst);
      }
    }
    bool changed = true;
    while (changed) {
      changed = false;
      for (auto it = order_.rbegin(); it != order_.rend(); ++it) {
        int b = *it;
        std::set<int> out;
        for (int s : f_.blocks[b].succs) out.insert(liveIn[s].begin(), liveIn[s].end());
        std::set<int> in = use[b];
        for (int v : out)
          if (!def[b].count(v)) in.insert(v);
        if (out != liveOut[b] || in != liveIn[b]) {
          liveOut[b] = std::move(out);
          liveIn[b] = std::move(in);
          changed = true;
        }
      }
    }

    // 3. Interference graph, call-crossing values and copy preferences.
    std::vector<std::set<int>> adj(n);
    std::vector<char> crossesCall(n, 0), present(n, 0);
    std::vector<std::vector<int>> prefer(n);
    for (int b : order_) {
      std::set<int> live = liveOut[b];
      const auto& insts = f_.blocks[b].insts;
      for (auto it = insts.rbegin(); it != insts.rend(); ++it) {
        const Inst& in = *it;
        if (in.op == Op::Call)
          for (int l : live)
            if (l != in.dst) crossesCall[l] = 1;
        if (in.dst >= 0 && !remat[in.dst]) {
          present[in.dst] = 1;
          int copySrc = (in.op == Op::Copy && !remat[in.args[0]]) ? in.args[0] : -1;
          for (int l : live) {
            if (l == in.dst || l == copySrc) continue;
            adj[in.dst].insert(l);
            adj[l].insert(in.dst);
          }
          if (copySrc >= 0) {
            prefer[in.dst].push_back(copySrc);
            prefer[copySrc].push_back(in.dst);
          }
          live.erase(in.dst);
        }
        for (int a : in.args)
          if (!remat[a]) {
            live.insert(a);
            present[a] = 1;
          }
      }
    }

    // 4. Chaitin-Briggs: simplify (remove nodes of low degree), then select
    //    colours in reverse order, optimistically pushing high-degree nodes.
    std::vector<int> degree(n, 0);
    std::vector<char> removed(n, 1);
    int remaining = 0;
    for (int v = 0; v < n; ++v)
      if (present[v]) {
        removed[v] = 0;
        degree[v] = static_cast<int>(adj[v].size());
        ++remaining;
      }
    std::vector<int> stack;
    while (remaining > 0) {
      int pick = -1;
      for (int v = 0; v < n; ++v)
        if (!removed[v] && degree[v] < kNumRegs) {
          pick = v;
          break;
        }
      if (pick < 0) {  // potential spill: push the node with the highest degree
        int best = -1;
        for (int v = 0; v < n; ++v)
          if (!removed[v] && (best < 0 || degree[v] > degree[best])) best = v;
        pick = best;
      }
      removed[pick] = 1;
      --remaining;
      stack.push_back(pick);
      for (int w : adj[pick])
        if (!removed[w]) --degree[w];
    }
    std::vector<int> color(n, -1);
    for (auto it = stack.rbegin(); it != stack.rend(); ++it) {
      int v = *it;
      bool taken[kNumRegs] = {};
      for (int w : adj[v])
        if (color[w] >= 0) taken[color[w]] = true;
      int limit = crossesCall[v] ? kCalleeSaved : kNumRegs;
      int chosen = -1;
      for (int p : prefer[v])  // copy coalescing: reuse a partner's register if free
        if (color[p] >= 0 && color[p] < limit && !taken[color[p]]) {
          chosen = color[p];
          break;
        }
      for (int r = 0; r < limit && chosen < 0; ++r)
        if (!taken[r]) chosen = r;
      color[v] = chosen;
      if (chosen >= 0) {
        loc_[v].kind = Location::Reg;
        loc_[v].reg = chosen;
        if (chosen < kCalleeSaved) usedCallee_.insert(chosen);
      } else {
        loc_[v].kind = Location::Stack;
        loc_[v].slot = newSlot();
      }
    }
    std::set<int> regs;
    for (int v = 0; v < n; ++v)
      if (loc_[v].kind == Location::Reg) regs.insert(loc_[v].reg);
    st_.registersUsed += regs.size();
    for (int p = 0; p < f_.numParams; ++p) paramSlot_.push_back(newSlot());
  }

  // ---------------------------------------------------------------- emitting
  std::string slotAddr(int slot) const {
    int offset = 8 * static_cast<int>(usedCallee_.size()) + 8 * (slot + 1);
    return "-" + std::to_string(offset) + "(%rbp)";
  }

  std::string opnd(int v) const {
    const Location& l = loc_[v];
    switch (l.kind) {
      case Location::Reg: return kRegs[l.reg];
      case Location::Stack: return slotAddr(l.slot);
      case Location::Imm: return "$" + std::to_string(l.imm);
      default: return "<unallocated>";
    }
  }
  bool isReg(int v) const { return loc_[v].kind == Location::Reg; }
  bool isMem(int v) const { return loc_[v].kind == Location::Stack; }
  bool isImm(int v) const { return loc_[v].kind == Location::Imm; }

  void ins(const std::string& text) {
    body_ << "\t" << text << "\n";
    ++bodyInstructions_;
    if (text.find("(%rbp)") != std::string::npos) ++bodyMem_;
  }

  // Moves value v into register 'reg' (a scratch or allocated register name).
  void load(int v, const std::string& reg) {
    if (opnd(v) == reg) return;
    ins("movq " + opnd(v) + ", " + reg);
  }
  // Stores register 'reg' into value v's home.
  void storeTo(const std::string& reg, int v) {
    if (opnd(v) == reg) return;
    ins("movq " + reg + ", " + opnd(v));
  }

  void emitCopy(int dst, int src) {
    if (opnd(dst) == opnd(src)) {
      ++st_.movesEliminated;
      return;
    }
    if (isMem(dst) && isMem(src)) {
      load(src, "%rax");
      storeTo("%rax", dst);
    } else {
      ins("movq " + opnd(src) + ", " + opnd(dst));
    }
  }

  static const char* setcc(Op op) {
    switch (op) {
      case Op::Eq: return "sete";
      case Op::Ne: return "setne";
      case Op::Lt: return "setl";
      case Op::Le: return "setle";
      case Op::Gt: return "setg";
      default: return "setge";
    }
  }
  static const char* jcc(Op op, bool negate) {
    switch (op) {
      case Op::Eq: return negate ? "jne" : "je";
      case Op::Ne: return negate ? "je" : "jne";
      case Op::Lt: return negate ? "jge" : "jl";
      case Op::Le: return negate ? "jg" : "jle";
      case Op::Gt: return negate ? "jle" : "jg";
      default: return negate ? "jl" : "jge";
    }
  }

  // Emits "cmpq b, a" with a in a register or memory and b allowed as an immediate.
  void compare(int a, int b) {
    if (isImm(a) || (isMem(a) && isMem(b))) {
      load(a, "%rax");
      ins("cmpq " + opnd(b) + ", %rax");
    } else {
      ins("cmpq " + opnd(b) + ", " + opnd(a));
    }
  }

  void emitBinary(const Inst& in) {
    int a = in.args[0], b = in.args[1], d = in.dst;
    switch (in.op) {
      case Op::Div:
      case Op::Mod: {
        load(a, "%rax");
        ins("cqto");
        if (isImm(b)) {
          load(b, "%r11");
          ins("idivq %r11");
        } else {
          ins("idivq " + opnd(b));
        }
        storeTo(in.op == Op::Div ? "%rax" : "%rdx", d);
        return;
      }
      case Op::Eq: case Op::Ne: case Op::Lt: case Op::Le: case Op::Gt: case Op::Ge:
        compare(a, b);
        ins(std::string(setcc(in.op)) + " %al");
        ins("movzbq %al, %rax");
        storeTo("%rax", d);
        return;
      default:
        break;
    }
    // Two-address form: target = a; target op= b.
    std::string target = (isReg(d) && opnd(d) != opnd(b)) ? opnd(d) : "%rax";
    load(a, target);
    if (in.op == Op::Shl || in.op == Op::Shr) {
      const char* mn = in.op == Op::Shl ? "salq" : "sarq";
      if (isImm(b)) {
        ins(std::string(mn) + " $" + std::to_string(loc_[b].imm & 63) + ", " + target);
      } else {
        load(b, "%rcx");
        ins(std::string(mn) + " %cl, " + target);
      }
    } else {
      const char* mn = in.op == Op::Add ? "addq" : in.op == Op::Sub ? "subq" : in.op == Op::Mul ? "imulq"
                     : in.op == Op::And ? "andq" : in.op == Op::Or ? "orq" : "xorq";
      ins(std::string(mn) + " " + opnd(b) + ", " + target);
    }
    storeTo(target, d);
  }

  // A compare whose only use is the branch right after it can jump directly.
  bool fusable(const Block& b, size_t idx, const std::vector<int>& uses) const {
    const Inst& c = b.insts[idx];
    if (!opt_ || idx + 1 >= b.insts.size()) return false;
    const Inst& br = b.insts[idx + 1];
    return c.op >= Op::Eq && c.op <= Op::Ge && br.op == Op::CondBr && br.args[0] == c.dst && uses[c.dst] == 1;
  }

  void emitBody() {
    std::vector<int> uses(f_.numValues, 0);
    for (int b : order_)
      for (const Inst& in : f_.blocks[b].insts)
        for (int a : in.args) ++uses[a];

    // Incoming arguments are saved first so that parameters can be loaded
    // into any register without clobbering arguments not yet read.
    for (int p = 0; p < f_.numParams; ++p) ins(std::string("movq ") + kArgRegs[p] + ", " + slotAddr(paramSlot_[p]));

    for (size_t oi = 0; oi < order_.size(); ++oi) {
      const Block& b = f_.blocks[order_[oi]];
      int next = oi + 1 < order_.size() ? order_[oi + 1] : -1;
      body_ << label(b.id) << ":\n";
      for (size_t i = 0; i < b.insts.size(); ++i) {
        const Inst& in = b.insts[i];
        switch (in.op) {
          case Op::Const:
            if (isImm(in.dst)) break;  // used as an immediate operand
            if (fitsImm32(in.imm)) {
              ins("movq $" + std::to_string(in.imm) + ", " + opnd(in.dst));
            } else {
              ins("movabsq $" + std::to_string(in.imm) + ", %rax");
              storeTo("%rax", in.dst);
            }
            break;
          case Op::Param:
            if (isReg(in.dst)) {
              ins("movq " + slotAddr(paramSlot_[in.imm]) + ", " + opnd(in.dst));
            } else {
              ins("movq " + slotAddr(paramSlot_[in.imm]) + ", %rax");
              storeTo("%rax", in.dst);
            }
            break;
          case Op::Copy:
            emitCopy(in.dst, in.args[0]);
            break;
          case Op::Neg:
          case Op::Not: {
            std::string target = isReg(in.dst) ? opnd(in.dst) : "%rax";
            load(in.args[0], target);
            ins(std::string(in.op == Op::Neg ? "negq " : "notq ") + target);
            storeTo(target, in.dst);
            break;
          }
          case Op::Load:
            ins("movq " + slotAddr(varSlot_[in.var]) + ", %rax");
            storeTo("%rax", in.dst);
            break;
          case Op::Store:
            load(in.args[0], "%rax");
            ins("movq %rax, " + slotAddr(varSlot_[in.var]));
            break;
          case Op::Call: {
            for (int a : in.args) ins("pushq " + opnd(a));
            for (int k = static_cast<int>(in.args.size()) - 1; k >= 0; --k) ins(std::string("popq ") + kArgRegs[k]);
            ins("call " + symbol(in.callee));
            storeTo("%rax", in.dst);
            break;
          }
          case Op::Ret:
            load(in.args[0], "%rax");
            ins("jmp .L" + f_.name + "_ret");
            break;
          case Op::Br:
            if (in.t != next) ins("jmp " + label(in.t));
            break;
          case Op::CondBr: {
            int c = in.args[0];
            if (isImm(c)) {
              load(c, "%rax");
              ins("testq %rax, %rax");
            } else if (isReg(c)) {
              ins("testq " + opnd(c) + ", " + opnd(c));
            } else {
              ins("cmpq $0, " + opnd(c));
            }
            emitBranch("jne", in.t, in.f, next);
            break;
          }
          case Op::Phi:
            body_ << "\t# unexpected phi\n";
            break;
          default:  // binary operators
            if (fusable(b, i, uses)) {
              const Inst& br = b.insts[i + 1];
              compare(in.args[0], in.args[1]);
              emitBranch(jcc(in.op, false), br.t, br.f, next);
              ++i;  // the branch was emitted together with the compare
            } else {
              emitBinary(in);
            }
            break;
        }
      }
    }

    // Prologue and epilogue now that the frame size is known.
    size_t pushes = usedCallee_.size();
    size_t frame = 8 * static_cast<size_t>(numSlots_);
    if ((8 * pushes + frame) % 16) frame += 8;
    std::string sym = symbol(f_.name);
    out_ << "\t.globl " << sym << "\n\t.type " << sym << ", @function\n" << sym << ":\n";
    size_t extra = 0, extraMem = 0;
    auto pro = [&](const std::string& t) {
      out_ << "\t" << t << "\n";
      ++extra;
      if (t.find("(%rbp)") != std::string::npos) ++extraMem;
    };
    pro("pushq %rbp");
    pro("movq %rsp, %rbp");
    for (int r : usedCallee_) pro(std::string("pushq ") + kRegs[r]);
    if (frame) pro("subq $" + std::to_string(frame) + ", %rsp");
    out_ << body_.str();
    out_ << ".L" << f_.name << "_ret:\n";
    if (pushes) pro("leaq -" + std::to_string(8 * pushes) + "(%rbp), %rsp");
    else if (frame) pro("movq %rbp, %rsp");
    for (auto it = usedCallee_.rbegin(); it != usedCallee_.rend(); ++it) pro(std::string("popq ") + kRegs[*it]);
    pro("popq %rbp");
    pro("ret");
    out_ << "\t.size " << sym << ", .-" << sym << "\n\n";
    st_.instructions += bodyInstructions_ + extra;
    st_.memoryOperands += bodyMem_ + extraMem;
    st_.stackSlots += static_cast<size_t>(numSlots_);
  }

  void emitBranch(const std::string& jtrue, int t, int f, int next) {
    if (t == next) {
      // Invert so the fall-through goes to t.
      static const std::map<std::string, std::string> inv = {{"je", "jne"}, {"jne", "je"}, {"jl", "jge"},
                                                             {"jge", "jl"}, {"jle", "jg"}, {"jg", "jle"}};
      ins(inv.at(jtrue) + " " + label(f));
    } else {
      ins(jtrue + " " + label(t));
      if (f != next) ins("jmp " + label(f));
    }
  }
};

}  // namespace

void emitFunction(const Function& f, bool optimize, std::ostream& os, CodegenStats& st) {
  FunctionEmitter e(f, optimize, os, st);
  e.run();
}

void emitRuntime(std::ostream& os) {
  os << "\t.section .rodata\n.Lprint_fmt:\n\t.string \"%ld\\n\"\n\t.text\n"
        "print_i64:\n"
        "\tpushq %rbp\n\tmovq %rsp, %rbp\n"
        "\tmovq %rdi, %rsi\n\tleaq .Lprint_fmt(%rip), %rdi\n\txorl %eax, %eax\n"
        "\tcall printf@PLT\n"
        "\txorl %eax, %eax\n\tpopq %rbp\n\tret\n\n";
}

}  // namespace minicc
